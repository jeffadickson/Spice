using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using Spice.App;
using Spice.Ir;
using Spice.Sdk;
using Xunit;

namespace Spice.Tests;

public sealed class WaveformViewerPhase3And4Tests
{
    private static WaveformDataset MakeTransientDataset(
        string id,
        double[] time,
        Dictionary<string, double[]> series)
    {
        var signals = series.Keys.Select(k => new SignalDescriptor(k, "voltage", "V", false)).ToArray();
        var map = series.ToDictionary(kv => kv.Key, kv => (IReadOnlyList<double>)kv.Value);
        var manifest = new ResultManifestIr(
            id,
            "synthetic",
            RunTerminalStatus.Succeeded,
            true,
            signals,
            RealData: new RealSeriesIr("time", "s", time, map));
        return WaveformDataset.FromManifest(manifest, id);
    }

    [Fact]
    public void ComputeTimingMetrics_UnderdampedStepAndClock_ExtractsRiseOvershootSettlingPeriodDutyAndPropDelay()
    {
        // 1) Underdamped second-order step response (0 V -> 5 V with ~16.3% overshoot, zeta = 0.5, wn = 20000 rad/s).
        const int nStep = 1000;
        var tStep = new double[nStep];
        var vStep = new double[nStep];
        const double zeta = 0.5;
        const double wn = 20000.0;
        double wd = wn * Math.Sqrt(1.0 - zeta * zeta);
        double phi = Math.Atan2(Math.Sqrt(1.0 - zeta * zeta), zeta);
        for (int i = 0; i < nStep; ++i)
        {
            double ti = i * 1e-6; // 0 .. 1 ms
            tStep[i] = ti;
            vStep[i] = 5.0 * (1.0 - (Math.Exp(-zeta * wn * ti) / Math.Sqrt(1.0 - zeta * zeta)) * Math.Sin(wd * ti + phi));
        }

        var stepDs = MakeTransientDataset("step_rlc", tStep, new() { ["v(out)"] = vStep });
        var stepTm = WaveformSessionEngine.ComputeTimingMetrics(stepDs, "v(out)", settlingBandPercent: 2.0);

        Assert.InRange(stepTm.LowLevel, -0.05, 0.05);
        Assert.InRange(stepTm.HighLevel, 4.95, 5.05);
        Assert.InRange(stepTm.RiseTime10To90S!.Value, 5e-5, 1.2e-4);
        Assert.True(stepTm.SlewRateRiseVPerS!.Value > 3e4);
        // Exact analytical overshoot for zeta = 0.5 is exp(-pi * 0.5 / sqrt(0.75)) = 16.30%
        Assert.InRange(stepTm.OvershootPercent, 14.5, 18.0);
        Assert.InRange(stepTm.SettlingTimeS!.Value, 2.5e-4, 5.5e-4);

        // 2) 1 MHz clock (period = 1 us, 40% duty cycle) + delayed output (tpd = 120 ns).
        const int nClk = 1000;
        var tClk = new double[nClk];
        var vIn = new double[nClk];
        var vOut = new double[nClk];
        const double period = 1e-6;
        const double delay = 1.2e-7;
        for (int i = 0; i < nClk; ++i)
        {
            double ti = i * 5e-9; // 0 .. 5 us (5 full cycles)
            tClk[i] = ti;
            double phIn = (ti % period) / period;
            vIn[i] = phIn < 0.05 ? 3.3 * (phIn / 0.05)
                   : phIn < 0.40 ? 3.3
                   : phIn < 0.45 ? 3.3 * (1.0 - (phIn - 0.40) / 0.05)
                   : 0.0;

            double tShift = Math.Max(0.0, ti - delay);
            double phOut = (tShift % period) / period;
            vOut[i] = ti < delay ? 0.0
                    : phOut < 0.05 ? 3.3 * (phOut / 0.05)
                    : phOut < 0.40 ? 3.3
                    : phOut < 0.45 ? 3.3 * (1.0 - (phOut - 0.40) / 0.05)
                    : 0.0;
        }

        var clkDs = MakeTransientDataset("clk_delay", tClk, new() { ["v(in)"] = vIn, ["v(out)"] = vOut });
        var clkTm = WaveformSessionEngine.ComputeTimingMetrics(clkDs, "v(out)", referenceExpression: "v(in)");

        Assert.InRange(clkTm.PeriodS!.Value, 0.96e-6, 1.04e-6);
        Assert.InRange(clkTm.FrequencyHz!.Value, 0.96e6, 1.04e6);
        Assert.InRange(clkTm.DutyCyclePercent!.Value, 36.0, 44.0);
        Assert.InRange(clkTm.RiseTime10To90S!.Value, 3.0e-8, 5.5e-8);
        Assert.InRange(clkTm.FallTime90To10S!.Value, 3.0e-8, 5.5e-8);
        Assert.InRange(clkTm.PropagationDelayS!.Value, 1.05e-7, 1.35e-7);
    }

