using System.Globalization;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using Cameo.Fst;
using Spice.Ir;
using Spice.Sdk;

namespace Spice.App;

/// <summary>
/// First-class binary FST waveform exporter backed by <see cref="FstWriter"/> (Cameo.Fst) and
/// clean external Surfer Waveform Control Protocol (WCP) JSON-over-TCP client.
/// Keeps Surfer strictly out-of-process over standard file/socket boundaries (zero EUPL-1.2 linking).
/// </summary>
public static class WaveformExportAndWcp
{
    /// <summary>
    /// Exports a <see cref="WaveformDataset"/> to a compressed IEEE-compatible binary FST file
    /// containing 64-bit real analog traces and optional 1-bit thresholded digital logic lanes.
    /// </summary>
    public static byte[] ExportFstBytes(
        WaveformDataset dataset,
        bool includeDigitalLanes = true,
        double? thresholdV = null)
    {
        ArgumentNullException.ThrowIfNull(dataset);
        string tmpPath = Path.Combine(
            Path.GetTempPath(),
            $"spice_v2_export_{Guid.NewGuid():N}.fst");
        try
        {
            WriteFstFile(dataset, tmpPath, includeDigitalLanes, thresholdV);
            return File.ReadAllBytes(tmpPath);
        }
        finally
        {
            try
            {
                if (File.Exists(tmpPath)) File.Delete(tmpPath);
            }
            catch (IOException) { }
        }
    }

    /// <summary>
    /// Writes a <see cref="WaveformDataset"/> directly to an FST file at <paramref name="outputPath"/>.
    /// </summary>
    public static void WriteFstFile(
        WaveformDataset dataset,
        string outputPath,
        bool includeDigitalLanes = true,
        double? thresholdV = null)
    {
        ArgumentNullException.ThrowIfNull(dataset);
        if (string.IsNullOrWhiteSpace(outputPath))
            throw new ArgumentException("Output path must not be empty.", nameof(outputPath));

        int tsExp = WaveformSessionEngine.ChooseTimescaleExponent(dataset.Axis);
        double tsSec = Math.Pow(10.0, tsExp);
        string dateStr = DateTimeOffset.UtcNow.ToString("yyyy-MM-dd HH:mm:ss 'UTC'", CultureInfo.InvariantCulture);

        using var writer = new FstWriter(outputPath, timescaleExponent: tsExp, version: "Spice V2", date: dateStr);
        var signalNames = dataset.Series.Keys.OrderBy(k => k, StringComparer.Ordinal).ToArray();
        var analogHandles = new Dictionary<string, int>(StringComparer.Ordinal);

        writer.PushScope("analog", FstScopeType.Module);
        foreach (var sig in signalNames)
        {
            analogHandles[sig] = writer.AddReal(SanitizeFstName(sig));
        }
        writer.PopScope();

        DigitalLogicLane[] lanes = includeDigitalLanes
            ? WaveformSessionEngine.ExtractDigitalLanes(dataset, signalNames, thresholdV)
            : [];
        var digitalHandles = new Dictionary<string, int>(StringComparer.Ordinal);
        if (lanes.Length > 0)
        {
            writer.PushScope("digital", FstScopeType.Module);
            foreach (var lane in lanes)
            {
                digitalHandles[lane.SignalId] = writer.AddVariable(
                    $"{SanitizeFstName(lane.SignalId)}_dig",
                    width: 1,
                    type: FstVarType.Wire);
            }
            writer.PopScope();
        }

        if (dataset.Axis.Length > 0 && signalNames.Length > 0)
        {
            // Pre-expand digital transitions per axis sample index.
            var laneStates = new Dictionary<string, byte[]>(StringComparer.Ordinal);
            foreach (var lane in lanes)
            {
                var arr = new byte[dataset.Axis.Length];
                int tIdx = 0;
                char cur = lane.Transitions.Length > 0 ? lane.Transitions[0].State : 'X';
                for (int i = 0; i < dataset.Axis.Length; ++i)
                {
                    while (tIdx + 1 < lane.Transitions.Length && lane.Transitions[tIdx + 1].Time <= dataset.Axis[i])
                    {
                        tIdx++;
                        cur = lane.Transitions[tIdx].State;
                    }
                    arr[i] = cur switch
                    {
                        '0' => (byte)'0',
                        '1' => (byte)'1',
                        _ => (byte)'x'
                    };
                }
                laneStates[lane.SignalId] = arr;
            }

            double xOrigin = dataset.Axis[0];
            ulong prevTick = 0;
            Span<byte> bitBuf = stackalloc byte[1];

            for (int i = 0; i < dataset.Axis.Length; ++i)
            {
                double delta = Math.Max(0.0, dataset.Axis[i] - xOrigin);
                ulong tick = (ulong)Math.Round(delta / tsSec);
                if (i > 0 && tick <= prevTick) tick = prevTick + 1;
                prevTick = tick;

                writer.SetTime(tick);
                foreach (var sig in signalNames)
                {
                    var vals = dataset.Series[sig];
                    if (i >= vals.Length) continue;
                    double v = double.IsFinite(vals[i]) ? vals[i] : 0.0;
                    writer.EmitReal(analogHandles[sig], v);
                }
                foreach (var lane in lanes)
                {
                    bitBuf[0] = laneStates[lane.SignalId][i];
                    writer.Emit(digitalHandles[lane.SignalId], bitBuf);
                }
            }
        }

        writer.Close();
    }

