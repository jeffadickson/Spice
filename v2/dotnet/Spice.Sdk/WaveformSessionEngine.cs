using System.Globalization;
using Spice.Ir;

namespace Spice.Sdk;

/// <summary>
/// Computed Bode stability and bandwidth metrics for an AC frequency-response trace.
/// Nullable metrics indicate the corresponding threshold crossing did not occur within the sweep range.
/// </summary>
public sealed record BodeTraceMetrics(
    string SignalId,
    double DcGainDb,
    double? Cutoff3DbHz,
    double? UnityGainFreqHz,
    double? PhaseMarginDeg,
    double? PhaseCross180Hz,
    double? GainMarginDb);

/// <summary>
/// SIMD-accelerated windowed waveform statistics and dual-cursor delta measurements.
/// </summary>
public sealed record WaveformWindowMeasurement(
    string Expression,
    int SampleCount,
    double XStart,
    double XEnd,
    double Min,
    double Max,
    double PeakToPeak,
    double Mean,
    double Rms,
    double StdDev,
    double Integral,
    double? CursorAX,
    double? CursorAY,
    double? CursorBX,
    double? CursorBY,
    double? DeltaX,
    double? InverseDeltaX,
    double? DeltaY,
    double? Slope,
    BodeTraceMetrics? BodeMetrics = null);

/// <summary>
/// Peak-preserving viewport slice of a <see cref="WaveformDataset"/> ready for interactive plotting.
/// </summary>
public sealed record WaveformViewportSlice(
    string DatasetId,
    string AxisName,
    string AxisUnit,
    bool IsComplex,
    int TotalSamples,
    int ReturnedSamples,
    bool Decimated,
    double[] Axis,
    IReadOnlyDictionary<string, double[]> Series,
    IReadOnlyDictionary<string, double[]>? PhaseDeg = null,
    IReadOnlyDictionary<string, double[]>? ComplexReal = null,
    IReadOnlyDictionary<string, double[]>? ComplexImag = null,
    IReadOnlyDictionary<string, BodeTraceMetrics>? BodeMetrics = null);

/// <summary>
/// Immutable, SIMD-backed waveform dataset extracted from a <see cref="ResultManifestIr"/>.
/// Preserves raw binary64 real and complex arrays, unwrapped Bode phase, and Bode stability metrics.
/// </summary>
public sealed class WaveformDataset
{
    public string DatasetId { get; }
    public string CaseId { get; }
    public string AxisName { get; }
    public string AxisUnit { get; }
    public bool IsComplex { get; }
    public double[] Axis { get; }
    public IReadOnlyDictionary<string, double[]> Series { get; }
    internal IEqualityComparer<string> SignalComparer { get; }
    public IReadOnlyDictionary<string, double[]> PhaseDeg { get; }
    public IReadOnlyDictionary<string, double[]> ComplexReal { get; }
    public IReadOnlyDictionary<string, double[]> ComplexImag { get; }
    public IReadOnlyDictionary<string, BodeTraceMetrics> BodeMetrics { get; }
    public IReadOnlyList<SignalDescriptor> Signals { get; }

    private WaveformDataset(
        string datasetId,
        string caseId,
        string axisName,
        string axisUnit,
        bool isComplex,
        double[] axis,
        Dictionary<string, double[]> series,
        Dictionary<string, double[]> phaseDeg,
        Dictionary<string, double[]> complexReal,
        Dictionary<string, double[]> complexImag,
        Dictionary<string, BodeTraceMetrics> bodeMetrics,
        IReadOnlyList<SignalDescriptor> signals)
    {
        DatasetId = datasetId;
        CaseId = caseId;
        AxisName = axisName;
        AxisUnit = axisUnit;
        IsComplex = isComplex;
        Axis = axis;
        Series = series;
        SignalComparer = series.Comparer;
        PhaseDeg = phaseDeg;
        ComplexReal = complexReal;
        ComplexImag = complexImag;
        BodeMetrics = bodeMetrics;
        Signals = signals;
    }