    [Fact]
    public void CompareDatasets_GoldenReference_PassesWithinMaskAndFlagsViolations()
    {
        var t = Enumerable.Range(0, 200).Select(i => i * 1e-5).ToArray();
        var vRef = t.Select(x => 5.0 * (1.0 - Math.Exp(-x / 3e-4))).ToArray();
        var vGood = vRef.Select(y => y + 2e-3).ToArray();
        var vBad = vRef.Select((y, i) => i >= 80 && i <= 100 ? y + 0.25 : y).ToArray();

        var dsRef = MakeTransientDataset("golden", t, new() { ["v(out)"] = vRef });
        var dsGood = MakeTransientDataset("good", t, new() { ["v(out)"] = vGood });
        var dsBad = MakeTransientDataset("bad", t, new() { ["v(out)"] = vBad });

        var passDiff = WaveformSessionEngine.CompareDatasets(dsRef, dsGood, "v(out)", absTolerance: 5e-3, relTolerance: 0.01);
        Assert.True(passDiff.Passed);
        Assert.Equal(0, passDiff.FailingPointCount);
        Assert.InRange(passDiff.MaxAbsError, 1.9e-3, 2.1e-3);
        Assert.InRange(passDiff.RmsError, 1.9e-3, 2.1e-3);
        Assert.Equal(passDiff.Axis.Length, passDiff.UpperMask.Length);
        Assert.Equal(passDiff.Axis.Length, passDiff.LowerMask.Length);

        var failDiff = WaveformSessionEngine.CompareDatasets(dsRef, dsBad, "v(out)", absTolerance: 5e-3, relTolerance: 0.01);
        Assert.False(failDiff.Passed);
        Assert.True(failDiff.FailingPointCount >= 20);
        Assert.InRange(failDiff.MaxAbsError, 0.24, 0.26);
    }

