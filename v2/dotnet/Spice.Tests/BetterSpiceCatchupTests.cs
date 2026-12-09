using System.Net.Http.Json;
using System.Text.Json;
using Spice.App;
using Spice.Ir;
using Spice.Schematic;
using Spice.Sdk;
using Xunit;

namespace Spice.Tests;

public sealed class BetterSpiceCatchupTests
{
    [Fact]
    public void NativeLiveSession_HotSwapPreservesState_And_AutoTimestepWorks()
    {
        using var backend = new NativeCppBackend(enableAudits: false);

        var advice = backend.RecommendAutoTimestep("""
            * 100kHz sine RC
            V1 in 0 SIN(0 1 100k)
            R1 in out 1k
            C1 out 0 1n
            .end
            """);
        Assert.InRange(advice.StepS, 2e-7, 3e-7);
        Assert.InRange(advice.StopS, 4.9e-5, 5.1e-5);
        Assert.Contains("SIN", advice.Reason, StringComparison.OrdinalIgnoreCase);

        const string chargeDeck = """
            * RC charge
            V1 in 0 5
            R1 in out 1k
            C1 out 0 1u IC=0
            .end
            """;
        using var live = backend.CreateLiveSession(chargeDeck, method: 1, startup: 1);
        var chunk1 = live.Step(10e-6, 100);
        Assert.NotNull(chunk1.RealData);
        double vBefore = chunk1.RealData!.SignalValues["V(out)"][^1];
        Assert.InRange(vBefore, 3.05, 3.25); // 5*(1-e^-1) ~= 3.16V

        // Hot-swap V1->0V and R1->2k without resetting C1 voltage
        const string dischargeDeck = """
            * RC discharge
            V1 in 0 0
            R1 in out 2k
            C1 out 0 1u IC=0
            .end
            """;
        var swap = live.UpdateNetlist(dischargeDeck);
        Assert.True(swap.PreservedNodes >= 2);

        var chunk2 = live.Step(1e-6, 1);
        double vAfter = chunk2.RealData!.SignalValues["V(out)"][0];
        Assert.InRange(vAfter, vBefore - 0.02, vBefore + 0.01);

        string ledgerJson = live.GetPowerLedgerJson();
        Assert.Contains("totalSourcedW", ledgerJson, StringComparison.Ordinal);
        Assert.Contains("efficiencyPct", ledgerJson, StringComparison.Ordinal);
    }

    [Fact]
    public void FftSpectrum_ComputesExactThdSnrSinadSfdrEnob_AndHarmonics()
    {
        // Construct a coherent 10-cycle sine (1.0 Vpk) + 10% 3rd harmonic (-20 dBc) + tiny deterministic noise.
        const int n = 1024;
        double fs = 102400.0; // df = 100 Hz; fundBin = 10 -> f0 = 1000 Hz
        var axis = new double[n];
        var sig = new double[n];
        var rng = new Random(20261204);
        for (int i = 0; i < n; ++i)
        {
            double t = i / fs;
            axis[i] = t;
            double noise = (rng.NextDouble() - 0.5) * 2e-4;
            sig[i] = Math.Sin(2.0 * Math.PI * 1000.0 * t)
                   + 0.1 * Math.Sin(2.0 * Math.PI * 3000.0 * t)
                   + noise;
        }

        var manifest = new ResultManifestIr(
            "fft_test", "synthetic", RunTerminalStatus.Succeeded, Complete: true,
            Signals: [new SignalDescriptor("v(out)", "voltage", "V", IsComplex: false)],
            RealData: new RealSeriesIr("time", "s", axis,
                new Dictionary<string, IReadOnlyList<double>>(StringComparer.OrdinalIgnoreCase) { ["v(out)"] = sig }));
        var ds = WaveformDataset.FromManifest(manifest);

        var fft = WaveformSessionEngine.ComputeFftSpectrum(ds, "v(out)", "hann", maxFftPoints: 1024);
        Assert.InRange(fft.FundamentalHz, 950.0, 1050.0);
        Assert.InRange(fft.ThdPercent, 9.0, 11.0); // 10% 3rd harmonic
        Assert.InRange(fft.ThdDb, -21.5, -18.5);   // -20 dB
        Assert.InRange(fft.SfdrDb, 18.5, 21.5);    // +20 dBc SFDR limited by H3
        Assert.True(fft.SnrDb > 55.0, $"Expected SNR > 55 dB, got {fft.SnrDb}");
        Assert.InRange(fft.SinadDb, 18.0, 21.5);
        Assert.InRange(fft.EnobBits, 2.5, 3.5);    // (20 - 1.76) / 6.02 ~= 3.03 bits
        Assert.NotNull(fft.Harmonics);
        Assert.Contains(fft.Harmonics!, h => h.Order == 3 && h.RelativeDb is > -21.5 and < -18.5);
    }