    /// <summary>
    /// Materializes a <see cref="WaveformDataset"/> from a simulation result using <see cref="SimdWaveformOps"/>.
    /// </summary>
    public static WaveformDataset FromManifest(ResultManifestIr manifest, string? datasetId = null)
    {
        ArgumentNullException.ThrowIfNull(manifest);
        string id = string.IsNullOrWhiteSpace(datasetId) ? Guid.NewGuid().ToString("N")[..12] : datasetId;

        // FST carries HDL identifiers. Preserve SPICE's traditional
        // case-insensitive probe lookup for the other result backends.
        var series = new Dictionary<string, double[]>(manifest.BackendId == "import_fst"
            ? StringComparer.Ordinal : StringComparer.OrdinalIgnoreCase);
        var phaseDeg = new Dictionary<string, double[]>(StringComparer.OrdinalIgnoreCase);
        var complexReal = new Dictionary<string, double[]>(StringComparer.OrdinalIgnoreCase);
        var complexImag = new Dictionary<string, double[]>(StringComparer.OrdinalIgnoreCase);
        var bode = new Dictionary<string, BodeTraceMetrics>(StringComparer.OrdinalIgnoreCase);

        if (manifest.RealData is not null)
        {
            var axis = SimdWaveformOps.AsReadOnlySpan(manifest.RealData.AxisValues).ToArray();
            foreach (var (sig, vals) in manifest.RealData.SignalValues)
            {
                series[sig] = SimdWaveformOps.AsReadOnlySpan(vals).ToArray();
            }
            return new WaveformDataset(
                id,
                manifest.CaseId,
                manifest.RealData.AxisName,
                manifest.RealData.AxisUnit,
                isComplex: false,
                axis,
                series,
                phaseDeg,
                complexReal,
                complexImag,
                bode,
                manifest.Signals);
        }

        if (manifest.ComplexData is not null)
        {
            var axis = SimdWaveformOps.AsReadOnlySpan(manifest.ComplexData.AxisValues).ToArray();
            bool isFreqAxis = manifest.ComplexData.AxisUnit.Contains("Hz", StringComparison.OrdinalIgnoreCase) ||
                              manifest.ComplexData.AxisName.Contains("freq", StringComparison.OrdinalIgnoreCase);
            foreach (var (sig, vals) in manifest.ComplexData.SignalValues)
            {
                var span = SimdWaveformOps.AsReadOnlySpan(vals);
                var mag = new double[span.Length];
                var db = new double[span.Length];
                var ph = new double[span.Length];
                var re = new double[span.Length];
                var im = new double[span.Length];

                SimdWaveformOps.ComplexMagnitude(span, mag);
                SimdWaveformOps.MagnitudeToDb(mag, db, 1e-30);
                SimdWaveformOps.ComplexPhaseDeg(span, ph);
                WaveformSessionEngine.UnwrapPhaseDegInPlace(ph);

                for (int i = 0; i < span.Length; ++i)
                {
                    re[i] = span[i].Real;
                    im[i] = span[i].Imaginary;
                }

                series[sig] = mag;
                phaseDeg[sig] = ph;
                complexReal[sig] = re;
                complexImag[sig] = im;

                if (isFreqAxis && axis.Length >= 2)
                {
                    bode[sig] = WaveformSessionEngine.ComputeBodeMetrics(sig, axis, db, ph);
                }
            }

            return new WaveformDataset(
                id,
                manifest.CaseId,
                manifest.ComplexData.AxisName,
                manifest.ComplexData.AxisUnit,
                isComplex: true,
                axis,
                series,
                phaseDeg,
                complexReal,
                complexImag,
                bode,
                manifest.Signals);
        }

        return new WaveformDataset(
            id,
            manifest.CaseId,
            "x",
            "",
            isComplex: false,
            [],
            series,
            phaseDeg,
            complexReal,
            complexImag,
            bode,
            manifest.Signals);
    }

    public bool TryGetSeries(string signalId, out double[] values) =>
        Series.TryGetValue(signalId, out values!);

    public bool TryGetPhaseDeg(string signalId, out double[] values) =>
        PhaseDeg.TryGetValue(signalId, out values!);

    public bool TryGetComplexReal(string signalId, out double[] values) =>
        ComplexReal.TryGetValue(signalId, out values!);

    public bool TryGetComplexImag(string signalId, out double[] values) =>
        ComplexImag.TryGetValue(signalId, out values!);
}

/// <summary>
/// Thread-safe bounded LRU cache of recent <see cref="WaveformDataset"/> snapshots for interactive
/// viewport slicing, dual-cursor measurement, and trace math evaluation.
/// </summary>
public sealed class WaveformDatasetStore
{
    private readonly int _capacity;
    private readonly object _gate = new();
    private readonly Dictionary<string, WaveformDataset> _byId = new(StringComparer.Ordinal);
    private readonly LinkedList<string> _lru = new();

    public WaveformDatasetStore(int capacity = 24)
    {
        if (capacity < 1) throw new ArgumentOutOfRangeException(nameof(capacity));
        _capacity = capacity;
    }

    public WaveformDataset Store(ResultManifestIr manifest)
    {
        var ds = WaveformDataset.FromManifest(manifest);
        Store(ds);
        return ds;
    }

    public void Store(WaveformDataset dataset)
    {
        ArgumentNullException.ThrowIfNull(dataset);
        lock (_gate)
        {
            if (_byId.ContainsKey(dataset.DatasetId))
            {
                _lru.Remove(dataset.DatasetId);
            }
            _byId[dataset.DatasetId] = dataset;
            _lru.AddFirst(dataset.DatasetId);
            while (_lru.Count > _capacity && _lru.Last is not null)
            {
                var evict = _lru.Last.Value;
                _lru.RemoveLast();
                _byId.Remove(evict);
            }
        }
    }