    [Fact]
    public void MultiFormatImport_CsvVcdSpiceRawAndBinaryFst_RoundTripsAccurately()
    {
        var t = Enumerable.Range(0, 64).Select(i => i * 1e-6).ToArray();
        var v1 = t.Select(x => 3.3 * Math.Sin(2.0 * Math.PI * 10e3 * x)).ToArray();
        var v2 = t.Select(x => x > 32e-6 ? 3.3 : 0.0).ToArray();
        var orig = MakeTransientDataset("orig_rt", t, new() { ["v(sig)"] = v1, ["v(clk)"] = v2 });

        // 1) CSV round-trip
        string csv = WaveformSessionEngine.ExportCsv(orig);
        var fromCsv = WaveformSessionEngine.ImportCsv(csv, "rt_csv");
        Assert.Equal(64, fromCsv.Axis.Length);
        Assert.True(fromCsv.TryGetSeries("v(sig)", out var csvSig));
        Assert.InRange(Math.Abs(csvSig[16] - v1[16]), 0.0, 1e-9);

        // 2) VCD round-trip
        string vcd = WaveformSessionEngine.ExportVcd(orig, includeDigitalLanes: true);
        var fromVcd = WaveformSessionEngine.ImportVcd(vcd, "rt_vcd");
        Assert.True(fromVcd.Axis.Length >= 2);
        Assert.True(fromVcd.Series.Count >= 2);

        // 3) Binary FST round-trip via Cameo.Fst
        byte[] fstBytes = WaveformExportAndWcp.ExportFstBytes(orig, includeDigitalLanes: true);
        var fromFst = WaveformExportAndWcp.ImportFstBytes(fstBytes, "rt_fst");
        Assert.True(fromFst.Axis.Length >= 60);
        Assert.Contains(fromFst.Series.Keys, s => s.Contains("v_sig", StringComparison.OrdinalIgnoreCase));

        // 4) SPICE3 ASCII .RAW (Real Transient)
        string rawReal = """
            Title: RC Step
            Date: Thu Dec 03 2026
            Plotname: Transient Analysis
            Flags: real
            No. Variables: 3
            No. Points: 3
            Variables:
            	0	time	time
            	1	v(in)	voltage
            	2	v(out)	voltage
            Values:
             0	0.000000e+00
            	5.000000e+00
            	0.000000e+00
             1	1.000000e-03
            	5.000000e+00
            	3.160603e+00
             2	2.000000e-03
            	5.000000e+00
            	4.323324e+00
            """;
        var fromRawReal = WaveformSessionEngine.ImportSpiceRawAscii(rawReal, "raw_tran");
        Assert.False(fromRawReal.IsComplex);
        Assert.Equal(3, fromRawReal.Axis.Length);
        Assert.True(fromRawReal.TryGetSeries("v(out)", out var rawOut));
        Assert.InRange(rawOut[1], 3.16, 3.161);

        // 5) SPICE3 ASCII .RAW (Complex AC)
        string rawComplex = """
            Title: RC AC
            Plotname: AC Analysis
            Flags: complex
            No. Variables: 2
            No. Points: 2
            Variables:
            	0	frequency	frequency
            	1	v(out)	voltage
            Values:
             0	1.000000e+02,0.000000e+00
            	0.990000e+00,-0.100000e+00
             1	1.000000e+03,0.000000e+00
            	0.500000e+00,-0.500000e+00
            """;
        var fromRawAc = WaveformSessionEngine.ImportSpiceRawAscii(rawComplex, "raw_ac");
        Assert.True(fromRawAc.IsComplex);
        Assert.Equal(2, fromRawAc.Axis.Length);
        Assert.Equal("Hz", fromRawAc.AxisUnit);
        Assert.InRange(fromRawAc.ComplexReal["v(out)"][1], 0.499, 0.501);
        Assert.InRange(fromRawAc.ComplexImag["v(out)"][1], -0.501, -0.499);
    }

    [Fact]
    public void WaveformStreamHub_And_MonteCarloHistogram_ProduceAccurateTelemetry()
    {
        // 1) Streaming hub chunked ingestion + rolling window + materialization
        var hub = new WaveformStreamHub();
        string sid = hub.CreateStream("live_osc", ["v(in)", "v(out)"], "time", "s");
        for (int c = 0; c < 4; ++c)
        {
            var ax = Enumerable.Range(c * 100, 100).Select(i => i * 1e-6).ToArray();
            var vin = ax.Select(_ => 5.0).ToArray();
            var vout = ax.Select(t => 5.0 * (1.0 - Math.Exp(-t / 1e-4))).ToArray();
            long seq = hub.AppendChunk(sid, ax, new Dictionary<string, double[]> { ["v(in)"] = vin, ["v(out)"] = vout }, markCompleted: c == 3);
            Assert.Equal(c + 1, seq);
        }

        Assert.True(hub.TryGetSnapshot(sid, out var snap, rollingWindowSpan: 1e-4, maxBuckets: 128));
        Assert.True(snap.Completed);
        Assert.Equal(400, snap.TotalSamples);
        Assert.True(snap.Axis.Length >= 50);
        Assert.True(snap.Axis[^1] - snap.Axis[0] <= 1.05e-4);

        var mat = hub.MaterializeDataset(sid);
        Assert.NotNull(mat);
        Assert.Equal(400, mat!.Axis.Length);

        // 2) Monte Carlo Histogram & Yield / Cp / Cpk
        var rng = new Random(12345);
        var samples = new double[200];
        for (int i = 0; i < samples.Length; ++i)
        {
            double z = Math.Sqrt(-2.0 * Math.Log(Math.Max(1e-12, rng.NextDouble()))) * Math.Cos(2.0 * Math.PI * rng.NextDouble());
            samples[i] = 5.0 + 0.1 * z;
        }
        var dist = WaveformSessionEngine.ComputeDistributionHistogram(
            samples, "v(out)", binCount: 12, lowerSpecLimit: 4.7, upperSpecLimit: 5.3);

        Assert.Equal(200, dist.SampleCount);
        Assert.Equal(12, dist.BinCounts.Length);
        Assert.Equal(13, dist.BinEdges.Length);
        Assert.Equal(200, dist.BinCounts.Sum());
        Assert.InRange(dist.Mean, 4.95, 5.05);
        Assert.InRange(dist.StdDev, 0.08, 0.12);
        Assert.True(dist.YieldPercent!.Value >= 95.0);
        Assert.InRange(dist.Cp!.Value, 0.8, 1.3);
        Assert.InRange(dist.Cpk!.Value, 0.75, 1.3);
    }

