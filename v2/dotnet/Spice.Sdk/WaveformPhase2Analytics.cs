using System.Globalization;
using System.Numerics;
using System.Text;

namespace Spice.Sdk;

/// <summary>
/// Single harmonic component identified in an FFT spectrum.
/// </summary>
public sealed record HarmonicPeak(
    int Order,
    double FrequencyHz,
    double MagnitudeLinear,
    double MagnitudeDb,
    double RelativeDb);

/// <summary>
/// Single-sided FFT spectrum and full distortion/noise summary (THD, SNR, SINAD, SFDR, ENOB)
/// computed from a transient waveform trace.
/// </summary>
public sealed record FftSpectrumResult(
    string DatasetId,
    string Expression,
    string Window,
    int FftSize,
    double SampleRateHz,
    double FrequencyResolutionHz,
    double[] FrequenciesHz,
    double[] MagnitudeLinear,
    double[] MagnitudeDb,
    double FundamentalHz,
    double FundamentalPeak,
    double FundamentalDb,
    double ThdPercent,
    double NoiseFloorDb,
    double ThdDb = -200.0,
    double SnrDb = 0.0,
    double SinadDb = 0.0,
    double SfdrDb = 0.0,
    double EnobBits = 0.0,
    HarmonicPeak[]? Harmonics = null);

/// <summary>
/// Folded eye diagram traces and eye-opening metrics for a transient waveform.
/// </summary>
public sealed record EyeDiagramResult(
    string DatasetId,
    string Expression,
    double UnitIntervalS,
    int UiSpan,
    double[] PhaseAxisS,
    double[][] Traces,
    double ThresholdV,
    double EyeHeightV,
    double EyeWidthS,
    double JitterPeakToPeakS);

/// <summary>
/// Per-point envelope statistics across a family of multi-run / corner / .STEP / Monte Carlo waveforms.
/// </summary>
public sealed record WaveformFamilyEnvelope(
    string Expression,
    string AxisName,
    string AxisUnit,
    int RunCount,
    double[] Axis,
    double[] Min,
    double[] Max,
    double[] Mean,
    double[] StdDev,
    double[] Plus3Sigma,
    double[] Minus3Sigma);

/// <summary>
/// Single thresholded digital/mixed-signal transition event.
/// </summary>
public sealed record DigitalTransition(double Time, char State);

/// <summary>
/// Synchronized logic timing lane extracted from an analog or mixed-signal waveform trace.
/// </summary>
public sealed record DigitalLogicLane(
    string SignalId,
    double ThresholdV,
    double HysteresisV,
    int EdgeCount,
    double DutyCycle,
    DigitalTransition[] Transitions);