    public bool TryGet(string datasetId, out WaveformDataset dataset)
    {
        lock (_gate)
        {
            if (_byId.TryGetValue(datasetId, out var found))
            {
                _lru.Remove(datasetId);
                _lru.AddFirst(datasetId);
                dataset = found;
                return true;
            }
        }
        dataset = null!;
        return false;
    }
}

/// <summary>
/// SPICE-native waveform analytics, SIMD peak-preserving viewport decimation, Bode stability
/// extraction, and trace-math evaluator backed by <see cref="SimdWaveformOps"/>.
/// </summary>
public static partial class WaveformSessionEngine
{
    /// <summary>
    /// Unwraps phase discontinuities greater than 180 degrees in-place so Bode phase traces
    /// remain continuous across +/-180 degree boundaries.
    /// </summary>
    public static void UnwrapPhaseDegInPlace(Span<double> phaseDeg)
    {
        if (phaseDeg.Length < 2) return;
        double offset = 0.0;
        double prev = phaseDeg[0];
        for (int i = 1; i < phaseDeg.Length; ++i)
        {
            double cur = phaseDeg[i];
            if (!double.IsFinite(cur) || !double.IsFinite(prev))
            {
                prev = cur;
                continue;
            }
            double delta = cur - prev;
            while (delta > 180.0) { offset -= 360.0; delta -= 360.0; }
            while (delta < -180.0) { offset += 360.0; delta += 360.0; }
            prev = cur;
            phaseDeg[i] = cur + offset;
        }
    }

    /// <summary>
    /// Extracts -3 dB bandwidth, unity-gain frequency, phase margin, and gain margin from a
    /// frequency-domain magnitude (dB) and unwrapped phase (deg) curve using log-frequency interpolation.
    /// </summary>
    public static BodeTraceMetrics ComputeBodeMetrics(
        string signalId,
        ReadOnlySpan<double> freqsHz,
        ReadOnlySpan<double> magDb,
        ReadOnlySpan<double> phaseDeg)
    {
        if (freqsHz.Length == 0 || magDb.Length == 0)
        {
            return new BodeTraceMetrics(signalId, double.NaN, null, null, null, null, null);
        }

        int n = Math.Min(freqsHz.Length, magDb.Length);
        double dcDb = magDb[0];
        double target3Db = dcDb - 3.0;
        double? cutoff3Db = null;
        double? unityFreq = null;
        double? phaseMargin = null;
        double? phase180Freq = null;
        double? gainMargin = null;

        for (int i = 1; i < n; ++i)
        {
            double f0 = freqsHz[i - 1], f1 = freqsHz[i];
            if (!(f0 > 0.0) || !(f1 > 0.0)) continue;
            double m0 = magDb[i - 1], m1 = magDb[i];

            if (!cutoff3Db.HasValue && m0 >= target3Db && m1 <= target3Db && Math.Abs(m0 - m1) > 1e-12)
            {
                double frac = (m0 - target3Db) / (m0 - m1);
                cutoff3Db = LogInterpFreq(f0, f1, frac);
            }

            if (!unityFreq.HasValue && m0 >= 0.0 && m1 <= 0.0 && Math.Abs(m0 - m1) > 1e-12)
            {
                double frac = m0 / (m0 - m1);
                unityFreq = LogInterpFreq(f0, f1, frac);
                if (i < phaseDeg.Length)
                {
                    double pAtUnity = phaseDeg[i - 1] + frac * (phaseDeg[i] - phaseDeg[i - 1]);
                    phaseMargin = 180.0 + pAtUnity;
                }
            }

            if (!phase180Freq.HasValue && i < phaseDeg.Length)
            {
                double p0 = phaseDeg[i - 1], p1 = phaseDeg[i];
                if (p0 >= -180.0 && p1 <= -180.0 && Math.Abs(p0 - p1) > 1e-12)
                {
                    double frac = (p0 - (-180.0)) / (p0 - p1);
                    phase180Freq = LogInterpFreq(f0, f1, frac);
                    double mAt180 = m0 + frac * (m1 - m0);
                    gainMargin = -mAt180;
                }
            }
        }

        return new BodeTraceMetrics(signalId, dcDb, cutoff3Db, unityFreq, phaseMargin, phase180Freq, gainMargin);
    }

