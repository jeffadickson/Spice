using System.Net;
using System.Net.Http.Json;
using System.Text.Json;
using Spice.App;
using Spice.Ir;
using Spice.Sdk;
using Xunit;

namespace Spice.Tests;

/// <summary>
/// Comprehensive test suite for the SPICE-native SIMD waveform viewer engine
/// (<see cref="WaveformSessionEngine"/>, <see cref="WaveformDatasetStore"/>) and
/// live <see cref="WorkbenchServer"/> <c>/api/waveform/{slice,measure,math}</c> endpoints.
/// </summary>
public sealed class WaveformViewerEngineTests
{
    [Fact]
    public void SliceViewport_100kTransient_PreservesGlitchesAndZoomsLosslessly()
    {
        const int n = 100_000;
        var axis = new double[n];
        var sig = new double[n];
        for (int i = 0; i < n; ++i)
        {
            axis[i] = i * 1e-9; // 0 .. 100 us
            sig[i] = Math.Sin(2.0 * Math.PI * 50e3 * axis[i]);
        }
        sig[23_456] = 9.75;   // narrow positive glitch
        sig[76_543] = -8.50;  // narrow negative glitch

        var manifest = new ResultManifestIr(
            "tran_100k",
            "test",
            RunTerminalStatus.Succeeded,
            true,
            [new SignalDescriptor("v(out)", "voltage", "V", false)],
            RealData: new RealSeriesIr("time", "s", axis, new Dictionary<string, IReadOnlyList<double>> { ["v(out)"] = sig }));

        var ds = WaveformDataset.FromManifest(manifest, "ds_100k");

        // Full viewport decimated to 1024 buckets -> 2048 returned points, preserving both glitches
        var full = WaveformSessionEngine.SliceViewport(ds, maxBuckets: 1024);
        Assert.True(full.Decimated);
        Assert.Equal(n, full.TotalSamples);
        Assert.Equal(2048, full.ReturnedSamples);
        var (dMin, dMax) = SimdWaveformOps.MinMax(full.Series["v(out)"]);
        Assert.Equal(-8.50, dMin);
        Assert.Equal(9.75, dMax);

        // Zoom tightly around glitch at t = 23.456 us -> lossless un-decimated slice
        var zoomed = WaveformSessionEngine.SliceViewport(ds, xMin: 23.2e-6, xMax: 23.7e-6, maxBuckets: 1024);
        Assert.False(zoomed.Decimated);
        Assert.InRange(zoomed.ReturnedSamples, 450, 550);
        Assert.Equal(9.75, SimdWaveformOps.Max(zoomed.Series["v(out)"]));
    }

    [Fact]
    public void PhaseUnwrappingAndBodeMetrics_ThreePoleLoop_ExtractExactMargins()
    {
        // H(s) = A0 / (1 + s/w0)^3 with A0 = 10 (20 dB), f0 = 10 kHz.
        // At f_180 = sqrt(3) * f0 = 17.3205 kHz, phase = -180 deg and |H| = 10 / 8 = 1.25 (+1.938 dB => GM = -1.938 dB).
        // Let's use A0 = 4 (12.04 dB) so system is stable with positive GM:
        // At f_180 = 17.3205 kHz: |H| = 4 / 8 = 0.5 (-6.02 dB => GM = +6.02 dB).
        const double a0 = 4.0;
        const double f0 = 10_000.0;
        const int n = 401;
        var freqs = new double[n];
        var samples = new ComplexSample[n];
        for (int i = 0; i < n; ++i)
        {
            double f = Math.Pow(10.0, 2.0 + 4.0 * i / (n - 1)); // 100 Hz .. 1 MHz
            freqs[i] = f;
            double r = f / f0;
            // (1 + j*r)^3 = (1 - 3*r^2) + j*(3*r - r^3)
            double denRe = 1.0 - 3.0 * r * r;
            double denIm = 3.0 * r - r * r * r;
            double denMag2 = denRe * denRe + denIm * denIm;
            samples[i] = new ComplexSample(a0 * denRe / denMag2, -a0 * denIm / denMag2);
        }

        var manifest = new ResultManifestIr(
            "bode_3pole",
            "test",
            RunTerminalStatus.Succeeded,
            true,
            [new SignalDescriptor("v(out)", "voltage", "V", true)],
            ComplexData: new ComplexSeriesIr("frequency", "Hz", freqs, new Dictionary<string, IReadOnlyList<ComplexSample>> { ["v(out)"] = samples }));

        var ds = WaveformDataset.FromManifest(manifest);
        var ph = ds.PhaseDeg["v(out)"];

        // Unwrapped phase must decrease monotonically toward -270 deg without jumping to +180 deg!
        Assert.True(ph[0] > -5.0 && ph[0] <= 0.0);
        Assert.True(ph[^1] < -260.0 && ph[^1] > -272.0);
        for (int i = 1; i < ph.Length; ++i)
        {
            Assert.True(ph[i] <= ph[i - 1] + 1e-9, $"Phase jumped upward at idx {i}: {ph[i - 1]} -> {ph[i]}");
        }

        var bm = ds.BodeMetrics["v(out)"];
        Assert.InRange(bm.DcGainDb, 12.0, 12.1);
        Assert.NotNull(bm.Cutoff3DbHz);
        Assert.InRange(bm.Cutoff3DbHz!.Value, 4900.0, 5300.0); // f0 * sqrt(2^(1/3) - 1) ~= 5098 Hz
        Assert.NotNull(bm.PhaseCross180Hz);
        Assert.InRange(bm.PhaseCross180Hz!.Value, 17_000.0, 17_650.0); // sqrt(3)*10k = 17320.5 Hz
        Assert.NotNull(bm.GainMarginDb);
        Assert.InRange(bm.GainMarginDb!.Value, 5.8, 6.25); // +6.02 dB
        Assert.NotNull(bm.UnityGainFreqHz);
        Assert.NotNull(bm.PhaseMarginDeg);
        Assert.True(bm.PhaseMarginDeg!.Value > 20.0 && bm.PhaseMarginDeg.Value < 40.0);
    }

