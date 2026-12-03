using Spice.Ir;

namespace Spice.Sdk;

/// <summary>
/// Monte Carlo / multi-corner scalar distribution statistics, histogram bins, and process capability
/// (Yield%, Cp, Cpk) relative to optional lower/upper specification limits.
/// </summary>
public sealed record MonteCarloDistributionResult(
    string MetricName,
    int SampleCount,
    double Min,
    double Max,
    double Mean,
    double StdDev,
    double Median,
    double P5,
    double P95,
    double? LowerSpecLimit,
    double? UpperSpecLimit,
    double? YieldPercent,
    double? Cp,
    double? Cpk,
    double[] BinEdges,
    int[] BinCounts);

/// <summary>
/// Incremental live-streaming snapshot of a running simulation or hardware-in-the-loop scope session.
/// </summary>
public sealed record StreamingWaveformSnapshot(
    string StreamId,
    string Name,
    string AxisName,
    string AxisUnit,
    long SequenceNumber,
    int TotalSamples,
    bool Completed,
    bool Decimated,
    double[] Axis,
    IReadOnlyDictionary<string, double[]> Series);

/// <summary>
/// Thread-safe bounded store of live streaming oscilloscope sessions supporting real-time chunked
/// append and rolling-window SIMD decimated snapshots (Phase 4).
/// </summary>
public sealed class WaveformStreamHub
{
    private sealed class StreamState
    {
        public string StreamId { get; }
        public string Name { get; }
        public string AxisName { get; }
        public string AxisUnit { get; }
        public object Gate { get; } = new();
        public List<double> Axis { get; } = [];
        public Dictionary<string, List<double>> Series { get; } = new(StringComparer.OrdinalIgnoreCase);
        public long Sequence { get; set; }
        public bool Completed { get; set; }

        public StreamState(string id, string name, string axisName, string axisUnit, IReadOnlyList<string> signals)
        {
            StreamId = id;
            Name = name;
            AxisName = axisName;
            AxisUnit = axisUnit;
            foreach (var s in signals)
            {
                Series[s] = [];
            }
        }
    }

    private readonly int _capacity;
    private readonly object _hubGate = new();
    private readonly Dictionary<string, StreamState> _streams = new(StringComparer.Ordinal);
    private readonly LinkedList<string> _lru = new();

    public WaveformStreamHub(int capacity = 16)
    {
        if (capacity < 1) throw new ArgumentOutOfRangeException(nameof(capacity));
        _capacity = capacity;
    }

    public string CreateStream(
        string name,
        IReadOnlyList<string> signals,
        string axisName = "time",
        string axisUnit = "s",
        string? streamId = null)
    {
        string id = string.IsNullOrWhiteSpace(streamId) ? $"str_{Guid.NewGuid():N}"[..16] : streamId;
        var st = new StreamState(id, name, axisName, axisUnit, signals);
        lock (_hubGate)
        {
            if (_streams.ContainsKey(id)) _lru.Remove(id);
            _streams[id] = st;
            _lru.AddFirst(id);
            while (_lru.Count > _capacity && _lru.Last is not null)
            {
                var evict = _lru.Last.Value;
                _lru.RemoveLast();
                _streams.Remove(evict);
            }
        }
        return id;
    }

    public long AppendChunk(
        string streamId,
        ReadOnlySpan<double> axisChunk,
        IReadOnlyDictionary<string, double[]> seriesChunk,
        bool markCompleted = false)
    {
        StreamState st;
        lock (_hubGate)
        {
            if (!_streams.TryGetValue(streamId, out st!))
                throw new KeyNotFoundException($"Stream '{streamId}' not found.");
        }

        lock (st.Gate)
        {
            int count = axisChunk.Length;
            for (int i = 0; i < count; ++i) st.Axis.Add(axisChunk[i]);

            foreach (var (sig, vals) in seriesChunk)
            {
                if (!st.Series.TryGetValue(sig, out var list))
                {
                    list = new List<double>(st.Axis.Count);
                    int pad = Math.Max(0, st.Axis.Count - count);
                    for (int p = 0; p < pad; ++p) list.Add(double.NaN);
                    st.Series[sig] = list;
                }
                int take = Math.Min(count, vals.Length);
                for (int i = 0; i < take; ++i) list.Add(vals[i]);
                for (int i = take; i < count; ++i) list.Add(double.NaN);
            }

            // Keep any previously registered signal aligned if omitted from this chunk.
            foreach (var (sig, list) in st.Series)
            {
                while (list.Count < st.Axis.Count) list.Add(list.Count > 0 ? list[^1] : double.NaN);
            }

            st.Sequence++;
            if (markCompleted) st.Completed = true;
            return st.Sequence;
        }
    }