public static partial class WaveformSessionEngine
{
    /// <summary>
    /// Computes a single-sided FFT spectrum (linear magnitude, dB via <see cref="SimdWaveformOps.MagnitudeToDb"/>,
    /// fundamental frequency, and THD%) from a real transient trace or math expression.
    /// Non-uniform SPICE timesteps are resampled linearly onto a uniform power-of-two grid first.
    /// </summary>
    public static FftSpectrumResult ComputeFftSpectrum(
        WaveformDataset dataset,
        string expression,
        string window = "hann",
        double? tStart = null,
        double? tStop = null,
        int? maxFftPoints = null)
    {
        ArgumentNullException.ThrowIfNull(dataset);
        if (string.IsNullOrWhiteSpace(expression))
            throw new ArgumentException("Expression must not be empty.", nameof(expression));

        string expr = expression.Trim();
        double[] rawY = EvaluateExpression(dataset, expr);
        double[] rawX = dataset.Axis;
        int total = Math.Min(rawX.Length, rawY.Length);
        if (total < 4)
            throw new InvalidOperationException("FFT requires at least 4 samples.");

        double x0 = tStart ?? rawX[0];
        double x1 = tStop ?? rawX[total - 1];
        if (x1 < x0) (x0, x1) = (x1, x0);
        double span = x1 - x0;
        if (!(span > 0.0) || !double.IsFinite(span))
            throw new InvalidOperationException("FFT time span must be strictly positive and finite.");

        int idxStart = LowerBound(rawX, x0);
        int idxEnd = UpperBound(rawX, x1);
        int visibleCount = Math.Max(4, idxEnd - idxStart);

        int cap = Math.Clamp(maxFftPoints ?? 4096, 64, 65536);
        int fftSize = 64;
        while (fftSize < visibleCount && fftSize < cap)
        {
            fftSize <<= 1;
        }
        if (fftSize > cap) fftSize = cap;
        // Guarantee power of two.
        int pow2 = 64;
        while ((pow2 << 1) <= fftSize) pow2 <<= 1;
        fftSize = pow2;

        // Uniform linear resampling over [x0, x1) (exclude endpoint so periodic signals stay phase-coherent).
        double dt = span / fftSize;
        double sampleRate = 1.0 / dt;
        var buf = new Complex[fftSize];
        string winKind = string.IsNullOrWhiteSpace(window) ? "hann" : window.Trim().ToLowerInvariant();
        double winSum = 0.0;

        int cursor = Math.Max(0, idxStart - 1);
        for (int k = 0; k < fftSize; ++k)
        {
            double t = x0 + k * dt;
            while (cursor + 1 < total - 1 && rawX[cursor + 1] < t)
            {
                cursor++;
            }
            double sample = InterpolateAtCursor(rawX, rawY, total, cursor, t);
            double w = EvalWindow(winKind, k, fftSize);
            winSum += w;
            buf[k] = new Complex(sample * w, 0.0);
        }

        FftInPlace(buf);

        int bins = (fftSize / 2) + 1;
        var freqs = new double[bins];
        var magLin = new double[bins];
        var magDb = new double[bins];
        double df = sampleRate / fftSize;
        double norm = winSum > 0.0 ? (1.0 / winSum) : (1.0 / fftSize);

        for (int b = 0; b < bins; ++b)
        {
            freqs[b] = b * df;
            double scale = (b == 0 || b == bins - 1) ? norm : (2.0 * norm);
            magLin[b] = buf[b].Magnitude * scale;
        }

        SimdWaveformOps.MagnitudeToDb(magLin, magDb, 1e-15);

        // Fundamental peak (excluding DC bin 0).
        int fundBin = 1;
        double fundPeak = 0.0;
        for (int b = 1; b < bins; ++b)
        {
            if (magLin[b] > fundPeak)
            {
                fundPeak = magLin[b];
                fundBin = b;
            }
        }
        double fundHz = freqs[fundBin];
        double fundDb = magDb[fundBin];

        // Window main-lobe half-width (bins) so coherent/windowed power isn't leaked into noise/spurs.
        int lobe = winKind switch
        {
            "rect" or "rectangular" => 0,
            "blackman" or "flattop" or "blackmanharris" => 3,
            _ => 2
        };

        var excludedFromNoise = new bool[bins];
        excludedFromNoise[0] = true;
        for (int b = 1; b <= Math.Min(bins - 1, lobe); ++b) excludedFromNoise[b] = true;

        double sigPower = 0.0;
        int fLo = Math.Max(1, fundBin - lobe);
        int fHi = Math.Min(bins - 1, fundBin + lobe);
        for (int b = fLo; b <= fHi; ++b)
        {
            sigPower += magLin[b] * magLin[b];
            excludedFromNoise[b] = true;
        }
        if (sigPower <= 1e-30) sigPower = fundPeak * fundPeak;

        // Harmonics 2..10 (peak and integrated lobe power).
        var harmonics = new List<HarmonicPeak>(9);
        double harmPowerPeak = 0.0;
        double harmPowerLobe = 0.0;
        if (fundPeak > 1e-15 && fundBin >= 1)
        {
            for (int h = 2; h <= 10; ++h)
            {
                int center = fundBin * h;
                if (center >= bins) break;
                double peakH = 0.0;
                int peakBin = center;
                int lo = Math.Max(1, center - 1);
                int hi = Math.Min(bins - 1, center + 1);
                for (int b = lo; b <= hi; ++b)
                {
                    if (magLin[b] > peakH)
                    {
                        peakH = magLin[b];
                        peakBin = b;
                    }
                }
                harmPowerPeak += peakH * peakH;

                int hLo = Math.Max(1, peakBin - lobe);
                int hHi = Math.Min(bins - 1, peakBin + lobe);
                for (int b = hLo; b <= hHi; ++b)
                {
                    if (!excludedFromNoise[b])
                    {
                        harmPowerLobe += magLin[b] * magLin[b];
                        excludedFromNoise[b] = true;
                    }
                }

                double hDb = peakH > 1e-15 ? 20.0 * Math.Log10(peakH) : -300.0;
                harmonics.Add(new HarmonicPeak(
                    Order: h,
                    FrequencyHz: freqs[peakBin],
                    MagnitudeLinear: peakH,
                    MagnitudeDb: hDb,
                    RelativeDb: hDb - fundDb));
            }
        }

        // Noise power (all bins outside DC, fundamental lobe, and harmonic lobes) + highest spur for SFDR.
        double noisePower = 0.0;
        double maxSpur = 0.0;
        for (int b = 1; b < bins; ++b)
        {
            if (b < fLo || b > fHi)
            {
                if (b > lobe && magLin[b] > maxSpur) maxSpur = magLin[b];
            }
            if (!excludedFromNoise[b])
            {
                noisePower += magLin[b] * magLin[b];
            }
        }

        double thdPct = fundPeak > 1e-15 ? (Math.Sqrt(harmPowerPeak) / fundPeak) * 100.0 : 0.0;
        double thdDb = (sigPower > 1e-30 && harmPowerLobe > 1e-30)
            ? 10.0 * Math.Log10(harmPowerLobe / sigPower)
            : (thdPct > 1e-12 ? 20.0 * Math.Log10(thdPct / 100.0) : -200.0);
        double snrDb = (sigPower > 1e-30 && noisePower > 1e-30)
            ? 10.0 * Math.Log10(sigPower / noisePower)
            : (sigPower > 1e-30 ? 200.0 : 0.0);
        double noiseAndDist = noisePower + harmPowerLobe;
        double sinadDb = (sigPower > 1e-30 && noiseAndDist > 1e-30)
            ? 10.0 * Math.Log10(sigPower / noiseAndDist)
            : (sigPower > 1e-30 ? 200.0 : 0.0);
        double sfdrDb = (fundPeak > 1e-15 && maxSpur > 1e-15)
            ? 20.0 * Math.Log10(fundPeak / maxSpur)
            : (fundPeak > 1e-15 ? 200.0 : 0.0);
        double enobBits = Math.Max(0.0, (sinadDb - 1.76) / 6.02);

        // Median noise floor (dB) across non-DC bins.
        var sortedDb = new double[Math.Max(1, bins - 1)];
        Array.Copy(magDb, 1, sortedDb, 0, sortedDb.Length);
        Array.Sort(sortedDb);
        double noiseFloorDb = sortedDb[sortedDb.Length / 2];

        return new FftSpectrumResult(
            dataset.DatasetId,
            expr,
            winKind,
            fftSize,
            sampleRate,
            df,
            freqs,
            magLin,
            magDb,
            fundHz,
            fundPeak,
            fundDb,
            thdPct,
            noiseFloorDb,
            thdDb,
            snrDb,
            sinadDb,
            sfdrDb,
            enobBits,
            harmonics.ToArray());
    }