    [Fact]
    public void EngineeringAnalytics_TornadoSoaAndHtmlReport_WorkEndToEnd()
    {
        // Divider Vout = 10 * R2 / (R1 + R2) where R2 has 3x wider tolerance than R1 -> R2 dominates variance share.
        var rng = new Random(7);
        int n = 64;
        var r1 = new double[n];
        var r2 = new double[n];
        var y = new double[n];
        for (int i = 0; i < n; ++i)
        {
            r1[i] = 1000.0 * (1.0 + 0.02 * (rng.NextDouble() - 0.5));
            r2[i] = 1000.0 * (1.0 + 0.10 * (rng.NextDouble() - 0.5));
            y[i] = 10.0 * r2[i] / (r1[i] + r2[i]);
        }

        var tornado = EngineeringAnalytics.ComputeSensitivityTornado(
            new Dictionary<string, double[]> { ["R1"] = r1, ["R2"] = r2 }, y);
        Assert.Equal(2, tornado.Count);
        Assert.Equal("R2", tornado[0].ParameterName);
        Assert.True(tornado[0].VarianceSharePercent > 80.0);
        Assert.True(tornado[0].PearsonCorrelation > 0.8);
        Assert.True(tornado[1].PearsonCorrelation < -0.05);

        // SOA Overstress evaluation
        var soa = EngineeringAnalytics.EvaluateSoa(
            totalSourcedW: 0.5, totalDissipatedW: 0.5, netReactiveW: 0.0, balanceErrorW: 0.0, efficiencyPct: 100.0,
            [
                ("R1", "R", 5.0, 0.05, 0.25, MaxPowerW: 0.125, MaxVoltageV: 50.0, MaxCurrentA: 0.02),
                ("R2", "R", 5.0, 0.05, 0.25, MaxPowerW: 0.5, MaxVoltageV: 50.0, MaxCurrentA: 0.1)
            ]);
        Assert.Contains(soa.Diagnostics, d => d.Code == "W_OVER_POWER" && d.ComponentId == "R1");
        Assert.Contains(soa.Diagnostics, d => d.Code == "W_OVER_CURRENT" && d.ComponentId == "R1");
        Assert.True(soa.Components[0].Overstressed);
        Assert.False(soa.Components[1].Overstressed);

        // Standalone HTML report
        string html = EngineeringAnalytics.GenerateEngineeringReportHtml(new EngineeringReportRequest(
            CircuitName: "Divider Qualification",
            Summary: "10V resistive divider check",
            OperatingPointVoltages: new Dictionary<string, double> { ["V(in)"] = 10.0, ["V(out)"] = 5.0 },
            PowerAndSoa: soa,
            Measurements: [new SpecCheckEntry("Vout_DC", 5.0, "V", 4.8, 5.2)],
            Tornado: tornado,
            MonteCarloYieldPct: 98.5,
            MonteCarloCp: 1.45,
            MonteCarloCpk: 1.38,
            Notes: ["Zero convergence warnings"]));

        Assert.Contains("<!DOCTYPE html>", html, StringComparison.Ordinal);
        Assert.Contains("Divider Qualification", html, StringComparison.Ordinal);
        Assert.Contains("PASS", html, StringComparison.Ordinal);
        Assert.Contains("OVERSTRESS", html, StringComparison.Ordinal);
        Assert.Contains("<svg", html, StringComparison.Ordinal);
    }