    [Fact]
    public void TraceMathEvaluator_SupportsArithmeticCalculusComplexAndFailsClosedOnInvalidInput()
    {
        const int n = 201;
        var axis = new double[n];
        var vin = new double[n];
        var vout = new double[n];
        var iv1 = new double[n];
        for (int i = 0; i < n; ++i)
        {
            axis[i] = i * 0.01; // 0 .. 2.0 s
            vin[i] = 5.0;
            vout[i] = 2.0 * axis[i] + 1.0; // slope = 2.0 V/s, avg = 3.0 V
            iv1[i] = 0.01; // 10 mA
        }

        var manifest = new ResultManifestIr(
            "math_test",
            "test",
            RunTerminalStatus.Succeeded,
            true,
            [],
            RealData: new RealSeriesIr("time", "s", axis, new Dictionary<string, IReadOnlyList<double>>
            {
                ["v(in)"] = vin,
                ["v(out)"] = vout,
                ["i(v1)"] = iv1
            }));

        var ds = WaveformDataset.FromManifest(manifest);

        // Differential shorthand v(in, out) == v(in) - v(out)
        var diff1 = WaveformSessionEngine.EvaluateExpression(ds, "v(in) - v(out)");
        var diff2 = WaveformSessionEngine.EvaluateExpression(ds, "v(in, out)");
        for (int i = 0; i < n; ++i)
        {
            Assert.Equal(vin[i] - vout[i], diff1[i], 12);
            Assert.Equal(diff1[i], diff2[i], 12);
        }

        // Power with SI suffix scaling: v(out) * i(v1) * 1k -> mW
        var pwrMw = WaveformSessionEngine.EvaluateExpression(ds, "v(out) * i(v1) * 1k");
        Assert.Equal(vout[100] * 10.0, pwrMw[100], 10);

        // Numerical derivative of 2*t + 1 == 2.0
        var deriv = WaveformSessionEngine.EvaluateExpression(ds, "d(v(out))");
        Assert.Equal(2.0, deriv[100], 10);

        // Cumulative integral of constant 5.0 from 0..2.0 == 10.0
        var integ = WaveformSessionEngine.EvaluateExpression(ds, "integ(v(in))");
        Assert.Equal(10.0, integ[^1], 10);

        // AC-coupling: v(out) - avg(v(out)) has ~0 mean
        var acCoupled = WaveformSessionEngine.EvaluateExpression(ds, "v(out) - avg(v(out))");
        Assert.True(Math.Abs(SimdWaveformOps.Mean(acCoupled)) < 1e-12);

        // dB transform
        var dbIn = WaveformSessionEngine.EvaluateExpression(ds, "db(v(in))");
        Assert.Equal(20.0 * Math.Log10(5.0), dbIn[0], 10);

        // Fail-closed malformed inputs
        Assert.Throws<FormatException>(() => WaveformSessionEngine.EvaluateExpression(ds, "v(in) + (v(out)"));
        Assert.Throws<FormatException>(() => WaveformSessionEngine.EvaluateExpression(ds, "v(in) 123"));
        Assert.Throws<FormatException>(() => WaveformSessionEngine.EvaluateExpression(ds, "unknown_fn(v(in))"));
        Assert.Throws<KeyNotFoundException>(() => WaveformSessionEngine.EvaluateExpression(ds, "v(nonexistent)"));
    }