    /// <summary>
    /// Folds a transient waveform modulo <c>uiSpan * unitIntervalS</c> into a classic eye diagram
    /// and computes eye height, eye width, and peak-to-peak crossing jitter.
    /// </summary>
    public static EyeDiagramResult BuildEyeDiagram(
        WaveformDataset dataset,
        string expression,
        double unitIntervalS,
        double triggerOffsetS = 0.0,
        int uiSpan = 2,
        int samplesPerTrace = 128,
        int maxTraces = 64)
    {
        ArgumentNullException.ThrowIfNull(dataset);
        if (string.IsNullOrWhiteSpace(expression))
            throw new ArgumentException("Expression must not be empty.", nameof(expression));
        if (!(unitIntervalS > 0.0) || !double.IsFinite(unitIntervalS))
            throw new ArgumentOutOfRangeException(nameof(unitIntervalS), "Unit interval must be positive.");

        string expr = expression.Trim();
        double[] rawX = dataset.Axis;
        double[] rawY = EvaluateExpression(dataset, expr);
        int total = Math.Min(rawX.Length, rawY.Length);
        if (total < 4)
            throw new InvalidOperationException("Eye diagram requires at least 4 samples.");

        int spanUis = Math.Clamp(uiSpan, 1, 4);
        int pts = Math.Clamp(samplesPerTrace, 16, 512);
        int traceCap = Math.Clamp(maxTraces, 1, 256);
        double windowLen = spanUis * unitIntervalS;

        var phaseAxis = new double[pts];
        for (int i = 0; i < pts; ++i)
        {
            phaseAxis[i] = (windowLen * i) / (pts - 1);
        }

        var (yMin, yMax) = SimdWaveformOps.MinMax(rawY.AsSpan(0, total));
        double threshold = 0.5 * (yMin + yMax);

        double tStart = rawX[0] + triggerOffsetS;
        double tEnd = rawX[total - 1];
        var traces = new List<double[]>();

        int cursor = 0;
        for (double segStart = tStart; segStart + windowLen <= tEnd + 1e-18 && traces.Count < traceCap; segStart += unitIntervalS)
        {
            while (cursor > 0 && rawX[cursor] > segStart) cursor--;
            var seg = new double[pts];
            int c = cursor;
            for (int i = 0; i < pts; ++i)
            {
                double t = segStart + phaseAxis[i];
                while (c + 1 < total - 1 && rawX[c + 1] < t) c++;
                seg[i] = InterpolateAtCursor(rawX, rawY, total, c, t);
            }
            traces.Add(seg);
            cursor = c;
        }

        // If the dataset is shorter than one full uiSpan, still fold what exists across single UI segments.
        if (traces.Count == 0)
        {
            var seg = new double[pts];
            int c = 0;
            double effSpan = Math.Max(1e-18, tEnd - rawX[0]);
            for (int i = 0; i < pts; ++i)
            {
                double t = rawX[0] + (effSpan * i) / (pts - 1);
                while (c + 1 < total - 1 && rawX[c + 1] < t) c++;
                seg[i] = InterpolateAtCursor(rawX, rawY, total, c, t);
            }
            traces.Add(seg);
        }

        // Measure eye height in the center 20% window of the first UI ([0.4*UI, 0.6*UI]).
        double minUpper = double.PositiveInfinity;
        double maxLower = double.NegativeInfinity;
        double loWin = 0.4 * unitIntervalS;
        double hiWin = 0.6 * unitIntervalS;
        foreach (var tr in traces)
        {
            for (int i = 0; i < pts; ++i)
            {
                if (phaseAxis[i] < loWin || phaseAxis[i] > hiWin) continue;
                double v = tr[i];
                if (v >= threshold)
                {
                    if (v < minUpper) minUpper = v;
                }
                else
                {
                    if (v > maxLower) maxLower = v;
                }
            }
        }
        double eyeHeight = (double.IsFinite(minUpper) && double.IsFinite(maxLower))
            ? Math.Max(0.0, minUpper - maxLower)
            : 0.0;

        // Measure zero-crossing jitter around 0.5..1.5 UI boundary (or 0..1 UI crossings mapped modulo UI).
        double minCrossPhase = double.PositiveInfinity;
        double maxCrossPhase = double.NegativeInfinity;
        int crossCount = 0;
        foreach (var tr in traces)
        {
            for (int i = 1; i < pts; ++i)
            {
                double v0 = tr[i - 1] - threshold;
                double v1 = tr[i] - threshold;
                if ((v0 <= 0.0 && v1 > 0.0) || (v0 >= 0.0 && v1 < 0.0))
                {
                    double frac = Math.Abs(v1 - v0) > 1e-18 ? (-v0 / (v1 - v0)) : 0.5;
                    double tc = phaseAxis[i - 1] + frac * (phaseAxis[i] - phaseAxis[i - 1]);
                    // Fold crossing time onto [-0.5*UI, +0.5*UI) around the bit boundary.
                    double mod = tc % unitIntervalS;
                    if (mod > 0.5 * unitIntervalS) mod -= unitIntervalS;
                    if (mod < minCrossPhase) minCrossPhase = mod;
                    if (mod > maxCrossPhase) maxCrossPhase = mod;
                    crossCount++;
                }
            }
        }
        double jitter = crossCount >= 2 ? Math.Max(0.0, maxCrossPhase - minCrossPhase) : 0.0;
        double eyeWidth = Math.Max(0.0, unitIntervalS - jitter);

        return new EyeDiagramResult(
            dataset.DatasetId,
            expr,
            unitIntervalS,
            spanUis,
            phaseAxis,
            traces.ToArray(),
            threshold,
            eyeHeight,
            eyeWidth,
            jitter);
    }