    [Fact]
    public async Task BypassPart_OpenAndShort_SimulateAccuratelyWithoutDeletingWires()
    {
        static SchematicDocument MakeDivider(string? r2Bypass) => new(
            SchemaVersion: "2.1",
            Name: "BypassDivider",
            RootSheet: new SchematicSheet(
                "root", "Root",
                [
                    new PlacedComponent("V1", "spice.vsrc", 0, 0, 0, new Dictionary<string, double> { ["dc_volts"] = 10.0 }),
                    new PlacedComponent("R1", "spice.resistor", 100, 0, 0, new Dictionary<string, double> { ["ohms"] = 1000.0 }),
                    new PlacedComponent("R2", "spice.resistor", 200, 0, 0, new Dictionary<string, double> { ["ohms"] = 1000.0 }, BypassMode: r2Bypass)
                ],
                [
                    new WireNet("0", [new PinRef("V1", "n"), new PinRef("R2", "n")], IsGlobalGround: true),
                    new WireNet("in", [new PinRef("V1", "p"), new PinRef("R1", "p")]),
                    new WireNet("out", [new PinRef("R1", "n"), new PinRef("R2", "p")])
                ]));

        using var backend = new NativeCppBackend(enableAudits: false);

        async Task<double> SolveOut(string? bypassMode)
        {
            string netlist = SchematicCompiler.ExportSpiceNetlist(MakeDivider(bypassMode), AnalysisKind.OperatingPoint);
            var res = await backend.RunSpiceDeckAsync("bypass", netlist, AnalysisKind.OperatingPoint);
            return res.RealData!.SignalValues["V(out)"][0];
        }

        Assert.InRange(await SolveOut(null), 4.99, 5.01);      // Normal: 5.0 V
        Assert.InRange(await SolveOut("open"), 9.99, 10.01);   // R2 open: 10.0 V
        Assert.InRange(await SolveOut("short"), -0.01, 0.01);  // R2 short: ~0.0 V
    }

    [Fact]
    public async Task ExternalImporters_LtspiceAscAndKicadSch_CompileAndSimulate()
    {
        const string ltspiceAsc = """
            Version 4
            SHEET 1 880 680
            WIRE 0 16 112 16
            WIRE 112 96 112 128
            WIRE 112 128 208 128
            WIRE 0 96 0 208
            WIRE 112 208 112 224
            FLAG 0 208 0
            FLAG 112 224 0
            FLAG 208 128 out
            SYMBOL voltage 0 0 R0
            SYMATTR InstName V1
            SYMATTR Value 10
            SYMBOL res 96 0 R0
            SYMATTR InstName R1
            SYMATTR Value 1k
            SYMBOL res 96 112 R0
            SYMATTR InstName R2
            SYMATTR Value 3k
            TEXT 200 200 Left 2 !.op
            """;

        var ascRes = ExternalSchematicImporters.ImportAuto("divider.asc", ltspiceAsc);
        Assert.Equal("ltspice.asc", ascRes.SourceFormat);
        Assert.Equal(3, ascRes.MappedComponentCount);
        Assert.Equal(1, ascRes.DirectiveCount);
        Assert.Empty(ascRes.UnmappedSymbols);

        using var backend = new NativeCppBackend(enableAudits: false);
        string ascNet = SchematicCompiler.ExportSpiceNetlist(ascRes.Document, AnalysisKind.OperatingPoint);
        var ascOp = await backend.RunSpiceDeckAsync("asc_div", ascNet, AnalysisKind.OperatingPoint);
        Assert.InRange(ascOp.RealData!.SignalValues["V(out)"][0], 7.49, 7.51); // 10 * 3k / (1k + 3k) = 7.5V

        const string kicadSch = """
            (kicad_sch (version 20231120) (generator "eeschema")
              (wire (pts (xy 10 10) (xy 30 10)))
              (wire (pts (xy 30 17.62) (xy 30 26.19)))
              (wire (pts (xy 10 20.16) (xy 10 35)))
              (wire (pts (xy 30 33.81) (xy 30 35)))
              (label "out" (at 30 22 0))
              (symbol (lib_id "power:GND") (at 10 35 0) (property "Value" "GND"))
              (symbol (lib_id "power:GND") (at 30 35 0) (property "Value" "GND"))
              (symbol (lib_id "Simulation_SPICE:VDC") (at 10 15.08 0)
                (property "Reference" "V1")
                (property "Value" "12"))
              (symbol (lib_id "Device:R") (at 30 13.81 0)
                (property "Reference" "R1")
                (property "Value" "2k"))
              (symbol (lib_id "Device:R") (at 30 30 0)
                (property "Reference" "R2")
                (property "Value" "4k"))
              (text ".op" (at 50 10 0))
            )
            """;

        var kicadRes = ExternalSchematicImporters.ImportAuto("divider.kicad_sch", kicadSch);
        Assert.Equal("kicad.sch", kicadRes.SourceFormat);
        Assert.Equal(3, kicadRes.MappedComponentCount);
        Assert.Equal(1, kicadRes.DirectiveCount);
        string kicadNet = SchematicCompiler.ExportSpiceNetlist(kicadRes.Document, AnalysisKind.OperatingPoint);
        var kicadOp = await backend.RunSpiceDeckAsync("kicad_div", kicadNet, AnalysisKind.OperatingPoint);
        Assert.InRange(kicadOp.RealData!.SignalValues["V(out)"][0], 7.99, 8.01); // 12 * 4k / (2k + 4k) = 8.0V
    }

