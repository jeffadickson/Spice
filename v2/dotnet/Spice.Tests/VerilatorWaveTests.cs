using System.Net;
using System.Net.Http.Json;
using System.Net.Sockets;
using System.Text.Json;
using Cameo.Fst;
using Spice.App;
using Spice.Sdk;
using Xunit;

namespace Spice.Tests;

/// <summary>Exercise the public import and viewport paths with HDL signal identities.</summary>
public sealed class VerilatorWaveTests
{
    private sealed class VerilatorFixtureAttribute : FactAttribute
    {
        public VerilatorFixtureAttribute()
        {
            if (string.IsNullOrWhiteSpace(Environment.GetEnvironmentVariable("SPICE_VERILATOR_FST")))
                Skip = "Run scripts/New-VerilatorWave.ps1 and set SPICE_VERILATOR_FST.";
        }
    }

    [VerilatorFixture]
    public void VerilatorTracePreservesAliasesCaseAndPicoseconds()
    {
        var input = File.ReadAllBytes(Environment.GetEnvironmentVariable("SPICE_VERILATOR_FST")!);
        var data = WaveformExportAndWcp.ImportFstBytes(input);
        var slice = WaveformSessionEngine.SliceViewport(data);
        Assert.Equal(7, data.Series.Count);
        Assert.Equal(7, slice.Series.Count);
        Assert.Equal("s", slice.AxisUnit);
        // $finish at 1750 ps has no value change.
        Assert.Equal(4, slice.Axis.Length);
        int[] ps = [0, 250, 1000, 1500];
        for (int i = 0; i < ps.Length; ++i)
            Assert.InRange(Math.Abs(slice.Axis[i] - ps[i] * 1e-12), 0, 1e-23);
        const string top = "TOP.VerilatorWave.";
        Assert.Equal(new double[] { 0, 1, 1, 0 }, slice.Series[top + "ready"]);
        Assert.Equal(new double[] { 1, 1, 0, 0 }, slice.Series[top + "Ready"]);
        Assert.Equal(new double[] { 0.125, 0.125, -0.75, 1.25 }, slice.Series[top + "volts"]);
        foreach (string scope in new[] { top, top + "probe." })
        {
            Assert.Equal(new double[] { 1, 0, 1, 0 }, slice.Series[scope + "parity"]);
            var bus = Assert.Single(slice.Series, kv => kv.Key.StartsWith(scope + "data", StringComparison.Ordinal));
            Assert.Equal(new double[] { 128, 3, 254, 0 }, bus.Value);
        }
    }

    [VerilatorFixture]
    public async Task WorkbenchKeepsDistinctPinsAfterFailedImport()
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
        var bytes = File.ReadAllBytes(Environment.GetEnvironmentVariable("SPICE_VERILATOR_FST")!);
        const string path = "/api/waveform/import";
        using var result = await http.PostAsJsonAsync(path, new { format = "fst", base64Bytes = bytes });
        result.EnsureSuccessStatusCode();
        var view = await result.Content.ReadFromJsonAsync<JsonElement>();
        string id = view.GetProperty("dataset_id").GetString()!;
        foreach (string invalid in new[] { "!", "AQID", Convert.ToBase64String(bytes[..16]) })
        {
            using var bad = await http.PostAsJsonAsync(path, new { format = "fst", base64Bytes = invalid });
            Assert.Equal(HttpStatusCode.BadRequest, bad.StatusCode);
        }
        string[] pins = ["TOP.VerilatorWave.ready", "TOP.VerilatorWave.Ready"];
        using var response = await http.PostAsJsonAsync("/api/waveform/slice", new { datasetId = id, signals = pins });
        response.EnsureSuccessStatusCode();
        var sliced = await response.Content.ReadFromJsonAsync<JsonElement>();
        var traces = sliced.GetProperty("series");
        Assert.Equal(0, traces.GetProperty(pins[0])[0].GetDouble());
        Assert.Equal(1, traces.GetProperty(pins[1])[0].GetDouble());
    }

    // A fast local regression independent of an installed RTL toolchain.
    [Theory]
    [InlineData("Q")]
    [InlineData("q")]
    public void FstNamesRetainCaseAndRejectDuplicatePaths(string secondName)
    {
        string path = Path.Combine(Path.GetTempPath(), $"{Guid.NewGuid():N}.fst");
        try
        {
            using (var writer = new FstWriter(path))
            {
                writer.PushScope("dut");
                int a = writer.AddVariable("q", 1);
                int b = writer.AddVariable(secondName, 1);
                writer.PopScope();
                writer.SetTime(0);
                writer.EmitInteger(a, 1);
                writer.EmitInteger(b, 0);
                writer.SetTime(1);
                writer.EmitInteger(a, 0);
                writer.EmitInteger(b, 1);
            }
            byte[] input = File.ReadAllBytes(path);
            if (secondName == "q")
            {
                Assert.Throws<FormatException>(() => WaveformExportAndWcp.ImportFstBytes(input));
                return;
            }
            var data = WaveformExportAndWcp.ImportFstBytes(input);
            var slice = WaveformSessionEngine.SliceViewport(data);
            Assert.Equal(new double[] { 1, 0 }, slice.Series["dut.q"]);
            Assert.Equal(new double[] { 0, 1 }, slice.Series["dut.Q"]);
        }
        finally { File.Delete(path); }
    }
}
