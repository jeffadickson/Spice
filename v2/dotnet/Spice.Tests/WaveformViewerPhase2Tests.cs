using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using Cameo.Fst;
using Spice.App;
using Spice.Ir;
using Spice.Schematic;
using Spice.Sdk;
using Xunit;

namespace Spice.Tests;

public sealed class WaveformViewerPhase2Tests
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
    public void SpiceProbeLookupRemainsCaseInsensitiveAfterSlicing()
    {
        var ds = MakeTransientDataset("probe", [0, 1], new() { ["v(out)"] = [3, 4] });
        var view = WaveformSessionEngine.SliceViewport(ds, signals: ["V(OUT)"]);
        Assert.Equal(new double[] { 3, 4 }, view.Series["v(out)"]);
    }

    [Fact]
    public void ComputeFftSpectrum_ResamplesNonUniformSpiceGrid_AndExtractsFundamentalAndThd()
    {
        // Non-uniform time grid over 16 ms (16 cycles of 1 kHz + 10% 3rd harmonic at 3 kHz).
        const int n = 1200;
        const double tEnd = 0.016;
        var t = new double[n];
        var v = new double[n];
        for (int i = 0; i < n; ++i)
        {
            double u = (double)i / (n - 1);
            // Slight monotonic warping to simulate adaptive SPICE time stepping.
            double ti = tEnd * (0.9 * u + 0.1 * u * u);
            t[i] = ti;
            v[i] = 1.0 * Math.Sin(2.0 * Math.PI * 1000.0 * ti)
                 + 0.1 * Math.Sin(2.0 * Math.PI * 3000.0 * ti);
        }

        var ds = MakeTransientDataset("fft_test", t, new() { ["v(out)"] = v });
        var fft = WaveformSessionEngine.ComputeFftSpectrum(ds, "v(out)", window: "hann", maxFftPoints: 2048);

        Assert.Equal(2048, fft.FftSize);
        Assert.Equal(1025, fft.FrequenciesHz.Length);
        Assert.Equal(1025, fft.MagnitudeDb.Length);
        Assert.InRange(fft.FundamentalHz, 950.0, 1050.0);
        Assert.InRange(fft.FundamentalPeak, 0.90, 1.10);
        Assert.InRange(fft.FundamentalDb, -1.0, 1.0);
        // True THD = 0.1 / 1.0 = 10%
        Assert.InRange(fft.ThdPercent, 8.5, 11.5);
        Assert.True(fft.NoiseFloorDb < -40.0);
    }

    [Fact]
    public void BuildEyeDiagram_NrzBitStream_ComputesOpenEyeHeightAndWidth()
    {
        // 1 Gbps NRZ pattern (UI = 1 ns), 16 bits, 3.3 V swing with finite 100 ps rise/fall edges.
        const double ui = 1e-9;
        int[] bits = [0, 1, 0, 1, 1, 0, 0, 1, 0, 1, 1, 1, 0, 0, 1, 0];
        const int samplesPerBit = 40;
        int n = bits.Length * samplesPerBit;
        var t = new double[n];
        var v = new double[n];
        double prev = 0.0;

        for (int b = 0; b < bits.Length; ++b)
        {
            double target = bits[b] * 3.3;
            for (int k = 0; k < samplesPerBit; ++k)
            {
                int idx = b * samplesPerBit + k;
                double frac = (double)k / samplesPerBit;
                t[idx] = (b + frac) * ui;
                // Smooth 10% edge transition at start of each bit.
                double s = Math.Clamp(frac / 0.10, 0.0, 1.0);
                v[idx] = prev + (target - prev) * s;
            }
            prev = target;
        }

        var ds = MakeTransientDataset("eye_test", t, new() { ["v(dq)"] = v });
        var eye = WaveformSessionEngine.BuildEyeDiagram(ds, "v(dq)", unitIntervalS: ui, uiSpan: 2, samplesPerTrace: 128);

        Assert.Equal(2, eye.UiSpan);
        Assert.Equal(128, eye.PhaseAxisS.Length);
        Assert.True(eye.Traces.Length >= 8);
        Assert.InRange(eye.ThresholdV, 1.5, 1.8);
        Assert.True(eye.EyeHeightV > 3.0, $"Expected wide open eye height, got {eye.EyeHeightV}");
        Assert.True(eye.EyeWidthS > 0.75 * ui, $"Expected wide open eye width, got {eye.EyeWidthS}");
        Assert.True(eye.JitterPeakToPeakS < 0.25 * ui);
    }

    [Fact]
    public void ComputeFamilyEnvelope_MultiCornerWaveforms_ProducesOrderedBands()
    {
        const int n = 100;
        var runs = new List<WaveformDataset>();
        double[] gains = [0.8, 0.9, 1.0, 1.1, 1.2];
        for (int r = 0; r < gains.Length; ++r)
        {
            var t = new double[n];
            var y = new double[n];
            for (int i = 0; i < n; ++i)
            {
                t[i] = i * 1e-5;
                y[i] = gains[r] * (1.0 - Math.Exp(-t[i] / 2e-4));
            }
            runs.Add(MakeTransientDataset($"corner_{r}", t, new() { ["v(out)"] = y }));
        }

        var env = WaveformSessionEngine.ComputeFamilyEnvelope(runs, "v(out)", gridPoints: 128);

        Assert.Equal(5, env.RunCount);
        Assert.Equal(128, env.Axis.Length);
        for (int i = 10; i < env.Axis.Length; ++i)
        {
            Assert.True(env.Min[i] < env.Mean[i]);
            Assert.True(env.Mean[i] < env.Max[i]);
            Assert.True(env.StdDev[i] > 0.0);
            Assert.Equal(env.Mean[i] + 3.0 * env.StdDev[i], env.Plus3Sigma[i], 10);
            Assert.Equal(env.Mean[i] - 3.0 * env.StdDev[i], env.Minus3Sigma[i], 10);
        }
    }

    [Fact]
    public void ExtractDigitalLanes_SquareWaveWithNoise_SchmittHysteresisCountsExactEdges()
    {
        const int n = 400;
        var t = new double[n];
        var v = new double[n];
        for (int i = 0; i < n; ++i)
        {
            t[i] = i * 1e-6;
            // 4 complete periods of 0..3.3V square wave with 20 mV ripple near rails.
            int halfPeriod = (i / 50) % 2;
            v[i] = (halfPeriod == 1 ? 3.3 : 0.0) + 0.02 * Math.Sin(i * 1.3);
        }

        var ds = MakeTransientDataset("dig_test", t, new() { ["v(clk)"] = v });
        var lanes = WaveformSessionEngine.ExtractDigitalLanes(ds);

        Assert.Single(lanes);
        var clk = lanes[0];
        Assert.Equal("v(clk)", clk.SignalId);
        Assert.Equal(7, clk.EdgeCount); // 8 half-periods => 7 transitions
        Assert.InRange(clk.DutyCycle, 0.45, 0.55);
    }

    [Fact]
    public void ExportVcdAndCsv_AndBinaryFstRoundTrip_PreserveAnalogAndDigitalData()
    {
        var t = new double[50];
        var v = new double[50];
        for (int i = 0; i < t.Length; ++i)
        {
            t[i] = i * 1e-6;
            v[i] = 2.5 + 2.5 * Math.Sin(2.0 * Math.PI * i / 25.0);
        }

        var ds = MakeTransientDataset("export_test", t, new() { ["v(out)"] = v });

        string vcd = WaveformSessionEngine.ExportVcd(ds, includeDigitalLanes: true);
        Assert.Contains("$scope module analog $end", vcd);
        Assert.Contains("$var real 64", vcd);
        Assert.Contains("$scope module digital $end", vcd);
        Assert.Contains("$var wire 1", vcd);
        Assert.Contains("$enddefinitions $end", vcd);

        string csv = WaveformSessionEngine.ExportCsv(ds);
        Assert.StartsWith("time,v(out)", csv);
        Assert.True(csv.Split('\n', StringSplitOptions.RemoveEmptyEntries).Length == 51);

        // First-class binary FST export via Cameo.Fst.FstWriter + round-trip read via Cameo.Fst.FstReader.
        byte[] fstBytes = WaveformExportAndWcp.ExportFstBytes(ds, includeDigitalLanes: true);
        Assert.True(fstBytes.Length > 100);

        using var ms = new MemoryStream(fstBytes);
        using var reader = new FstReader(ms);
        Assert.Equal("Spice V2", reader.Version);
        var analogSig = reader.Find("analog.v_out");
        var digitalSig = reader.Find("digital.v_out_dig");
        Assert.NotNull(analogSig);
        Assert.NotNull(digitalSig);
        Assert.True(analogSig!.IsReal);
        Assert.Equal(1, digitalSig!.Width);

        var traces = reader.Read([analogSig.Handle, digitalSig.Handle]);
        var analogTrace = traces[analogSig.Handle];
        var digitalTrace = traces[digitalSig.Handle];
        Assert.True(analogTrace.Reals.Count >= 40);
        Assert.Equal(v[0], analogTrace.Reals[0], 12);
        Assert.Equal(v[^1], analogTrace.Reals[^1], 12);
        Assert.True(digitalTrace.Values.Count >= 3);
    }

    [Fact]
    public async Task SurferWcpClient_SendsNullTerminatedJsonFrame_AndReceivesAck()
    {
        using var listener = new TcpListener(IPAddress.Loopback, 0);
        listener.Start();
        int port = ((IPEndPoint)listener.LocalEndpoint).Port;

        string? receivedFrame = null;
        var serverTask = Task.Run(async () =>
        {
            using var sock = await listener.AcceptTcpClientAsync();
            using var stream = sock.GetStream();
            var buf = new byte[1024];
            int n = await stream.ReadAsync(buf);
            int nul = Array.IndexOf(buf, (byte)0, 0, n);
            receivedFrame = Encoding.UTF8.GetString(buf, 0, nul >= 0 ? nul : n);
            byte[] ack = Encoding.UTF8.GetBytes("{\"type\":\"ack\"}\0");
            await stream.WriteAsync(ack);
            await stream.FlushAsync();
        });

        string cmd = SurferWcpClient.BuildLoadWaveformCommand("/tmp/demo.fst");
        var resp = await SurferWcpClient.SendCommandAsync("127.0.0.1", port, cmd, TimeSpan.FromSeconds(2));
        await serverTask;

        Assert.True(resp.Connected);
        Assert.Equal(cmd, receivedFrame);
        Assert.Contains("\"ack\"", resp.ResponseJson);
    }

    [Fact]
    public async Task WorkbenchServer_Phase2Endpoints_FftEyeDigitalEnvelopeExportAndWebGl2Ui()
    {
        string tmpLib = Path.Combine(Path.GetTempPath(), $"spice_p2_lib_{Guid.NewGuid():N}.json");
        try
        {
            await using var server = new WorkbenchServer(0, library: new ComponentLibraryStore(tmpLib));
            server.Start();
            using var http = new HttpClient { BaseAddress = new Uri(server.BaseUrl) };

            // 1. Verify UI HTML includes GPU WebGL2 engine and Phase 2 controls.
            string html = await http.GetStringAsync("/");
            Assert.Contains("class WebGl2TraceEngine", html);
            Assert.Contains("getContext('webgl2'", html);
            Assert.Contains("btn-schem-gpu", html);
            Assert.Contains("btn-deck-fft", html);
            Assert.Contains("btn-deck-eye", html);
            Assert.Contains("btn-deck-logic", html);
            Assert.Contains("btn-deck-fst", html);
            Assert.Contains("btn-deck-vcd", html);
            Assert.Contains("camp-run-env", html);

            // 2. Run a live transient sine-driven RC simulation to populate WaveformDatasetStore.
            const string deck = """
                Phase 2 Sine RC Transient
                V1 in 0 SIN(0 2 1k)
                R1 in out 1k
                C1 out 0 100n
                .TRAN 20u 8m
                .END
                """;
            var simResp = await http.PostAsync(
                "/api/deck/simulate",
                new StringContent(JsonSerializer.Serialize(new
                {
                    deck,
                    analysis = "tran",
                    step = 2e-5,
                    stop = 8e-3
                }), Encoding.UTF8, "application/json"));
            simResp.EnsureSuccessStatusCode();
            using var simJson = JsonDocument.Parse(await simResp.Content.ReadAsStringAsync());
            string dsId = simJson.RootElement.GetProperty("dataset_id").GetString()!;
            Assert.False(string.IsNullOrWhiteSpace(dsId));

            // 3. /api/waveform/fft
            var fftResp = await http.PostAsync(
                "/api/waveform/fft",
                new StringContent(JsonSerializer.Serialize(new { datasetId = dsId, signal = "v(out)", window = "hann" }),
                    Encoding.UTF8, "application/json"));
            fftResp.EnsureSuccessStatusCode();
            using var fftJson = JsonDocument.Parse(await fftResp.Content.ReadAsStringAsync());
            double f0 = fftJson.RootElement.GetProperty("fundamental_hz").GetDouble();
            Assert.InRange(f0, 850.0, 1150.0);

            // 4. /api/waveform/eye
            var eyeResp = await http.PostAsync(
                "/api/waveform/eye",
                new StringContent(JsonSerializer.Serialize(new { datasetId = dsId, signal = "v(out)", unitIntervalS = 1e-3 }),
                    Encoding.UTF8, "application/json"));
            eyeResp.EnsureSuccessStatusCode();
            using var eyeJson = JsonDocument.Parse(await eyeResp.Content.ReadAsStringAsync());
            Assert.True(eyeJson.RootElement.GetProperty("traces").GetArrayLength() >= 4);

            // 5. /api/waveform/digital
            var digResp = await http.PostAsync(
                "/api/waveform/digital",
                new StringContent(JsonSerializer.Serialize(new { datasetId = dsId, signals = new[] { "v(in)", "v(out)" } }),
                    Encoding.UTF8, "application/json"));
            digResp.EnsureSuccessStatusCode();
            using var digJson = JsonDocument.Parse(await digResp.Content.ReadAsStringAsync());
            Assert.Equal(2, digJson.RootElement.GetProperty("lanes").GetArrayLength());

            // 6. /api/waveform/export (FST + VCD)
            var fstResp = await http.PostAsync(
                "/api/waveform/export",
                new StringContent(JsonSerializer.Serialize(new { datasetId = dsId, format = "fst" }),
                    Encoding.UTF8, "application/json"));
            fstResp.EnsureSuccessStatusCode();
            byte[] fstBytes = await fstResp.Content.ReadAsByteArrayAsync();
            using (var reader = new FstReader(new MemoryStream(fstBytes)))
            {
                Assert.NotNull(reader.Find("analog.v_out"));
                Assert.NotNull(reader.Find("digital.v_out_dig"));
            }

            var vcdResp = await http.PostAsync(
                "/api/waveform/export",
                new StringContent(JsonSerializer.Serialize(new { datasetId = dsId, format = "vcd" }),
                    Encoding.UTF8, "application/json"));
            vcdResp.EnsureSuccessStatusCode();
            string vcdText = await vcdResp.Content.ReadAsStringAsync();
            Assert.Contains("$var real 64", vcdText);

            // 7. /api/campaign/run (transient multi-corner envelope) + /api/waveform/envelope
            var campResp = await http.PostAsync(
                "/api/campaign/run",
                new StringContent(JsonSerializer.Serialize(new
                {
                    vdd = 5.0,
                    r1 = 1000.0,
                    r2Values = new[] { 500.0, 1000.0, 2000.0, 4000.0 },
                    analysis = "tran"
                }), Encoding.UTF8, "application/json"));
            campResp.EnsureSuccessStatusCode();
            using var campJson = JsonDocument.Parse(await campResp.Content.ReadAsStringAsync());
            Assert.Equal(4, campJson.RootElement.GetProperty("envelope").GetProperty("run_count").GetInt32());
            var ids = campJson.RootElement.GetProperty("dataset_ids").EnumerateArray().Select(e => e.GetString()!).ToArray();
            Assert.Equal(4, ids.Length);

            var envResp = await http.PostAsync(
                "/api/waveform/envelope",
                new StringContent(JsonSerializer.Serialize(new { datasetIds = ids, signal = "v(out)", gridPoints = 64 }),
                    Encoding.UTF8, "application/json"));
            envResp.EnsureSuccessStatusCode();
            using var envJson = JsonDocument.Parse(await envResp.Content.ReadAsStringAsync());
            Assert.Equal(4, envJson.RootElement.GetProperty("run_count").GetInt32());
            Assert.Equal(64, envJson.RootElement.GetProperty("mean").GetArrayLength());
        }
        finally
        {
            if (File.Exists(tmpLib)) File.Delete(tmpLib);
        }
    }
}