    /// <summary>
    /// Computes per-point Min / Max / Mean / StdDev / ±3σ envelope bands across a family of
    /// simulation datasets (e.g., corners, .STEP sweeps, Monte Carlo runs, or parallel campaigns).
    /// </summary>
    public static WaveformFamilyEnvelope ComputeFamilyEnvelope(
        IReadOnlyList<WaveformDataset> datasets,
        string expression,
        int gridPoints = 512)
    {
        ArgumentNullException.ThrowIfNull(datasets);
        if (datasets.Count == 0)
            throw new ArgumentException("At least one dataset is required.", nameof(datasets));
        if (string.IsNullOrWhiteSpace(expression))
            throw new ArgumentException("Expression must not be empty.", nameof(expression));

        string expr = expression.Trim();
        var refDs = datasets[0];

        // Determine overlapping X domain across all datasets.
        double xMin = double.NegativeInfinity;
        double xMax = double.PositiveInfinity;
        var rawTraces = new List<(double[] X, double[] Y)>(datasets.Count);
        foreach (var ds in datasets)
        {
            if (ds.Axis.Length < 2) continue;
            double[] y = EvaluateExpression(ds, expr);
            int n = Math.Min(ds.Axis.Length, y.Length);
            if (n < 2) continue;
            xMin = Math.Max(xMin, ds.Axis[0]);
            xMax = Math.Min(xMax, ds.Axis[n - 1]);
            rawTraces.Add((ds.Axis, y));
        }
        if (rawTraces.Count == 0)
            throw new InvalidOperationException("No valid datasets with >= 2 samples were available for envelope computation.");
        if (!(xMax > xMin))
        {
            xMin = rawTraces[0].X[0];
            xMax = rawTraces[0].X[rawTraces[0].X.Length - 1];
        }

        int m = Math.Clamp(gridPoints, 16, 4096);
        var commonAxis = new double[m];
        for (int i = 0; i < m; ++i)
        {
            commonAxis[i] = xMin + (xMax - xMin) * i / (m - 1);
        }

        var resampled = new double[rawTraces.Count][];
        for (int r = 0; r < rawTraces.Count; ++r)
        {
            var (rx, ry) = rawTraces[r];
            int total = Math.Min(rx.Length, ry.Length);
            var interp = new double[m];
            int c = 0;
            for (int i = 0; i < m; ++i)
            {
                double x = commonAxis[i];
                while (c + 1 < total - 1 && rx[c + 1] < x) c++;
                interp[i] = InterpolateAtCursor(rx, ry, total, c, x);
            }
            resampled[r] = interp;
        }

        return ComputeFamilyEnvelopeFromAligned(expr, refDs.AxisName, refDs.AxisUnit, commonAxis, resampled);
    }