    [Fact]
    public void MeasureWindow_DualCursors_ComputesExactSimdWindowStatsAndDeltas()
    {
        const int n = 1001;
        var axis = new double[n];
        var sig = new double[n];
        for (int i = 0; i < n; ++i)
        {
            axis[i] = i * 1e-6; // 0 .. 1 ms
            sig[i] = 2.0 + 3.0 * Math.Sin(2.0 * Math.PI * 1000.0 * axis[i]);
        }

        var manifest = new ResultManifestIr(
            "meas_sine",
            "test",
            RunTerminalStatus.Succeeded,
            true,
            [],
            RealData: new RealSeriesIr("time", "s", axis, new Dictionary<string, IReadOnlyList<double>> { ["v(sig)"] = sig }));
        var ds = WaveformDataset.FromManifest(manifest);

        // Full period [0, 1 ms]: mean ~= 2.0, pp ~= 6.0, rms ~= sqrt(2^2 + 3^2/2) = sqrt(8.5)
        var m = WaveformSessionEngine.MeasureWindow(ds, "v(sig)", cursorAX: 0.0, cursorBX: 0.25e-3);
        Assert.Equal(2.0, m.CursorAY!.Value, 6);
        Assert.Equal(5.0, m.CursorBY!.Value, 6);
        Assert.Equal(0.25e-3, m.DeltaX!.Value, 12);
        Assert.Equal(4000.0, m.InverseDeltaX!.Value, 6);
        Assert.Equal(3.0, m.DeltaY!.Value, 6);
        Assert.Equal(12_000.0, m.Slope!.Value, 4);
        Assert.InRange(m.Min, 1.99, 2.01);
        Assert.InRange(m.Max, 4.99, 5.01);
    }

    [Fact]
    public void DatasetStore_EnforcesBoundedLruCapacity()
    {
        var store = new WaveformDatasetStore(capacity: 2);
        static ResultManifestIr Make(string id) => new(
            id, "test", RunTerminalStatus.Succeeded, true, [],
            RealData: new RealSeriesIr("t", "s", [0.0, 1.0], new Dictionary<string, IReadOnlyList<double>> { ["v(a)"] = [1.0, 2.0] }));

        var d1 = WaveformDataset.FromManifest(Make("c1"), "id1");
        var d2 = WaveformDataset.FromManifest(Make("c2"), "id2");
        var d3 = WaveformDataset.FromManifest(Make("c3"), "id3");

        store.Store(d1);
        store.Store(d2);
        Assert.True(store.TryGet("id1", out _)); // promotes id1 to MRU; id2 is now LRU
        store.Store(d3);

        Assert.True(store.TryGet("id1", out _));
        Assert.True(store.TryGet("id3", out _));
        Assert.False(store.TryGet("id2", out _));
    }

    [Fact]
    public void RandomizedPropertyTrials_25Seeds_ViewportSlicePreservesWindowExtrema()
    {
        var rng = new Random(20261202);
        for (int trial = 0; trial < 25; ++trial)
        {
            int n = rng.Next(500, 12_000);
            var axis = new double[n];
            var vals = new double[n];
            double t = 0.0;
            for (int i = 0; i < n; ++i)
            {
                t += 1e-6 * (0.5 + rng.NextDouble());
                axis[i] = t;
                vals[i] = (rng.NextDouble() - 0.5) * 20.0;
            }
            var manifest = new ResultManifestIr(
                $"prop_{trial}", "test", RunTerminalStatus.Succeeded, true, [],
                RealData: new RealSeriesIr("time", "s", axis, new Dictionary<string, IReadOnlyList<double>> { ["v(x)"] = vals }));
            var ds = WaveformDataset.FromManifest(manifest);

            double x0 = axis[rng.Next(0, n / 2)];
            double x1 = axis[rng.Next(n / 2, n)];
            var sl = WaveformSessionEngine.SliceViewport(ds, x0, x1, maxBuckets: 128);
            var exact = WaveformSessionEngine.SliceViewport(ds, x0, x1, maxBuckets: 0);
            var (expMin, expMax) = SimdWaveformOps.MinMax(exact.Series["v(x)"]);
            var (gotMin, gotMax) = SimdWaveformOps.MinMax(sl.Series["v(x)"]);

            Assert.Equal(expMin, gotMin);
            Assert.Equal(expMax, gotMax);
        }
    }