    [Fact]
    public async Task McpServer_JsonRpc2Protocol_ExercisesToolsEndToEnd()
    {
        using var mcp = new SpiceMcpServer();

        string initResp = (await mcp.HandleRequestJsonAsync("""{"jsonrpc":"2.0","id":1,"method":"initialize","params":{}}"""))!;
        Assert.Contains("spice-v2-mcp", initResp, StringComparison.Ordinal);

        string listResp = (await mcp.HandleRequestJsonAsync("""{"jsonrpc":"2.0","id":2,"method":"tools/list","params":{}}"""))!;
        Assert.Contains("live_start", listResp, StringComparison.Ordinal);
        Assert.Contains("import_schematic", listResp, StringComparison.Ordinal);
        Assert.Contains("generate_report", listResp, StringComparison.Ordinal);

        string openResp = (await mcp.HandleRequestJsonAsync("""
            {"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"open_circuit","arguments":{"netlist":"* MCP Test\nV1 in 0 10\nR1 in out 100\nR2 out 0 100\n.end"}}}
            """))!;
        Assert.Contains("\"isError\":false", openResp, StringComparison.Ordinal);

        string opResp = (await mcp.HandleRequestJsonAsync("""
            {"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"run_analysis","arguments":{"analysis":"op"}}}
            """))!;
        Assert.Contains("Succeeded", opResp, StringComparison.Ordinal);

        string measResp = (await mcp.HandleRequestJsonAsync("""
            {"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"get_measurements","arguments":{}}}
            """))!;
        Assert.Contains("\"final\":5", measResp, StringComparison.Ordinal);

        string liveStart = (await mcp.HandleRequestJsonAsync("""
            {"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"live_start","arguments":{}}}
            """))!;
        Assert.Contains("\"totalSourcedW\":0.5", liveStart, StringComparison.Ordinal);

        string liveStep = (await mcp.HandleRequestJsonAsync("""
            {"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"live_step","arguments":{"dtS":1e-4,"steps":5}}}
            """))!;
        Assert.Contains("\"sampleCount\":5", liveStep, StringComparison.Ordinal);

        string repResp = (await mcp.HandleRequestJsonAsync("""
            {"jsonrpc":"2.0","id":8,"method":"tools/call","params":{"name":"generate_report","arguments":{"title":"MCP Report"}}}
            """))!;
        Assert.Contains("MCP Report", repResp, StringComparison.Ordinal);
    }