    /// <summary>
    /// Computes per-point Min / Max / Mean / StdDev / ±3σ envelope bands from traces already aligned
    /// on <paramref name="commonAxis"/> using SIMD-friendly vector accumulation.
    /// </summary>
    public static WaveformFamilyEnvelope ComputeFamilyEnvelopeFromAligned(
        string expression,
        string axisName,
        string axisUnit,
        double[] commonAxis,
        IReadOnlyList<double[]> alignedTraces)
    {
        ArgumentNullException.ThrowIfNull(commonAxis);
        ArgumentNullException.ThrowIfNull(alignedTraces);
        if (alignedTraces.Count == 0)
            throw new ArgumentException("At least one trace is required.", nameof(alignedTraces));

        int m = commonAxis.Length;
        int runs = alignedTraces.Count;
        var minArr = new double[m];
        var maxArr = new double[m];
        var meanArr = new double[m];
        var stdArr = new double[m];
        var p3Arr = new double[m];
        var m3Arr = new double[m];

        Array.Copy(alignedTraces[0], minArr, m);
        Array.Copy(alignedTraces[0], maxArr, m);
        var sumArr = new double[m];
        var sumSqArr = new double[m];

        int vWidth = Vector<double>.Count;
        for (int r = 0; r < runs; ++r)
        {
            double[] tr = alignedTraces[r];
            int i = 0;
            if (Vector.IsHardwareAccelerated && m >= vWidth)
            {
                for (; i <= m - vWidth; i += vWidth)
                {
                    var v = new Vector<double>(tr, i);
                    Vector.Min(new Vector<double>(minArr, i), v).CopyTo(minArr, i);
                    Vector.Max(new Vector<double>(maxArr, i), v).CopyTo(maxArr, i);
                    (new Vector<double>(sumArr, i) + v).CopyTo(sumArr, i);
                    (new Vector<double>(sumSqArr, i) + (v * v)).CopyTo(sumSqArr, i);
                }
            }
            for (; i < m; ++i)
            {
                double v = tr[i];
                if (v < minArr[i]) minArr[i] = v;
                if (v > maxArr[i]) maxArr[i] = v;
                sumArr[i] += v;
                sumSqArr[i] += v * v;
            }
        }

        double invN = 1.0 / runs;
        for (int i = 0; i < m; ++i)
        {
            double mean = sumArr[i] * invN;
            double varPop = Math.Max(0.0, (sumSqArr[i] * invN) - (mean * mean));
            double sd = Math.Sqrt(varPop);
            meanArr[i] = mean;
            stdArr[i] = sd;
            p3Arr[i] = mean + 3.0 * sd;
            m3Arr[i] = mean - 3.0 * sd;
        }

        return new WaveformFamilyEnvelope(
            expression,
            axisName,
            axisUnit,
            runs,
            commonAxis,
            minArr,
            maxArr,
            meanArr,
            stdArr,
            p3Arr,
            m3Arr);
    }