    public void CompleteStream(string streamId)
    {
        lock (_hubGate)
        {
            if (!_streams.TryGetValue(streamId, out var st)) return;
            lock (st.Gate) { st.Completed = true; st.Sequence++; }
        }
    }

    public bool TryGetSnapshot(
        string streamId,
        out StreamingWaveformSnapshot snapshot,
        double? rollingWindowSpan = null,
        int maxBuckets = 1024)
    {
        StreamState? st;
        lock (_hubGate)
        {
            if (!_streams.TryGetValue(streamId, out st))
            {
                snapshot = null!;
                return false;
            }
        }

        lock (st.Gate)
        {
            int total = st.Axis.Count;
            if (total == 0)
            {
                snapshot = new StreamingWaveformSnapshot(
                    st.StreamId, st.Name, st.AxisName, st.AxisUnit, st.Sequence, 0, st.Completed,
                    false, [], new Dictionary<string, double[]>());
                return true;
            }

            int start = 0;
            if (rollingWindowSpan.HasValue && rollingWindowSpan.Value > 0.0)
            {
                double xEnd = st.Axis[^1];
                double xCut = xEnd - rollingWindowSpan.Value;
                while (start < total - 1 && st.Axis[start] < xCut) start++;
            }

            int sliceLen = total - start;
            var axisSlice = new double[sliceLen];
            st.Axis.CopyTo(start, axisSlice, 0, sliceLen);

            int buckets = Math.Clamp(maxBuckets, 32, 4096);
            bool decimate = sliceLen > buckets * 2;
            var outSeries = new Dictionary<string, double[]>(StringComparer.OrdinalIgnoreCase);
            double[] outAxis = axisSlice;

            if (!decimate)
            {
                foreach (var (sig, list) in st.Series)
                {
                    var arr = new double[sliceLen];
                    list.CopyTo(start, arr, 0, sliceLen);
                    outSeries[sig] = arr;
                }
            }
            else
            {
                bool axisCaptured = false;
                foreach (var (sig, list) in st.Series)
                {
                    var raw = new double[sliceLen];
                    list.CopyTo(start, raw, 0, sliceLen);
                    var (decX, decY) = SimdWaveformOps.MinMaxDecimate(axisSlice, raw, buckets);
                    if (!axisCaptured)
                    {
                        outAxis = decX;
                        axisCaptured = true;
                    }
                    outSeries[sig] = decY;
                }
            }

            snapshot = new StreamingWaveformSnapshot(
                st.StreamId,
                st.Name,
                st.AxisName,
                st.AxisUnit,
                st.Sequence,
                total,
                st.Completed,
                decimate,
                outAxis,
                outSeries);
            return true;
        }
    }

    public WaveformDataset? MaterializeDataset(string streamId)
    {
        StreamState? st;
        lock (_hubGate)
        {
            if (!_streams.TryGetValue(streamId, out st)) return null;
        }
        lock (st.Gate)
        {
            var series = new Dictionary<string, IReadOnlyList<double>>(StringComparer.OrdinalIgnoreCase);
            var descriptors = new List<SignalDescriptor>();
            foreach (var (sig, list) in st.Series)
            {
                series[sig] = list.ToArray();
                descriptors.Add(new SignalDescriptor(sig, "voltage", "V", false));
            }
            var manifest = new ResultManifestIr(
                st.Name, "stream", RunTerminalStatus.Succeeded, true, descriptors,
                RealData: new RealSeriesIr(st.AxisName, st.AxisUnit, st.Axis.ToArray(), series));
            return WaveformDataset.FromManifest(manifest, st.StreamId);
        }
    }
}