    /// <summary>
    /// Extracts a zoomed viewport slice of <paramref name="dataset"/> using binary search and
    /// peak-preserving SIMD <see cref="SimdWaveformOps.MinMaxDecimate"/> when the visible slice
    /// exceeds <c>maxBuckets * 2</c> points. Also evaluates optional derived trace math expressions.
    /// </summary>
    public static WaveformViewportSlice SliceViewport(
        WaveformDataset dataset,
        double? xMin = null,
        double? xMax = null,
        int maxBuckets = 2048,
        IReadOnlyList<string>? signals = null,
        IReadOnlyList<string>? expressions = null)
    {
        ArgumentNullException.ThrowIfNull(dataset);
        int total = dataset.Axis.Length;
        if (total == 0)
        {
            return new WaveformViewportSlice(
                dataset.DatasetId, dataset.AxisName, dataset.AxisUnit, dataset.IsComplex,
                0, 0, false, [], new Dictionary<string, double[]>());
        }

        var (startIdx, endIdx) = FindViewportIndexRange(dataset.Axis, xMin, xMax);
        int len = endIdx - startIdx + 1;
        var axisSlice = dataset.Axis.AsSpan(startIdx, len);
        bool decimate = maxBuckets >= 1 && len > maxBuckets * 2;

        IEnumerable<string> selectedSignals = (signals is { Count: > 0 })
            ? signals
            : dataset.Series.Keys;

        double[] outAxis = decimate ? [] : axisSlice.ToArray();
        var outSeries = new Dictionary<string, double[]>(dataset.SignalComparer);
        var outPhase = dataset.IsComplex ? new Dictionary<string, double[]>(StringComparer.OrdinalIgnoreCase) : null;
        var outRe = dataset.IsComplex ? new Dictionary<string, double[]>(StringComparer.OrdinalIgnoreCase) : null;
        var outIm = dataset.IsComplex ? new Dictionary<string, double[]>(StringComparer.OrdinalIgnoreCase) : null;

        foreach (var sig in selectedSignals)
        {
            if (!dataset.TryGetSeries(sig, out var fullVals) || fullVals.Length != total)
            {
                continue;
            }
            var valSlice = fullVals.AsSpan(startIdx, len);
            if (decimate)
            {
                var (da, dv) = SimdWaveformOps.MinMaxDecimate(axisSlice, valSlice, maxBuckets);
                if (outAxis.Length == 0) outAxis = da;
                outSeries[sig] = dv;
            }
            else
            {
                outSeries[sig] = valSlice.ToArray();
            }

            if (dataset.IsComplex)
            {
                if (dataset.TryGetPhaseDeg(sig, out var ph) && ph.Length == total)
                {
                    var ps = ph.AsSpan(startIdx, len);
                    outPhase![sig] = decimate ? SimdWaveformOps.MinMaxDecimate(axisSlice, ps, maxBuckets).Values : ps.ToArray();
                }
                if (dataset.TryGetComplexReal(sig, out var re) && re.Length == total)
                {
                    var rs = re.AsSpan(startIdx, len);
                    outRe![sig] = decimate ? SimdWaveformOps.MinMaxDecimate(axisSlice, rs, maxBuckets).Values : rs.ToArray();
                }
                if (dataset.TryGetComplexImag(sig, out var im) && im.Length == total)
                {
                    var ims = im.AsSpan(startIdx, len);
                    outIm![sig] = decimate ? SimdWaveformOps.MinMaxDecimate(axisSlice, ims, maxBuckets).Values : ims.ToArray();
                }
            }
        }

        if (expressions is not null)
        {
            foreach (var expr in expressions)
            {
                if (string.IsNullOrWhiteSpace(expr)) continue;
                var evaluated = EvaluateExpression(dataset, expr);
                var evSlice = evaluated.AsSpan(startIdx, len);
                if (decimate)
                {
                    var (da, dv) = SimdWaveformOps.MinMaxDecimate(axisSlice, evSlice, maxBuckets);
                    if (outAxis.Length == 0) outAxis = da;
                    outSeries[expr.Trim()] = dv;
                }
                else
                {
                    outSeries[expr.Trim()] = evSlice.ToArray();
                }
            }
        }

        if (outAxis.Length == 0)
        {
            outAxis = decimate
                ? SimdWaveformOps.MinMaxDecimate(axisSlice, axisSlice, maxBuckets).Axis
                : axisSlice.ToArray();
        }

        return new WaveformViewportSlice(
            dataset.DatasetId,
            dataset.AxisName,
            dataset.AxisUnit,
            dataset.IsComplex,
            total,
            outAxis.Length,
            decimate,
            outAxis,
            outSeries,
            outPhase,
            outRe,
            outIm,
            dataset.BodeMetrics.Count > 0 ? dataset.BodeMetrics : null);
    }