    [Fact]
    public async Task WorkbenchServer_Phase3And4HttpEndpoints_ServeTimingDiffImportStreamHistogramWcpAndGpuShaders()
    {
        int port;
        using (var listener = new TcpListener(IPAddress.Loopback, 0))
        {
            listener.Start();
            port = ((IPEndPoint)listener.LocalEndpoint).Port;
        }

        await using var server = new WorkbenchServer(port);
        server.Start();
        using var http = new HttpClient { BaseAddress = new Uri($"http://127.0.0.1:{port}") };

        // 1) Verify Phase 3 & Phase 4 GPU WebGL2 shaders & UI controls are served in /
        string html = await http.GetStringAsync("/");
        Assert.Contains("renderBandsTo2d", html);
        Assert.Contains("renderEyePersistenceTo2d", html);
        Assert.Contains("gl.TRIANGLE_STRIP", html);
        Assert.Contains("gl.blendFunc(gl.SRC_ALPHA, gl.ONE)", html);
        Assert.Contains("btn-deck-timing", html);
        Assert.Contains("btn-deck-diff", html);
        Assert.Contains("btn-deck-live", html);
        Assert.Contains("camp-run-mc", html);

        // 2) Run two transient simulations via /api/deck/simulate so we have two datasets to diff & measure
        async Task<string> RunRcTran(double rVal)
        {
            string deck = $"* RC\nV1 in 0 PULSE(0 5 0 1u 1u 5m 10m)\nR1 in out {rVal}\nC1 out 0 1u\n.TRAN 10u 2m\n.END\n";
            var resp = await http.PostAsync("/api/deck/simulate", new StringContent(
                JsonSerializer.Serialize(new { deck, analysis = "tran", start = 0.0, stop = 2e-3, step = 1e-5 }),
                Encoding.UTF8, "application/json"));
            Assert.Equal(HttpStatusCode.OK, resp.StatusCode);
            using var doc = JsonDocument.Parse(await resp.Content.ReadAsStringAsync());
            return doc.RootElement.GetProperty("dataset_id").GetString()!;
        }

        string ds1 = await RunRcTran(1000.0);
        string ds2 = await RunRcTran(1050.0);

        // 3) POST /api/waveform/timing
        var tmResp = await http.PostAsync("/api/waveform/timing", new StringContent(
            JsonSerializer.Serialize(new { datasetId = ds1, signal = "v(out)", referenceSignal = "v(in)" }),
            Encoding.UTF8, "application/json"));
        Assert.Equal(HttpStatusCode.OK, tmResp.StatusCode);
        using (var tmDoc = JsonDocument.Parse(await tmResp.Content.ReadAsStringAsync()))
        {
            Assert.True(tmDoc.RootElement.GetProperty("rise_time_s").GetDouble() > 1e-3);
            Assert.True(tmDoc.RootElement.GetProperty("high_level").GetDouble() > 4.0);
        }

        // 4) POST /api/waveform/diff
        var diffResp = await http.PostAsync("/api/waveform/diff", new StringContent(
            JsonSerializer.Serialize(new { referenceDatasetId = ds1, currentDatasetId = ds2, signal = "v(out)", absTolerance = 1e-3, relTolerance = 1e-3 }),
            Encoding.UTF8, "application/json"));
        Assert.Equal(HttpStatusCode.OK, diffResp.StatusCode);
        using (var diffDoc = JsonDocument.Parse(await diffResp.Content.ReadAsStringAsync()))
        {
            Assert.False(diffDoc.RootElement.GetProperty("passed").GetBoolean());
            Assert.True(diffDoc.RootElement.GetProperty("max_abs_error").GetDouble() > 0.02);
            Assert.True(diffDoc.RootElement.GetProperty("rms_error").GetDouble() > 0.01);
        }

        // 5) POST /api/waveform/export (FST) -> POST /api/waveform/import (FST binary round-trip!)
        var expResp = await http.PostAsync("/api/waveform/export", new StringContent(
            JsonSerializer.Serialize(new { datasetId = ds1, format = "fst", includeDigital = true }),
            Encoding.UTF8, "application/json"));
        Assert.Equal(HttpStatusCode.OK, expResp.StatusCode);
        byte[] fstBytes = await expResp.Content.ReadAsByteArrayAsync();
        var impResp = await http.PostAsync("/api/waveform/import", new StringContent(
            JsonSerializer.Serialize(new { format = "fst", name = "reimported.fst", base64Bytes = Convert.ToBase64String(fstBytes) }),
            Encoding.UTF8, "application/json"));
        Assert.Equal(HttpStatusCode.OK, impResp.StatusCode);
        using (var impDoc = JsonDocument.Parse(await impResp.Content.ReadAsStringAsync()))
        {
            Assert.Equal("import_fst", impDoc.RootElement.GetProperty("backend").GetString());
            Assert.True(impDoc.RootElement.GetProperty("sample_count").GetInt32() > 50);
        }

        // 6) Streaming scope start -> append -> snapshot
        var stResp = await http.PostAsync("/api/waveform/stream/start", new StringContent(
            JsonSerializer.Serialize(new { name = "test_stream", signals = new[] { "v(a)" } }),
            Encoding.UTF8, "application/json"));
        Assert.Equal(HttpStatusCode.OK, stResp.StatusCode);
        string streamId;
        using (var stDoc = JsonDocument.Parse(await stResp.Content.ReadAsStringAsync()))
            streamId = stDoc.RootElement.GetProperty("stream_id").GetString()!;

        var appResp = await http.PostAsync("/api/waveform/stream/append", new StringContent(
            JsonSerializer.Serialize(new { streamId, axis = new[] { 0.0, 1e-6, 2e-6 }, series = new Dictionary<string, double[]> { ["v(a)"] = [0.0, 2.5, 5.0] }, completed = true }),
            Encoding.UTF8, "application/json"));
        Assert.Equal(HttpStatusCode.OK, appResp.StatusCode);

        var snapResp = await http.GetAsync($"/api/waveform/stream/snapshot?id={Uri.EscapeDataString(streamId)}");
        Assert.Equal(HttpStatusCode.OK, snapResp.StatusCode);
        using (var snapDoc = JsonDocument.Parse(await snapResp.Content.ReadAsStringAsync()))
        {
            Assert.True(snapDoc.RootElement.GetProperty("completed").GetBoolean());
            Assert.Equal(3, snapDoc.RootElement.GetProperty("total_samples").GetInt32());
        }

        // 7) POST /api/campaign/histogram (parallel native C++26 Monte Carlo!)
        var mcResp = await http.PostAsync("/api/campaign/histogram", new StringContent(
            JsonSerializer.Serialize(new { metricName = "v(out)", trials = 24, vdd = 10.0, r1 = 1000.0, r2 = 1000.0, relSigma = 0.05, seed = 7, bins = 10, lowerSpecLimit = 4.4, upperSpecLimit = 5.6 }),
            Encoding.UTF8, "application/json"));
        Assert.Equal(HttpStatusCode.OK, mcResp.StatusCode);
        using (var mcDoc = JsonDocument.Parse(await mcResp.Content.ReadAsStringAsync()))
        {
            Assert.Equal(24, mcDoc.RootElement.GetProperty("sample_count").GetInt32());
            Assert.InRange(mcDoc.RootElement.GetProperty("mean").GetDouble(), 4.7, 5.3);
            Assert.True(mcDoc.RootElement.GetProperty("yield_percent").GetDouble() > 50.0);
        }

        // 8) Extended Surfer WCP commands (set_cursor & add_variables)
        var wcpResp = await http.PostAsync("/api/waveform/surfer-wcp", new StringContent(
            JsonSerializer.Serialize(new { command = "set_cursor", timestamp = 12345UL, host = "127.0.0.1", port = 59997 }),
            Encoding.UTF8, "application/json"));
        Assert.Equal(HttpStatusCode.OK, wcpResp.StatusCode);
        using (var wcpDoc = JsonDocument.Parse(await wcpResp.Content.ReadAsStringAsync()))
        {
            Assert.Equal("set_cursor", wcpDoc.RootElement.GetProperty("command").GetString());
            Assert.Contains("set_cursor", wcpDoc.RootElement.GetProperty("command_json").GetString());
        }
    }
}