public static partial class WaveformSessionEngine
{
    /// <summary>
    /// Computes SIMD-accelerated Monte Carlo / corner distribution statistics, histogram bins,
    /// and process capability (<c>Yield%</c>, <c>Cp</c>, <c>Cpk</c>) for a scalar measurement vector.
    /// </summary>
    public static MonteCarloDistributionResult ComputeDistributionHistogram(
        ReadOnlySpan<double> samples,
        string metricName = "v(out)",
        int binCount = 16,
        double? lowerSpecLimit = null,
        double? upperSpecLimit = null)
    {
        if (samples.Length == 0)
            throw new ArgumentException("At least one sample is required.", nameof(samples));

        int n = samples.Length;
        var (minV, maxV) = SimdWaveformOps.MinMax(samples);
        var (mean, stdDev) = SimdWaveformOps.MeanAndStdDev(samples);

        var sorted = samples.ToArray();
        Array.Sort(sorted);
        double median = (n % 2 == 1)
            ? sorted[n / 2]
            : 0.5 * (sorted[(n / 2) - 1] + sorted[n / 2]);
        double p5 = sorted[(int)Math.Clamp(Math.Floor(0.05 * (n - 1)), 0, n - 1)];
        double p95 = sorted[(int)Math.Clamp(Math.Ceiling(0.95 * (n - 1)), 0, n - 1)];

        int bins = Math.Clamp(binCount, 2, 128);
        double lo = minV;
        double hi = maxV;
        if (Math.Abs(hi - lo) < 1e-18)
        {
            lo -= 0.5;
            hi += 0.5;
        }
        double width = (hi - lo) / bins;
        var edges = new double[bins + 1];
        for (int b = 0; b <= bins; ++b) edges[b] = lo + b * width;

        var counts = new int[bins];
        for (int i = 0; i < n; ++i)
        {
            int idx = (int)Math.Floor((samples[i] - lo) / width);
            idx = Math.Clamp(idx, 0, bins - 1);
            counts[idx]++;
        }

        double? yieldPct = null;
        double? cp = null;
        double? cpk = null;
        if (lowerSpecLimit.HasValue || upperSpecLimit.HasValue)
        {
            int pass = 0;
            for (int i = 0; i < n; ++i)
            {
                bool okLo = !lowerSpecLimit.HasValue || samples[i] >= lowerSpecLimit.Value;
                bool okHi = !upperSpecLimit.HasValue || samples[i] <= upperSpecLimit.Value;
                if (okLo && okHi) pass++;
            }
            yieldPct = (100.0 * pass) / n;

            if (stdDev > 1e-18)
            {
                if (lowerSpecLimit.HasValue && upperSpecLimit.HasValue)
                {
                    cp = (upperSpecLimit.Value - lowerSpecLimit.Value) / (6.0 * stdDev);
                    double cpl = (mean - lowerSpecLimit.Value) / (3.0 * stdDev);
                    double cpu = (upperSpecLimit.Value - mean) / (3.0 * stdDev);
                    cpk = Math.Min(cpl, cpu);
                }
                else if (lowerSpecLimit.HasValue)
                {
                    cpk = (mean - lowerSpecLimit.Value) / (3.0 * stdDev);
                }
                else if (upperSpecLimit.HasValue)
                {
                    cpk = (upperSpecLimit.Value - mean) / (3.0 * stdDev);
                }
            }
        }

        return new MonteCarloDistributionResult(
            metricName,
            n,
            minV,
            maxV,
            mean,
            stdDev,
            median,
            p5,
            p95,
            lowerSpecLimit,
            upperSpecLimit,
            yieldPct,
            cp,
            cpk,
            edges,
            counts);
    }
}