    /// <summary>
    /// Computes SIMD-accelerated windowed measurements (Min, Max, Peak-to-Peak, Mean, RMS,
    /// StdDev, Trapezoidal Integral) and dual-cursor deltas over <paramref name="signalOrExpression"/>.
    /// </summary>
    public static WaveformWindowMeasurement MeasureWindow(
        WaveformDataset dataset,
        string signalOrExpression,
        double? cursorAX = null,
        double? cursorBX = null)
    {
        ArgumentNullException.ThrowIfNull(dataset);
        if (string.IsNullOrWhiteSpace(signalOrExpression))
        {
            throw new ArgumentException("Signal or expression cannot be empty.", nameof(signalOrExpression));
        }

        double[] fullValues = dataset.TryGetSeries(signalOrExpression.Trim(), out var direct)
            ? direct
            : EvaluateExpression(dataset, signalOrExpression);

        int n = Math.Min(dataset.Axis.Length, fullValues.Length);
        if (n == 0)
        {
            return new WaveformWindowMeasurement(
                signalOrExpression.Trim(), 0, double.NaN, double.NaN,
                double.NaN, double.NaN, double.NaN, double.NaN, double.NaN, double.NaN, 0.0,
                null, null, null, null, null, null, null, null);
        }

        double? winLo = null, winHi = null;
        if (cursorAX.HasValue && cursorBX.HasValue)
        {
            winLo = Math.Min(cursorAX.Value, cursorBX.Value);
            winHi = Math.Max(cursorAX.Value, cursorBX.Value);
        }

        var (sIdx, eIdx) = FindViewportIndexRange(dataset.Axis, winLo, winHi);
        int len = eIdx - sIdx + 1;
        var axisSpan = dataset.Axis.AsSpan(sIdx, len);
        var valSpan = fullValues.AsSpan(sIdx, len);

        var (minV, maxV) = SimdWaveformOps.MinMax(valSpan);
        var (meanV, stdV) = SimdWaveformOps.MeanAndStdDev(valSpan);
        double rmsV = SimdWaveformOps.Rms(valSpan);
        double integV = SimdWaveformOps.TrapezoidalIntegral(axisSpan, valSpan);

        double? valA = cursorAX.HasValue ? InterpolateAt(dataset.Axis, fullValues, cursorAX.Value) : null;
        double? valB = cursorBX.HasValue ? InterpolateAt(dataset.Axis, fullValues, cursorBX.Value) : null;
        double? dx = (cursorAX.HasValue && cursorBX.HasValue) ? cursorBX.Value - cursorAX.Value : null;
        double? invDx = (dx.HasValue && Math.Abs(dx.Value) > 1e-30) ? 1.0 / Math.Abs(dx.Value) : null;
        double? dy = (valA.HasValue && valB.HasValue) ? valB.Value - valA.Value : null;
        double? slope = (dx.HasValue && dy.HasValue && Math.Abs(dx.Value) > 1e-30) ? dy.Value / dx.Value : null;

        dataset.BodeMetrics.TryGetValue(signalOrExpression.Trim(), out var bode);

        return new WaveformWindowMeasurement(
            signalOrExpression.Trim(),
            len,
            axisSpan[0],
            axisSpan[^1],
            minV,
            maxV,
            maxV - minV,
            meanV,
            rmsV,
            stdV,
            integV,
            cursorAX,
            valA,
            cursorBX,
            valB,
            dx,
            invDx,
            dy,
            slope,
            bode);
    }

    /// <summary>
    /// Evaluates a SPICE waveform math expression (e.g., <c>v(in) - v(out)</c>, <c>v(a,b)</c>,
    /// <c>v(out) * i(v1)</c>, <c>db(v(out))</c>, <c>ph(v(out))</c>, <c>d(v(out))</c>, <c>integ(v(out))</c>)
    /// over <paramref name="dataset"/> using <see cref="SimdWaveformOps"/> for vector primitives.
    /// </summary>
    public static double[] EvaluateExpression(WaveformDataset dataset, string expression)
    {
        ArgumentNullException.ThrowIfNull(dataset);
        if (string.IsNullOrWhiteSpace(expression))
        {
            throw new ArgumentException("Waveform expression cannot be empty.", nameof(expression));
        }

        var parser = new WaveformExprParser(dataset, expression);
        var result = parser.ParseFull();
        return result;
    }

    internal static (int StartIndex, int EndIndex) FindViewportIndexRange(
        double[] axis,
        double? xMin,
        double? xMax)
    {
        int n = axis.Length;
        if (n <= 1) return (0, Math.Max(0, n - 1));
        if (!xMin.HasValue && !xMax.HasValue) return (0, n - 1);

        bool ascending = axis[^1] >= axis[0];
        if (!ascending)
        {
            // Non-monotonic axis fallback: return full range so we never clip out-of-order sweeps.
            return (0, n - 1);
        }

        double lo = xMin ?? axis[0];
        double hi = xMax ?? axis[^1];
        if (lo > hi) (lo, hi) = (hi, lo);

        int s = LowerBound(axis, lo);
        int e = UpperBound(axis, hi);

        // Include 1 guard sample on each side so plotted line segments reach the viewport edge cleanly.
        s = Math.Clamp(s - 1, 0, n - 1);
        e = Math.Clamp(e, s, n - 1);
        return (s, e);
    }

    private static int LowerBound(double[] arr, double target)
    {
        int lo = 0, hi = arr.Length;
        while (lo < hi)
        {
            int mid = lo + ((hi - lo) >> 1);
            if (arr[mid] < target) lo = mid + 1;
            else hi = mid;
        }
        return lo;
    }