    /// <summary>
    /// Thresholds analog or mixed-signal waveform series into synchronized digital logic lanes
    /// (<c>'0'</c>, <c>'1'</c>, or <c>'X'</c>) with Schmitt hysteresis and duty-cycle metrics.
    /// </summary>
    public static DigitalLogicLane[] ExtractDigitalLanes(
        WaveformDataset dataset,
        IReadOnlyList<string>? signals = null,
        double? thresholdV = null,
        double? hysteresisV = null)
    {
        ArgumentNullException.ThrowIfNull(dataset);
        if (dataset.Axis.Length == 0) return [];

        IEnumerable<string> targetSignals = (signals is { Count: > 0 })
            ? signals.Where(s => dataset.Series.ContainsKey(s))
            : dataset.Series.Keys;

        var lanes = new List<DigitalLogicLane>();
        double[] axis = dataset.Axis;

        foreach (string sig in targetSignals)
        {
            if (!dataset.TryGetSeries(sig, out var vals) || vals.Length == 0) continue;
            int n = Math.Min(axis.Length, vals.Length);
            var (minV, maxV) = SimdWaveformOps.MinMax(vals.AsSpan(0, n));
            double span = maxV - minV;
            double thresh = thresholdV ?? (0.5 * (minV + maxV));
            double hyst = hysteresisV ?? (span > 1e-12 ? 0.05 * span : 0.0);
            double hiThresh = thresh + 0.5 * hyst;
            double loThresh = thresh - 0.5 * hyst;

            var transitions = new List<DigitalTransition>();
            char state = vals[0] >= hiThresh ? '1' : (vals[0] <= loThresh ? '0' : 'X');
            transitions.Add(new DigitalTransition(axis[0], state));

            int edges = 0;
            double highTime = 0.0;
            double totalTime = Math.Max(0.0, axis[n - 1] - axis[0]);

            for (int i = 1; i < n; ++i)
            {
                double dt = axis[i] - axis[i - 1];
                if (state == '1' && dt > 0.0) highTime += dt;

                char next = state;
                if (vals[i] >= hiThresh) next = '1';
                else if (vals[i] <= loThresh) next = '0';

                if (next != state)
                {
                    if ((state == '0' && next == '1') || (state == '1' && next == '0'))
                    {
                        edges++;
                    }
                    state = next;
                    transitions.Add(new DigitalTransition(axis[i], state));
                }
            }

            double duty = totalTime > 1e-30 ? Math.Clamp(highTime / totalTime, 0.0, 1.0) : (state == '1' ? 1.0 : 0.0);
            lanes.Add(new DigitalLogicLane(sig, thresh, hyst, edges, duty, transitions.ToArray()));
        }

        return lanes.ToArray();
    }