    /// <summary>
    /// Imports a binary FST waveform file (written by Spice V2, Verilator, GTKWave, Icarus, or Cameo)
    /// into a <see cref="WaveformDataset"/> using <see cref="FstReader"/>, converting both 64-bit
    /// real channels and 1-bit/multi-bit digital channels onto a unified sorted time axis.
    /// </summary>
    public static WaveformDataset ImportFstBytes(byte[] fstBytes, string caseId = "imported_fst")
    {
        ArgumentNullException.ThrowIfNull(fstBytes);
        if (fstBytes.Length < 9)
            throw new FormatException("FST payload is too short.");

        using var ms = new MemoryStream(fstBytes, writable: false);
        using var reader = new FstReader(ms);
        double tsSec = Math.Pow(10.0, reader.TimescaleExponent);

        var selectedSignals = reader.Signals.Where(s => !s.IsString).ToArray();
        if (selectedSignals.Length == 0)
            throw new FormatException("FST file contains no numeric or bit-vector signals.");

        var handles = selectedSignals.Select(s => s.Handle).Distinct().ToArray();
        var traces = reader.Read(handles);

        // Build unified sorted timestamp grid across all signals.
        var timeSet = new SortedSet<ulong>();
        foreach (var tr in traces.Values)
        {
            foreach (ulong t in tr.Times) timeSet.Add(t);
        }
        if (timeSet.Count == 0)
            throw new FormatException("FST file contains no timestamped value changes.");

        var ticks = timeSet.ToArray();
        var axis = new double[ticks.Length];
        for (int i = 0; i < ticks.Length; ++i) axis[i] = ticks[i] * tsSec;

        // HDL paths are case-sensitive even when two names share an FST handle.
        var series = new Dictionary<string, IReadOnlyList<double>>(StringComparer.Ordinal);
        var descriptors = new List<SignalDescriptor>(selectedSignals.Length);

        foreach (var sig in selectedSignals)
        {
            var tr = traces[sig.Handle];
            var vals = new double[ticks.Length];
            int idx = 0;
            double cur = 0.0;
            for (int i = 0; i < ticks.Length; ++i)
            {
                ulong tk = ticks[i];
                while (idx < tr.Times.Count && tr.Times[idx] <= tk)
                {
                    if (sig.IsReal)
                    {
                        cur = idx < tr.Reals.Count ? tr.Reals[idx] : cur;
                    }
                    else if (idx < tr.Values.Count)
                    {
                        cur = DecodeFstBits(tr.Values[idx]);
                    }
                    idx++;
                }
                vals[i] = cur;
            }
            if (!series.TryAdd(sig.Name, vals))
                throw new FormatException($"Duplicate FST signal path '{sig.Name}'.");
            descriptors.Add(new SignalDescriptor(sig.Name, sig.IsReal ? "real" : "digital", "", false));
        }

        var manifest = new ResultManifestIr(
            caseId, "import_fst", RunTerminalStatus.Succeeded, true, descriptors,
            RealData: new RealSeriesIr("time", "s", axis, series));
        return WaveformDataset.FromManifest(manifest);
    }