    private static int UpperBound(double[] arr, double target)
    {
        int lo = 0, hi = arr.Length;
        while (lo < hi)
        {
            int mid = lo + ((hi - lo) >> 1);
            if (arr[mid] <= target) lo = mid + 1;
            else hi = mid;
        }
        return lo;
    }

    private static double InterpolateAt(double[] axis, double[] values, double x)
    {
        int n = Math.Min(axis.Length, values.Length);
        if (n == 0) return double.NaN;
        if (n == 1) return values[0];

        if (axis[^1] >= axis[0])
        {
            if (x <= axis[0]) return values[0];
            if (x >= axis[n - 1]) return values[n - 1];
            int idx = LowerBound(axis, x);
            if (idx <= 0) return values[0];
            if (idx >= n) return values[n - 1];
            double x0 = axis[idx - 1], x1 = axis[idx];
            double dx = x1 - x0;
            if (Math.Abs(dx) <= 1e-30) return values[idx];
            double t = (x - x0) / dx;
            return values[idx - 1] + t * (values[idx] - values[idx - 1]);
        }

        // Nearest-point fallback for non-monotonic axes.
        int best = 0;
        double bestDist = Math.Abs(axis[0] - x);
        for (int i = 1; i < n; ++i)
        {
            double d = Math.Abs(axis[i] - x);
            if (d < bestDist) { bestDist = d; best = i; }
        }
        return values[best];
    }

    private static double LogInterpFreq(double f0, double f1, double frac)
    {
        double l0 = Math.Log10(f0);
        double l1 = Math.Log10(f1);
        return Math.Pow(10.0, l0 + Math.Clamp(frac, 0.0, 1.0) * (l1 - l0));
    }

    /// <summary>
    /// Deterministic recursive-descent parser &amp; vectorized evaluator for SPICE waveform math.
    /// </summary>
    private sealed class WaveformExprParser
    {
        private readonly WaveformDataset _ds;
        private readonly string _src;
        private readonly int _n;
        private int _pos;

        public WaveformExprParser(WaveformDataset ds, string src)
        {
            _ds = ds;
            _src = src;
            _n = ds.Axis.Length;
        }

        public double[] ParseFull()
        {
            var v = ParseAddSub();
            SkipWs();
            if (_pos < _src.Length)
            {
                throw new FormatException($"Unexpected token '{_src[_pos..]}' at column {_pos + 1} in waveform expression '{_src}'.");
            }
            return v;
        }

        private double[] ParseAddSub()
        {
            var left = ParseMulDiv();
            while (true)
            {
                SkipWs();
                if (Match('+'))
                {
                    var right = ParseMulDiv();
                    SimdWaveformOps.Axpy(left, 1.0, right);
                }
                else if (Match('-'))
                {
                    var right = ParseMulDiv();
                    SimdWaveformOps.Axpy(left, -1.0, right);
                }
                else break;
            }
            return left;
        }

        private double[] ParseMulDiv()
        {
            var left = ParsePower();
            while (true)
            {
                SkipWs();
                if (Match('*'))
                {
                    var right = ParsePower();
                    for (int i = 0; i < _n; ++i) left[i] *= right[i];
                }
                else if (Match('/'))
                {
                    var right = ParsePower();
                    for (int i = 0; i < _n; ++i) left[i] = Math.Abs(right[i]) > 1e-300 ? left[i] / right[i] : double.NaN;
                }
                else break;
            }
            return left;
        }

        private double[] ParsePower()
        {
            var left = ParseUnary();
            SkipWs();
            if (Match('^'))
            {
                var right = ParseUnary();
                for (int i = 0; i < _n; ++i) left[i] = Math.Pow(left[i], right[i]);
            }
            return left;
        }

        private double[] ParseUnary()
        {
            SkipWs();
            if (Match('+')) return ParseUnary();
            if (Match('-'))
            {
                var v = ParseUnary();
                SimdWaveformOps.ScaleOffset(v, v, -1.0, 0.0);
                return v;
            }
            return ParsePrimary();
        }

        private double[] ParsePrimary()
        {
            SkipWs();
            if (_pos >= _src.Length)
            {
                throw new FormatException($"Unexpected end of waveform expression '{_src}'.");
            }

            if (Match('('))
            {
                var inner = ParseAddSub();
                SkipWs();
                if (!Match(')'))
                {
                    throw new FormatException($"Missing closing ')' at column {_pos + 1} in '{_src}'.");
                }
                return inner;
            }

            if (char.IsDigit(_src[_pos]) || _src[_pos] == '.')
            {
                double scalar = ParseNumberWithSuffix();
                return Broadcast(scalar);
            }

            if (char.IsLetter(_src[_pos]) || _src[_pos] == '_')
            {
                string ident = ParseIdentifier();
                SkipWs();
                if (_pos < _src.Length && _src[_pos] == '(')
                {
                    return ParseCallOrProbe(ident);
                }

                // Bare signal name or constant (e.g., s11, s21, pi, x, time, freq)
                if (_ds.TryGetSeries(ident, out var bare)) return (double[])bare.Clone();
                if (ident.Equals("pi", StringComparison.OrdinalIgnoreCase)) return Broadcast(Math.PI);
                if (ident.Equals("x", StringComparison.OrdinalIgnoreCase) ||
                    ident.Equals("time", StringComparison.OrdinalIgnoreCase) ||
                    ident.Equals("freq", StringComparison.OrdinalIgnoreCase) ||
                    ident.Equals(_ds.AxisName, StringComparison.OrdinalIgnoreCase))
                {
                    return (double[])_ds.Axis.Clone();
                }

                throw new KeyNotFoundException($"Unknown signal or identifier '{ident}' in waveform expression '{_src}'.");
            }

            throw new FormatException($"Unexpected character '{_src[_pos]}' at column {_pos + 1} in '{_src}'.");
        }