    /// <summary>
    /// Exports a <see cref="WaveformDataset"/> to standard IEEE 1364 Value Change Dump (VCD) text
    /// containing 64-bit <c>real</c> analog variables and optional 1-bit thresholded digital lanes.
    /// Compatible with Surfer, GTKWave, and WaveTrace.
    /// </summary>
    public static string ExportVcd(
        WaveformDataset dataset,
        bool includeDigitalLanes = true,
        double? thresholdV = null)
    {
        ArgumentNullException.ThrowIfNull(dataset);
        var sb = new StringBuilder(4096);
        sb.AppendLine("$date");
        sb.Append("  ").AppendLine(DateTimeOffset.UtcNow.ToString("yyyy-MM-dd HH:mm:ss 'UTC'", CultureInfo.InvariantCulture));
        sb.AppendLine("$end");
        sb.AppendLine("$version");
        sb.AppendLine("  Spice V2 Waveform Exporter");
        sb.AppendLine("$end");

        double timeScaleS = ChooseTimescaleSeconds(dataset.Axis, out string tsLabel);
        sb.AppendLine("$timescale");
        sb.Append("  ").AppendLine(tsLabel);
        sb.AppendLine("$end");

        var signalNames = dataset.Series.Keys.OrderBy(k => k, StringComparer.Ordinal).ToArray();
        var analogIds = new Dictionary<string, string>(StringComparer.Ordinal);
        int codeIndex = 0;

        sb.AppendLine("$scope module analog $end");
        foreach (var sig in signalNames)
        {
            string code = EncodeVcdId(codeIndex++);
            analogIds[sig] = code;
            sb.Append("$var real 64 ").Append(code).Append(' ').Append(SanitizeVcdName(sig)).AppendLine(" $end");
        }
        sb.AppendLine("$upscope $end");

        DigitalLogicLane[] lanes = includeDigitalLanes
            ? ExtractDigitalLanes(dataset, signalNames, thresholdV)
            : [];
        var digitalIds = new Dictionary<string, string>(StringComparer.Ordinal);
        if (lanes.Length > 0)
        {
            sb.AppendLine("$scope module digital $end");
            foreach (var lane in lanes)
            {
                string code = EncodeVcdId(codeIndex++);
                digitalIds[lane.SignalId] = code;
                sb.Append("$var wire 1 ").Append(code).Append(' ').Append(SanitizeVcdName(lane.SignalId)).AppendLine("_dig $end");
            }
            sb.AppendLine("$upscope $end");
        }

        sb.AppendLine("$enddefinitions $end");
        if (dataset.Axis.Length == 0 || signalNames.Length == 0) return sb.ToString();

        // Precompute lane state per sample index for synchronized output.
        var laneStates = new Dictionary<string, char[]>(StringComparer.Ordinal);
        foreach (var lane in lanes)
        {
            var arr = new char[dataset.Axis.Length];
            int tIdx = 0;
            char cur = lane.Transitions.Length > 0 ? lane.Transitions[0].State : 'X';
            for (int i = 0; i < dataset.Axis.Length; ++i)
            {
                while (tIdx + 1 < lane.Transitions.Length && lane.Transitions[tIdx + 1].Time <= dataset.Axis[i])
                {
                    tIdx++;
                    cur = lane.Transitions[tIdx].State;
                }
                arr[i] = cur;
            }
            laneStates[lane.SignalId] = arr;
        }

        double xOrigin = dataset.Axis[0];
        ulong prevTick = 0;
        var prevDigital = new Dictionary<string, char>(StringComparer.Ordinal);

        for (int i = 0; i < dataset.Axis.Length; ++i)
        {
            double delta = Math.Max(0.0, dataset.Axis[i] - xOrigin);
            ulong tick = (ulong)Math.Round(delta / timeScaleS);
            if (i > 0 && tick <= prevTick) tick = prevTick + 1;
            prevTick = tick;

            sb.Append('#').Append(tick.ToString(CultureInfo.InvariantCulture)).AppendLine();
            foreach (var sig in signalNames)
            {
                var vals = dataset.Series[sig];
                if (i >= vals.Length) continue;
                double v = double.IsFinite(vals[i]) ? vals[i] : 0.0;
                sb.Append('r').Append(v.ToString("G17", CultureInfo.InvariantCulture)).Append(' ').AppendLine(analogIds[sig]);
            }
            foreach (var lane in lanes)
            {
                char st = laneStates[lane.SignalId][i];
                if (i == 0 || !prevDigital.TryGetValue(lane.SignalId, out char prev) || prev != st)
                {
                    prevDigital[lane.SignalId] = st;
                    char vcdBit = st is '0' or '1' ? st : 'x';
                    sb.Append(vcdBit).AppendLine(digitalIds[lane.SignalId]);
                }
            }
        }

        return sb.ToString();
    }

    /// <summary>
    /// Exports a <see cref="WaveformDataset"/> to full-precision RFC 4180 CSV.
    /// </summary>
    public static string ExportCsv(WaveformDataset dataset)
    {
        ArgumentNullException.ThrowIfNull(dataset);
        var sb = new StringBuilder(2048);
        var names = dataset.Series.Keys.OrderBy(k => k, StringComparer.Ordinal).ToArray();
        sb.Append(string.IsNullOrWhiteSpace(dataset.AxisName) ? "x" : dataset.AxisName);
        foreach (var n in names) sb.Append(',').Append(n);
        sb.AppendLine();

        for (int i = 0; i < dataset.Axis.Length; ++i)
        {
            sb.Append(dataset.Axis[i].ToString("G17", CultureInfo.InvariantCulture));
            foreach (var n in names)
            {
                var arr = dataset.Series[n];
                double v = i < arr.Length ? arr[i] : double.NaN;
                sb.Append(',').Append(v.ToString("G17", CultureInfo.InvariantCulture));
            }
            sb.AppendLine();
        }
        return sb.ToString();
    }