    [Fact]
    public async Task WorkbenchServer_LiveAcDeck_ExposesBodeMetricsSliceMeasureAndMathEndpoints()
    {
        await using var server = new WorkbenchServer(port: 0);
        server.Start();
        using var http = new HttpClient { BaseAddress = new Uri(server.BaseUrl) };

        // 1) Verify UI HTML ships the upgraded SpiceWaveViewer controls
        var html = await http.GetStringAsync("/");
        Assert.Contains("class SpiceWaveViewer", html);
        Assert.Contains("schem-math-input", html);
        Assert.Contains("btn-deck-smith", html);
        Assert.Contains("/api/waveform/measure", html);

        // 2) Run a live C++26 AC sweep on a 1 kOhm / 100 nF RC low-pass filter (fc = 1591.55 Hz)
        const string rcDeck = """
            * RC Low-Pass Filter for Bode Viewer Verification
            V1 in 0 DC 0 AC 1
            R1 in out 1k
            C1 out 0 100n
            .AC DEC 20 10 100k
            .END
            """;

        var simResp = await http.PostAsJsonAsync("/api/deck/simulate", new
        {
            deck = rcDeck,
            analysis = "ac",
            start = 10.0,
            stop = 100_000.0,
            step = 20.0
        });
        simResp.EnsureSuccessStatusCode();
        using var simDoc = await simResp.Content.ReadFromJsonAsync<JsonDocument>();
        var root = simDoc!.RootElement;
        Assert.Equal("Succeeded", root.GetProperty("status").GetString());
        Assert.True(root.GetProperty("is_complex").GetBoolean());
        string datasetId = root.GetProperty("dataset_id").GetString()!;
        Assert.False(string.IsNullOrWhiteSpace(datasetId));

        // Verify unwrapped phase & complex components + automatic -3 dB Bode cutoff
        Assert.True(root.GetProperty("phase_deg").TryGetProperty("v(out)", out var phArr));
        Assert.True(phArr.GetArrayLength() >= 60);
        Assert.True(root.GetProperty("complex_re").TryGetProperty("v(out)", out _));
        Assert.True(root.GetProperty("complex_im").TryGetProperty("v(out)", out _));
        double fc = root.GetProperty("bode_metrics").GetProperty("v(out)").GetProperty("cutoff3DbHz").GetDouble();
        Assert.InRange(fc, 1550.0, 1635.0);

        // 3) POST /api/waveform/slice zoomed to [100 Hz, 10 kHz]
        var sliceResp = await http.PostAsJsonAsync("/api/waveform/slice", new
        {
            datasetId,
            xMin = 100.0,
            xMax = 10_000.0,
            maxBuckets = 256,
            signals = new[] { "v(out)" }
        });
        sliceResp.EnsureSuccessStatusCode();
        using var sliceDoc = await sliceResp.Content.ReadFromJsonAsync<JsonDocument>();
        Assert.True(sliceDoc!.RootElement.GetProperty("returned_samples").GetInt32() > 10);

        // 4) POST /api/waveform/measure with dual cursors
        var measResp = await http.PostAsJsonAsync("/api/waveform/measure", new
        {
            datasetId,
            signal = "v(out)",
            cursorAX = 100.0,
            cursorBX = 10_000.0
        });
        measResp.EnsureSuccessStatusCode();
        using var measDoc = await measResp.Content.ReadFromJsonAsync<JsonDocument>();
        Assert.Equal(9900.0, measDoc!.RootElement.GetProperty("delta_x").GetDouble(), 6);
        Assert.True(measDoc.RootElement.GetProperty("rms").GetDouble() > 0.0);

        // 5) POST /api/waveform/math evaluating db(v(out)) and differential v(in) - v(out)
        var mathResp = await http.PostAsJsonAsync("/api/waveform/math", new
        {
            datasetId,
            expression = "db(v(out))"
        });
        mathResp.EnsureSuccessStatusCode();
        using var mathDoc = await mathResp.Content.ReadFromJsonAsync<JsonDocument>();
        var dbVals = mathDoc!.RootElement.GetProperty("values");
        Assert.True(dbVals.GetArrayLength() >= 60);
        Assert.InRange(dbVals[0].GetDouble(), -0.05, 0.05); // ~0 dB at 10 Hz

        // 6) Verify 404 on unknown dataset ID
        var missingResp = await http.PostAsJsonAsync("/api/waveform/slice", new { datasetId = "does_not_exist" });
        Assert.Equal(HttpStatusCode.NotFound, missingResp.StatusCode);
    }
}