    [Fact]
    public async Task WorkbenchServer_NewCatchupRoutes_WorkOverHttp()
    {
        await using var server = new WorkbenchServer(port: 0);
        server.Start();
        using var http = new HttpClient { BaseAddress = new Uri(server.BaseUrl) };

        const string deck = "* HTTP Live\nV1 in 0 10\nR1 in out 100\nR2 out 0 100\n.end";

        // 1. Auto-timestep
        var autoResp = await http.PostAsJsonAsync("/api/schematic/auto-timestep", new { netlist = deck });
        autoResp.EnsureSuccessStatusCode();
        var autoJson = await autoResp.Content.ReadFromJsonAsync<JsonElement>();
        Assert.True(autoJson.GetProperty("step_s").GetDouble() > 0);

        // 2. Power & SOA
        var psResp = await http.PostAsJsonAsync("/api/schematic/power-soa", new { netlist = deck });
        psResp.EnsureSuccessStatusCode();
        var psJson = await psResp.Content.ReadFromJsonAsync<JsonElement>();
        Assert.InRange(psJson.GetProperty("totalSourcedW").GetDouble(), 0.499, 0.501);

        // 3. Live start -> step -> edit -> stop
        var lsResp = await http.PostAsJsonAsync("/api/live/start", new { netlist = deck });
        lsResp.EnsureSuccessStatusCode();
        string sid = (await lsResp.Content.ReadFromJsonAsync<JsonElement>()).GetProperty("session_id").GetString()!;

        var stepResp = await http.PostAsJsonAsync("/api/live/step", new { sessionId = sid, dtS = 1e-4, steps = 4 });
        stepResp.EnsureSuccessStatusCode();
        var stepJson = await stepResp.Content.ReadFromJsonAsync<JsonElement>();
        Assert.Equal(4, stepJson.GetProperty("axis").GetArrayLength());

        var editResp = await http.PostAsJsonAsync("/api/live/edit", new
        {
            sessionId = sid,
            netlist = "* Edited\nV1 in 0 10\nR1 in out 100\nR2 out 0 300\n.end"
        });
        editResp.EnsureSuccessStatusCode();
        Assert.True((await editResp.Content.ReadFromJsonAsync<JsonElement>()).GetProperty("preserved_nodes").GetInt32() >= 2);

        var stopResp = await http.PostAsJsonAsync("/api/live/stop", new { sessionId = sid });
        stopResp.EnsureSuccessStatusCode();
        Assert.True((await stopResp.Content.ReadFromJsonAsync<JsonElement>()).GetProperty("stopped").GetBoolean());

        // 4. Monte Carlo histogram with Tornado sensitivity
        var mcResp = await http.PostAsJsonAsync("/api/campaign/histogram", new { trials = 24, vdd = 10.0, r1 = 1000.0, r2 = 1000.0, relSigma = 0.05 });
        mcResp.EnsureSuccessStatusCode();
        var mcJson = await mcResp.Content.ReadFromJsonAsync<JsonElement>();
        Assert.Equal(2, mcJson.GetProperty("tornado").GetArrayLength());

        // 5. One-click HTML Engineering Report
        var repResp = await http.PostAsJsonAsync("/api/report/html", new { circuitName = "HTTP Report", netlist = deck });
        repResp.EnsureSuccessStatusCode();
        var repJson = await repResp.Content.ReadFromJsonAsync<JsonElement>();
        Assert.Contains("HTTP Report", repJson.GetProperty("html").GetString()!, StringComparison.Ordinal);
    }

    [Fact]
    public async Task CapiAndDiodePhysics_UltraLowIsLedAndDotTemp_MatchSpicesExactValues()
    {
        using var backend = new NativeCppBackend(enableAudits: false);

        // Regression 1 (kExpMaxArg=80): Ultra-low-IS GaAsP LED (ln(I/IS) ~= 41.7 > old clamp 40)
        // Must match ngspice/Shockley (2.0509 V) within 5 mV instead of artificial 2.177 V clamp.
        const string ledDeck = """
            * Red GaAsP LED High-N Forward OP
            .MODEL DLED D(IS=1e-20 N=1.85 RS=4.0)
            V1 in 0 DC 5.0
            R1 in out 220
            D1 out 0 DLED
            .OP
            .END
            """;
        var ledOp = await backend.RunSpiceDeckAsync("led_reg", ledDeck, AnalysisKind.OperatingPoint);
        Assert.Equal(RunTerminalStatus.Succeeded, ledOp.Status);
        double vLed = ledOp.RealData!.SignalValues["V(out)"][0];
        Assert.InRange(vLed, 2.045, 2.056);

        // Regression 2 (C-API .TEMP propagation): .TEMP 85 vs .TEMP -20 must shift diode Vf cleanly.
        static string MakeTempDiodeDeck(double tempC) => $"""
            * Diode Temp {tempC}C
            .TEMP {tempC}
            .MODEL DT D(IS=1e-14 N=1 RS=2 EG=1.11 XTI=3)
            I1 0 out DC 1m
            D1 out 0 DT
            .OP
            .END
            """;
        var opHot = await backend.RunSpiceDeckAsync("temp_hot", MakeTempDiodeDeck(85), AnalysisKind.OperatingPoint);
        var opCold = await backend.RunSpiceDeckAsync("temp_cold", MakeTempDiodeDeck(-20), AnalysisKind.OperatingPoint);
        double vHot = opHot.RealData!.SignalValues["V(out)"][0];
        double vCold = opCold.RealData!.SignalValues["V(out)"][0];
        Assert.InRange(vHot, 0.548, 0.558);
        Assert.InRange(vCold, 0.735, 0.745);
        Assert.True(vCold > vHot + 0.15, $"Expected cold Vf ({vCold}) > hot Vf ({vHot}) + 0.15V");
    }
}