    /// <summary>
    /// Selects a clean integer timescale exponent (e.g. -12 for 1ps, -9 for 1ns) so monotonic
    /// axis timestamps map cleanly onto 64-bit integer ticks for VCD and FST export.
    /// </summary>
    public static int ChooseTimescaleExponent(ReadOnlySpan<double> axis)
    {
        if (axis.Length < 2) return -12;
        double minStep = double.PositiveInfinity;
        for (int i = 1; i < axis.Length; ++i)
        {
            double d = axis[i] - axis[i - 1];
            if (d > 0.0 && d < minStep) minStep = d;
        }
        if (!double.IsFinite(minStep)) return -12;
        // Aim for >= 100 ticks per minimum step, clamped to standard VCD/FST range [1fs..1s].
        int exp = (int)Math.Floor(Math.Log10(minStep)) - 2;
        // Snap to engineering multiples of 3 (-15, -12, -9, -6, -3, 0).
        int snapped = (int)Math.Floor(exp / 3.0) * 3;
        return Math.Clamp(snapped, -15, 0);
    }

    private static double ChooseTimescaleSeconds(ReadOnlySpan<double> axis, out string label)
    {
        int exp = ChooseTimescaleExponent(axis);
        label = exp switch
        {
            -15 => "1fs",
            -12 => "1ps",
            -9 => "1ns",
            -6 => "1us",
            -3 => "1ms",
            _ => "1s"
        };
        return Math.Pow(10.0, exp);
    }

    private static string EncodeVcdId(int index)
    {
        const int baseCount = 94; // ASCII '!' (33) .. '~' (126)
        var chars = new Stack<char>();
        int n = index;
        do
        {
            chars.Push((char)(33 + (n % baseCount)));
            n = (n / baseCount) - 1;
        } while (n >= 0);
        return new string(chars.ToArray());
    }

    private static string SanitizeVcdName(string name)
    {
        var sb = new StringBuilder(name.Length);
        foreach (char c in name)
        {
            if (char.IsLetterOrDigit(c) || c is '_' or '.') sb.Append(c);
            else if (c is '(' or ')') sb.Append('_');
            else sb.Append('_');
        }
        string cleaned = sb.ToString().Trim('_');
        return string.IsNullOrEmpty(cleaned) ? "sig" : cleaned;
    }

    private static double EvalWindow(string kind, int k, int n)
    {
        if (n <= 1) return 1.0;
        double phase = (2.0 * Math.PI * k) / n;
        return kind switch
        {
            "rect" or "rectangular" or "none" => 1.0,
            "hamming" => 0.54 - 0.46 * Math.Cos(phase),
            "blackman" => 0.42 - 0.5 * Math.Cos(phase) + 0.08 * Math.Cos(2.0 * phase),
            _ => 0.5 * (1.0 - Math.Cos(phase)) // Hann default
        };
    }

    private static double InterpolateAtCursor(double[] x, double[] y, int n, int cursor, double targetX)
    {
        if (targetX <= x[0]) return y[0];
        if (targetX >= x[n - 1]) return y[n - 1];
        int i0 = Math.Clamp(cursor, 0, n - 2);
        while (i0 + 1 < n - 1 && x[i0 + 1] < targetX) i0++;
        while (i0 > 0 && x[i0] > targetX) i0--;
        double dx = x[i0 + 1] - x[i0];
        if (Math.Abs(dx) <= 1e-30) return y[i0];
        double t = Math.Clamp((targetX - x[i0]) / dx, 0.0, 1.0);
        return y[i0] + t * (y[i0 + 1] - y[i0]);
    }

    /// <summary>
    /// Iterative in-place radix-2 Cooley-Tukey FFT on power-of-two buffer <paramref name="data"/>.
    /// </summary>
    private static void FftInPlace(Complex[] data)
    {
        int n = data.Length;
        // Bit-reversal permutation.
        for (int i = 1, j = 0; i < n; ++i)
        {
            int bit = n >> 1;
            for (; (j & bit) != 0; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) (data[i], data[j]) = (data[j], data[i]);
        }

        for (int len = 2; len <= n; len <<= 1)
        {
            double angle = -2.0 * Math.PI / len;
            var wLen = new Complex(Math.Cos(angle), Math.Sin(angle));
            int half = len >> 1;
            for (int i = 0; i < n; i += len)
            {
                Complex w = Complex.One;
                for (int j = 0; j < half; ++j)
                {
                    Complex u = data[i + j];
                    Complex v = data[i + j + half] * w;
                    data[i + j] = u + v;
                    data[i + j + half] = u - v;
                    w *= wLen;
                }
            }
        }
    }
}