        private double[] ParseCallOrProbe(string ident)
        {
            string lower = ident.ToLowerInvariant();

            // SPICE voltage/current probe syntax: v(out), v(a,b), i(v1)
            if (lower is "v" or "i")
            {
                string rawArg = ReadBalancedParenContent();
                if (lower == "v" && rawArg.Contains(','))
                {
                    var parts = rawArg.Split(',', 2, StringSplitOptions.TrimEntries);
                    var a = ResolveSignal($"v({parts[0]})", parts[0]);
                    var b = ResolveSignal($"v({parts[1]})", parts[1]);
                    SimdWaveformOps.Axpy(a, -1.0, b);
                    return a;
                }
                return ResolveSignal($"{lower}({rawArg.Trim()})", rawArg.Trim());
            }

            // Complex-accessor functions that can take a raw signal reference directly (e.g. ph(v(out)), re(s11))
            if (lower is "ph" or "phase" or "re" or "im" or "mag")
            {
                int saved = _pos;
                string rawArg = ReadBalancedParenContent().Trim();
                if (lower is "ph" or "phase")
                {
                    if (_ds.TryGetPhaseDeg(rawArg, out var ph)) return (double[])ph.Clone();
                    throw new KeyNotFoundException($"No complex phase data available for '{rawArg}'.");
                }
                if (lower == "re")
                {
                    if (_ds.TryGetComplexReal(rawArg, out var re)) return (double[])re.Clone();
                    if (_ds.TryGetSeries(rawArg, out var r)) return (double[])r.Clone();
                    throw new KeyNotFoundException($"Signal '{rawArg}' not found for re().");
                }
                if (lower == "im")
                {
                    if (_ds.TryGetComplexImag(rawArg, out var im)) return (double[])im.Clone();
                    if (_ds.TryGetSeries(rawArg, out _)) return new double[_n];
                    throw new KeyNotFoundException($"Signal '{rawArg}' not found for im().");
                }
                // mag(...) falls through to expression evaluation if not a direct signal
                if (lower == "mag" && _ds.TryGetSeries(rawArg, out var directMag))
                {
                    return (double[])directMag.Clone();
                }
                _pos = saved;
            }

            // General unary math / calculus / reduction functions over arbitrary sub-expressions
            if (!Match('(')) throw new FormatException($"Expected '(' after '{ident}'.");
            var arg = ParseAddSub();
            SkipWs();
            if (!Match(')')) throw new FormatException($"Missing ')' for call '{ident}(...)' in '{_src}'.");

            switch (lower)
            {
                case "abs":
                case "mag":
                    for (int i = 0; i < _n; ++i) arg[i] = Math.Abs(arg[i]);
                    return arg;
                case "db":
                    for (int i = 0; i < _n; ++i) arg[i] = Math.Abs(arg[i]);
                    SimdWaveformOps.MagnitudeToDb(arg, arg, 1e-30);
                    return arg;
                case "sqrt":
                    for (int i = 0; i < _n; ++i) arg[i] = arg[i] >= 0.0 ? Math.Sqrt(arg[i]) : double.NaN;
                    return arg;
                case "log10":
                    for (int i = 0; i < _n; ++i) arg[i] = Math.Log10(Math.Max(Math.Abs(arg[i]), 1e-300));
                    return arg;
                case "ln":
                case "log":
                    for (int i = 0; i < _n; ++i) arg[i] = Math.Log(Math.Max(Math.Abs(arg[i]), 1e-300));
                    return arg;
                case "exp":
                    for (int i = 0; i < _n; ++i) arg[i] = Math.Exp(Math.Clamp(arg[i], -700.0, 700.0));
                    return arg;
                case "sin":
                    for (int i = 0; i < _n; ++i) arg[i] = Math.Sin(arg[i]);
                    return arg;
                case "cos":
                    for (int i = 0; i < _n; ++i) arg[i] = Math.Cos(arg[i]);
                    return arg;
                case "d":
                case "deriv":
                    return ComputeDerivative(_ds.Axis, arg);
                case "integ":
                case "idt":
                    return ComputeCumulativeIntegral(_ds.Axis, arg);
                case "min":
                    return Broadcast(SimdWaveformOps.Min(arg));
                case "max":
                    return Broadcast(SimdWaveformOps.Max(arg));
                case "avg":
                case "mean":
                    return Broadcast(SimdWaveformOps.Mean(arg));
                case "rms":
                    return Broadcast(SimdWaveformOps.Rms(arg));
                default:
                    throw new FormatException($"Unsupported waveform function '{ident}' in '{_src}'.");
            }
        }