    private static double DecodeFstBits(byte[] bits)
    {
        if (bits.Length == 0) return 0.0;
        if (bits.Length == 1)
        {
            return bits[0] switch
            {
                (byte)'1' => 1.0,
                (byte)'0' => 0.0,
                _ => 0.5
            };
        }
        double acc = 0.0;
        foreach (byte b in bits)
        {
            acc *= 2.0;
            if (b == (byte)'1') acc += 1.0;
        }
        return acc;
    }

    private static string SanitizeFstName(string name)
    {
        var sb = new StringBuilder(name.Length);
        foreach (char c in name)
        {
            if (char.IsLetterOrDigit(c) || c is '_' or '.' or '[' or ']') sb.Append(c);
            else sb.Append('_');
        }
        string cleaned = sb.ToString().Trim('_');
        return string.IsNullOrEmpty(cleaned) ? "sig" : cleaned;
    }
}

/// <summary>
/// Result of dispatching a Waveform Control Protocol (WCP) command to an external Surfer instance.
/// </summary>
public sealed record SurferWcpResponse(bool Connected, string CommandJson, string? ResponseJson, string? ErrorMessage);

/// <summary>
/// Minimal, dependency-free JSON-over-TCP client for Surfer's Waveform Control Protocol (WCP).
/// Speaks null-terminated JSON messages (WCP v0) to an externally running Surfer viewer without
/// linking any Surfer code into Spice.
/// </summary>
public static class SurferWcpClient
{
    public static string BuildLoadWaveformCommand(string sourcePath) =>
        JsonSerializer.Serialize(new { type = "command", command = "load", source = sourcePath });

    public static string BuildAddVariablesCommand(IReadOnlyList<string> variables) =>
        JsonSerializer.Serialize(new { type = "command", command = "add_variables", variables });

    public static string BuildSetCursorCommand(ulong timestamp) =>
        JsonSerializer.Serialize(new { type = "command", command = "set_cursor", timestamp });

    /// <summary>
    /// Sends a WCP JSON command framed with a trailing NUL byte to <paramref name="host"/>:<paramref name="port"/>
    /// and reads the optional NUL-terminated response frame.
    /// </summary>
    public static async Task<SurferWcpResponse> SendCommandAsync(
        string host,
        int port,
        string commandJson,
        TimeSpan? timeout = null,
        CancellationToken ct = default)
    {
        var effectiveTimeout = timeout ?? TimeSpan.FromSeconds(2);
        using var cts = CancellationTokenSource.CreateLinkedTokenSource(ct);
        cts.CancelAfter(effectiveTimeout);

        try
        {
            using var client = new TcpClient();
            await client.ConnectAsync(host, port, cts.Token);
            using var stream = client.GetStream();

            byte[] payload = Encoding.UTF8.GetBytes(commandJson + "\0");
            await stream.WriteAsync(payload, cts.Token);
            await stream.FlushAsync(cts.Token);

            // Read until trailing NUL or short idle timeout.
            var respBuf = new MemoryStream();
            var chunk = new byte[1024];
            try
            {
                while (true)
                {
                    int read = await stream.ReadAsync(chunk, cts.Token);
                    if (read <= 0) break;
                    int nulIdx = Array.IndexOf(chunk, (byte)0, 0, read);
                    if (nulIdx >= 0)
                    {
                        respBuf.Write(chunk, 0, nulIdx);
                        break;
                    }
                    respBuf.Write(chunk, 0, read);
                }
            }
            catch (OperationCanceledException) when (!ct.IsCancellationRequested)
            {
                // Some WCP receivers do not reply to fire-and-forget commands; return what we have.
            }

            string? reply = respBuf.Length > 0 ? Encoding.UTF8.GetString(respBuf.ToArray()) : null;
            return new SurferWcpResponse(true, commandJson, reply, null);
        }
        catch (Exception ex) when (ex is SocketException or IOException or OperationCanceledException)
        {
            return new SurferWcpResponse(false, commandJson, null, ex.Message);
        }
    }
}