        private double[] ResolveSignal(string fullKey, string bareKey)
        {
            if (_ds.TryGetSeries(fullKey, out var exact)) return (double[])exact.Clone();
            if (_ds.TryGetSeries(bareKey, out var alt)) return (double[])alt.Clone();
            if (bareKey == "0" || bareKey.Equals("gnd", StringComparison.OrdinalIgnoreCase))
            {
                return new double[_n];
            }
            throw new KeyNotFoundException($"Signal '{fullKey}' not found in dataset (available: {string.Join(", ", _ds.Series.Keys)}).");
        }

        private string ReadBalancedParenContent()
        {
            if (!Match('(')) throw new FormatException($"Expected '(' at column {_pos + 1} in '{_src}'.");
            int start = _pos;
            int depth = 1;
            while (_pos < _src.Length && depth > 0)
            {
                char ch = _src[_pos++];
                if (ch == '(') depth++;
                else if (ch == ')') depth--;
            }
            if (depth != 0) throw new FormatException($"Unclosed '(' in waveform expression '{_src}'.");
            return _src.Substring(start, _pos - start - 1);
        }

        private double ParseNumberWithSuffix()
        {
            int start = _pos;
            while (_pos < _src.Length && (char.IsDigit(_src[_pos]) || _src[_pos] == '.')) _pos++;
            if (_pos < _src.Length && (_src[_pos] == 'e' || _src[_pos] == 'E'))
            {
                int expPos = _pos + 1;
                if (expPos < _src.Length && (_src[expPos] == '+' || _src[expPos] == '-')) expPos++;
                if (expPos < _src.Length && char.IsDigit(_src[expPos]))
                {
                    _pos = expPos;
                    while (_pos < _src.Length && char.IsDigit(_src[_pos])) _pos++;
                }
            }

            double val = double.Parse(_src.AsSpan(start, _pos - start), NumberStyles.Float, CultureInfo.InvariantCulture);

            // Optional SPICE SI suffix (f, p, n, u, m, k, meg, g, t)
            int sufStart = _pos;
            while (_pos < _src.Length && char.IsLetter(_src[_pos])) _pos++;
            if (_pos > sufStart)
            {
                string suf = _src.Substring(sufStart, _pos - sufStart).ToLowerInvariant();
                double mult = suf switch
                {
                    "f" => 1e-15,
                    "p" => 1e-12,
                    "n" => 1e-9,
                    "u" => 1e-6,
                    "m" => 1e-3,
                    "k" => 1e3,
                    "meg" => 1e6,
                    "g" => 1e9,
                    "t" => 1e12,
                    _ => throw new FormatException($"Unknown numeric suffix '{suf}' in waveform expression '{_src}'.")
                };
                val *= mult;
            }
            return val;
        }

        private string ParseIdentifier()
        {
            int start = _pos;
            while (_pos < _src.Length && (char.IsLetterOrDigit(_src[_pos]) || _src[_pos] is '_' or '.' or ':')) _pos++;
            return _src.Substring(start, _pos - start);
        }

        private double[] Broadcast(double value)
        {
            var arr = new double[_n];
            Array.Fill(arr, value);
            return arr;
        }

        private static double[] ComputeDerivative(double[] axis, double[] y)
        {
            int n = Math.Min(axis.Length, y.Length);
            var dy = new double[n];
            if (n < 2) return dy;
            for (int i = 0; i < n; ++i)
            {
                int i0 = Math.Max(0, i - 1);
                int i1 = Math.Min(n - 1, i + 1);
                double dx = axis[i1] - axis[i0];
                dy[i] = Math.Abs(dx) > 1e-30 ? (y[i1] - y[i0]) / dx : 0.0;
            }
            return dy;
        }

        private static double[] ComputeCumulativeIntegral(double[] axis, double[] y)
        {
            int n = Math.Min(axis.Length, y.Length);
            var acc = new double[n];
            double sum = 0.0;
            for (int i = 1; i < n; ++i)
            {
                sum += 0.5 * (axis[i] - axis[i - 1]) * (y[i] + y[i - 1]);
                acc[i] = sum;
            }
            return acc;
        }

        private void SkipWs()
        {
            while (_pos < _src.Length && char.IsWhiteSpace(_src[_pos])) _pos++;
        }

        private bool Match(char expected)
        {
            if (_pos < _src.Length && _src[_pos] == expected)
            {
                _pos++;
                return true;
            }
            return false;
        }
    }
}
