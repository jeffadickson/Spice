using System.Net.Http.Json;
using System.Text.Json;
using Spice.App;
using Spice.Ir;
using Spice.Schematic;
using Spice.Sdk;
using Xunit;

namespace Spice.Tests;

public sealed class BetterSpicePhase2Tests
{
    [Fact]
    public async Task EasyEdaProImporter_ParsesEschAndSimulatesAccurately()
    {
        const string esch = """
            ["DOCTYPE","SCH","1.1"]
            ["WIRE","w1",[[100,80,200,80]]]
            ["WIRE","w2",[[200,120,200,160]]]
            ["WIRE","w3",[[100,120,100,200],[200,200,100,200]]]
            ["NETFLAG","f1","GND",100,200]
            ["NETFLAG","f2","out",200,140]
            ["COMPONENT","c1","Simulation:Voltage",100,100,0]
            ["ATTR","a1","c1","Designator","V1"]
            ["ATTR","a2","c1","Value","12"]
            ["PIN","p1","c1","1",100,80]
            ["PIN","p2","c1","2",100,120]
            ["COMPONENT","c2","Device:Resistor",200,100,0]
            ["ATTR","a3","c2","Designator","R1"]
            ["ATTR","a4","c2","Value","2k"]
            ["PIN","p3","c2","1",200,80]
            ["PIN","p4","c2","2",200,120]
            ["COMPONENT","c3","Device:Resistor",200,180,0]
            ["ATTR","a5","c3","Designator","R2"]
            ["ATTR","a6","c3","Value","6k"]
            ["PIN","p5","c3","1",200,160]
            ["PIN","p6","c3","2",200,200]
            ["TEXT","t1",".op",300,50]
            """;

        var imported = ExternalSchematicImporters.ImportAuto("divider.esch", esch);
        Assert.Equal("easyeda.pro", imported.SourceFormat);
        Assert.Equal(3, imported.MappedComponentCount);
        Assert.Equal(1, imported.DirectiveCount);
        Assert.Empty(imported.UnmappedSymbols);

        using var backend = new NativeCppBackend(enableAudits: false);
        string netlist = SchematicCompiler.ExportSpiceNetlist(imported.Document, AnalysisKind.OperatingPoint);
        var op = await backend.RunSpiceDeckAsync("easyeda_div", netlist, AnalysisKind.OperatingPoint);
        Assert.InRange(op.RealData!.SignalValues["V(out)"][0], 8.99, 9.01); // 12 * 6k / (2k + 6k) = 9.0V
    }

    [Fact]
    public async Task PartWizardAndModelCompare_SynthesizeAndCharacterizeAcrossFamilies()
    {
        var schottky = PartWizard.Synthesize(new PartWizardRequest("schottky", "WIZ_SCH",
            new Dictionary<string, double> { ["vf_v"] = 0.35, ["if_a"] = 0.01, ["rs_ohm"] = 0.2 }));
        var siDiode = PartWizard.Synthesize(new PartWizardRequest("diode", "WIZ_SI",
            new Dictionary<string, double> { ["vf_v"] = 0.72, ["if_a"] = 0.01, ["rs_ohm"] = 0.5 }));
        var led = PartWizard.Synthesize(new PartWizardRequest("led", "WIZ_LED",
            new Dictionary<string, double> { ["vf_v"] = 2.0, ["if_a"] = 0.01, ["rs_ohm"] = 3.0 }));
        var op1 = PartWizard.Synthesize(new PartWizardRequest("opamp", "WIZ_OP1",
            new Dictionary<string, double> { ["aol_db"] = 100, ["gbw_hz"] = 1e6 }));
        var op10 = PartWizard.Synthesize(new PartWizardRequest("opamp", "WIZ_OP10",
            new Dictionary<string, double> { ["aol_db"] = 100, ["gbw_hz"] = 1e7 }));
        var ldo = PartWizard.Synthesize(new PartWizardRequest("ldo", "WIZ_LDO33",
            new Dictionary<string, double> { ["vout_v"] = 3.3, ["dropout_v"] = 0.3 }));
        var mos = PartWizard.Synthesize(new PartWizardRequest("nmos", "WIZ_MOS",
            new Dictionary<string, double> { ["vth_v"] = 1.5, ["rds_on_ohm"] = 0.05 }));
        var bjt = PartWizard.Synthesize(new PartWizardRequest("npn", "WIZ_BJT",
            new Dictionary<string, double> { ["hfe"] = 180 }));
        var jfet = PartWizard.Synthesize(new PartWizardRequest("njf", "WIZ_JFET",
            new Dictionary<string, double> { ["vp_v"] = 2.5, ["idss_ma"] = 10 }));

        Assert.Contains(".MODEL WIZ_SCH D(", schottky.SpiceCard, StringComparison.Ordinal);
        Assert.Contains(".SUBCKT WIZ_OP1", op1.SpiceCard, StringComparison.Ordinal);
        Assert.Contains(".SUBCKT WIZ_LDO33", ldo.SpiceCard, StringComparison.Ordinal);
        Assert.Contains(".MODEL WIZ_MOS NMOS(", mos.SpiceCard, StringComparison.Ordinal);
        Assert.Contains(".MODEL WIZ_BJT NPN(", bjt.SpiceCard, StringComparison.Ordinal);
        Assert.Contains(".MODEL WIZ_JFET NJF(", jfet.SpiceCard, StringComparison.Ordinal);

        using var backend = new NativeCppBackend(enableAudits: false);
        var diodeCmp = await ModelCompareEngine.CompareAsync(backend, "diode",
        [
            (schottky.ModelName, schottky.SpiceCard),
            (siDiode.ModelName, siDiode.SpiceCard),
            (led.ModelName, led.SpiceCard)
        ]);
        Assert.Equal(3, diodeCmp.Profiles.Count);
        double vfSch = diodeCmp.Profiles[0].KeyFigures["Vf_at_10mA_V"];
        double vfSi = diodeCmp.Profiles[1].KeyFigures["Vf_at_10mA_V"];
        double vfLed = diodeCmp.Profiles[2].KeyFigures["Vf_at_10mA_V"];
        Assert.True(vfSch < vfSi && vfSi < vfLed, $"Expected Vf ordering Schottky({vfSch}) < Si({vfSi}) < LED({vfLed})");

        var opCmp = await ModelCompareEngine.CompareAsync(backend, "opamp",
        [
            (op1.ModelName, op1.SpiceCard),
            (op10.ModelName, op10.SpiceCard)
        ]);
        Assert.Equal(2, opCmp.Profiles.Count);
        Assert.True(opCmp.Profiles[1].KeyFigures["GBW_Hz"] > opCmp.Profiles[0].KeyFigures["GBW_Hz"] * 4.0);
    }

    [Fact]
    public void LiveMcuCosimEngine_DigitalBuckRegulates12VTo5V_WithLoadStep()
    {
        using var backend = new NativeCppBackend(enableAudits: false);
        var res = LiveMcuCosimEngine.RunDigitalBuck(backend, new LiveMcuBuckConfig(
            VinVolts: 12.0,
            TargetVoutVolts: 5.0,
            InductanceH: 100e-6,
            CapacitanceF: 47e-6,
            LoadResistanceOhms: 10.0,
            SampleRateHz: 20_000.0,
            Kp: 0.06,
            Ki: 160.0,
            Kd: 2.0e-5,
            DurationS: 8.0e-3,
            LoadStepTimeS: 3.0e-3,
            LoadStepResistanceOhms: 5.0));

        Assert.True(res.TimeS.Length >= 90);
        Assert.InRange(res.FinalVoutVolts, 4.85, 5.15);
        Assert.InRange(res.FinalDutyPercent, 38.0, 48.0);
        Assert.True(Math.Abs(res.SteadyStateErrorMv) < 150.0);
    }

    [Fact]
    public async Task CuratedCatalog1000PlusCircuits_VerifyAllPassWithLiveEquivalenceAndDatasetExport()
    {
        Assert.True(CuratedExampleCatalog.All.Count >= 1000, $"Expected >=1000 curated examples, got {CuratedExampleCatalog.All.Count}");
        Assert.True(CuratedExampleCatalog.Categories.Count >= 25, $"Expected >=25 categories, got {CuratedExampleCatalog.Categories.Count}");

        using var backend = new NativeCppBackend(enableAudits: false);
        var summary = await CircuitVerificationRunner.RunAsync(backend, category: null, checkLive: true, checkNgspice: false);

        var failures = summary.Items.Where(i => !i.Passed)
            .Select(i => $"{i.Id} ({i.Category}): val={i.MeasuredValue} [{i.ExpectedMin},{i.ExpectedMax}] {i.Error}")
            .ToList();
        Assert.True(summary.FailedCircuits == 0, $"Catalog verification failures ({summary.FailedCircuits}):\n{string.Join('\n', failures)}");
        Assert.Equal(CuratedExampleCatalog.All.Count, summary.PassedCircuits);
        Assert.True(summary.LiveChecksTotal >= 100);
        Assert.Equal(summary.LiveChecksTotal, summary.LiveChecksPassed);

        string html = CircuitVerificationRunner.GenerateHtmlReport(summary);
        Assert.Contains("Spice V2 Native C++26 Verification Report", html, StringComparison.Ordinal);
        Assert.Contains($"{summary.PassedCircuits} / {summary.TotalCircuits}", html, StringComparison.Ordinal);
        string statusJson = JsonSerializer.Serialize(CircuitVerificationRunner.BuildStatusObject(summary));
        Assert.Contains("spice-v2.verification.status.v1", statusJson, StringComparison.Ordinal);

        string tmpDir = Path.Combine(Path.GetTempPath(), $"spice_v2_ds_{Guid.NewGuid():N}");
        try
        {
            var exp = CuratedExampleCatalog.ExportDataset(tmpDir, category: "basics");
            Assert.True(exp.TotalCircuits >= 50);
            Assert.Equal(1, exp.CategoryCount);
            Assert.True(File.Exists(exp.IndexJsonPath));
            Assert.True(File.Exists(Path.Combine(tmpDir, "basics", "basics_div_half.cir")));
            Assert.True(File.Exists(Path.Combine(tmpDir, "basics", "basics_div_half.verify.json")));
        }
        finally
        {
            if (Directory.Exists(tmpDir)) Directory.Delete(tmpDir, recursive: true);
        }
    }

    [Fact]
    public async Task Phase2McpToolsAndWorkbenchHttpRoutes_WorkEndToEnd()
    {
        using var mcp = new SpiceMcpServer();
        string listResp = (await mcp.HandleRequestJsonAsync("""{"jsonrpc":"2.0","id":1,"method":"tools/list","params":{}}"""))!;
        Assert.Contains("list_examples", listResp, StringComparison.Ordinal);
        Assert.Contains("part_wizard", listResp, StringComparison.Ordinal);
        Assert.Contains("model_compare", listResp, StringComparison.Ordinal);
        Assert.Contains("simulate_mcu", listResp, StringComparison.Ordinal);
        Assert.Contains("verify_catalog", listResp, StringComparison.Ordinal);

        int basicsCount = CuratedExampleCatalog.Query("basics").Count;
        string exList = (await mcp.HandleRequestJsonAsync("""
            {"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"list_examples","arguments":{"category":"basics"}}}
            """))!;
        Assert.Contains($"\"totalCount\":{basicsCount}", exList, StringComparison.Ordinal);
        Assert.Contains($"\"catalogTotal\":{CuratedExampleCatalog.All.Count}", exList, StringComparison.Ordinal);

        string mcuResp = (await mcp.HandleRequestJsonAsync("""
            {"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"simulate_mcu","arguments":{"vinVolts":12,"targetVoutVolts":5}}}
            """))!;
        Assert.Contains("\"isError\":false", mcuResp, StringComparison.Ordinal);

        string verResp = (await mcp.HandleRequestJsonAsync("""
            {"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"verify_catalog","arguments":{"category":"basics","checkLive":false}}}
            """))!;
        Assert.Contains($"\"passedCircuits\":{basicsCount}", verResp, StringComparison.Ordinal);

        await using var server = new WorkbenchServer(port: 0);
        server.Start();
        using var http = new HttpClient { BaseAddress = new Uri(server.BaseUrl) };

        var exHttp = await http.GetFromJsonAsync<JsonElement>("/api/examples");
        Assert.Equal(CuratedExampleCatalog.All.Count, exHttp.GetProperty("total").GetInt32());
        Assert.True(exHttp.GetProperty("categories").GetArrayLength() >= 25);

        var pwHttp = await http.PostAsJsonAsync("/api/library/part-wizard", new { deviceFamily = "diode", modelName = "D_HTTP" });
        pwHttp.EnsureSuccessStatusCode();
        Assert.Contains(".MODEL D_HTTP", await pwHttp.Content.ReadAsStringAsync(), StringComparison.Ordinal);

        var mcuHttp = await http.PostAsJsonAsync("/api/schematic/simulate-mcu", new { vinVolts = 12.0, targetVoutVolts = 5.0 });
        mcuHttp.EnsureSuccessStatusCode();
        var mcuJson = await mcuHttp.Content.ReadFromJsonAsync<JsonElement>();
        Assert.InRange(mcuJson.GetProperty("final_vout_v").GetDouble(), 4.8, 5.2);

        var preHttp = await http.PostAsJsonAsync("/api/schematic/preflight", new { nodeCount = 50, elementCount = 120, stepS = 1e-6, stopS = 0.1 });
        preHttp.EnsureSuccessStatusCode();
        var preJson = await preHttp.Content.ReadFromJsonAsync<JsonElement>();
        Assert.True(preJson.GetProperty("isHeavyRun").GetBoolean());
    }

    [Fact]
    public async Task LiveSchematicView_VoltageWireColoring_FlowLayer_ThermalHalos_And_HttpOverlay()
    {
        // 1. Verify continuous polarity-aware voltage color ramp
        Assert.Equal("#64748b", SchematicCompiler.VoltageToColorHex(0.0));
        string cPos = SchematicCompiler.VoltageToColorHex(5.0);
        string cNeg = SchematicCompiler.VoltageToColorHex(-5.0);
        Assert.NotEqual("#64748b", cPos);
        Assert.NotEqual("#64748b", cNeg);
        Assert.NotEqual(cPos, cNeg);
        Assert.StartsWith("#", cPos, StringComparison.Ordinal);
        Assert.Equal(7, cPos.Length);

        // 2. Verify SVG export emits voltage-colored wires, twin .spice-wire-flow layer,
        //    pin voltage/net metadata, thermal/SOA halo, and bypass badges
        const string esch = """
            ["DOCTYPE","SCH","1.1"]
            ["WIRE","w1",[[100,80,200,80]]]
            ["WIRE","w2",[[200,120,200,160]]]
            ["WIRE","w3",[[100,120,100,200],[200,200,100,200]]]
            ["NETFLAG","f1","GND",100,200]
            ["NETFLAG","f2","in",150,80]
            ["NETFLAG","f3","out",200,140]
            ["COMPONENT","c1","Simulation:Voltage",100,100,0]
            ["ATTR","a1","c1","Designator","V1"]
            ["ATTR","a2","c1","Value","12"]
            ["PIN","p1","c1","1",100,80]
            ["PIN","p2","c1","2",100,120]
            ["COMPONENT","c2","Device:Resistor",200,100,0]
            ["ATTR","a3","c2","Designator","R1"]
            ["ATTR","a4","c2","Value","1k"]
            ["PIN","p3","c2","1",200,80]
            ["PIN","p4","c2","2",200,120]
            ["COMPONENT","c3","Device:Resistor",200,180,0]
            ["ATTR","a5","c3","Designator","R2"]
            ["ATTR","a6","c3","Value","1k"]
            ["PIN","p5","c3","1",200,160]
            ["PIN","p6","c3","2",200,200]
            """;
        var baseDoc = ExternalSchematicImporters.ImportAuto("live_div.esch", esch).Document;
        var comps = baseDoc.RootSheet.Components.ToList();
        int r1Idx = comps.FindIndex(c => c.InstanceId.Equals("R1", StringComparison.OrdinalIgnoreCase));
        Assert.True(r1Idx >= 0);
        comps[r1Idx] = comps[r1Idx] with { BypassMode = "short" };
        var doc = baseDoc with { RootSheet = baseDoc.RootSheet with { Components = comps } };

        var overlay = new OperatingPointOverlay(
            NodeVoltages: new Dictionary<string, double>(StringComparer.OrdinalIgnoreCase) { ["in"] = 12.0, ["out"] = -5.0 },
            BranchCurrents: new Dictionary<string, double>(StringComparer.OrdinalIgnoreCase) { ["V1"] = -0.012, ["R1"] = 0.012 },
            ColorWiresByVoltage: true,
            ComponentPowersW: new Dictionary<string, double>(StringComparer.OrdinalIgnoreCase) { ["R1"] = 0.5 },
            OverstressedComponents: new HashSet<string>(StringComparer.OrdinalIgnoreCase) { "R1" });

        string svg = SchematicCompiler.ExportSvg(doc, overlay);
        Assert.Contains(SchematicCompiler.VoltageToColorHex(12.0), svg, StringComparison.OrdinalIgnoreCase);
        Assert.Contains(SchematicCompiler.VoltageToColorHex(-5.0), svg, StringComparison.OrdinalIgnoreCase);
        Assert.Contains("class=\"spice-wire-flow\"", svg, StringComparison.Ordinal);
        Assert.Contains("data-voltage=\"12\"", svg, StringComparison.Ordinal);
        Assert.Contains("data-net=\"out\"", svg, StringComparison.Ordinal);
        Assert.Contains("class=\"spice-thermal-halo\"", svg, StringComparison.Ordinal);
        Assert.Contains("data-overstressed=\"true\"", svg, StringComparison.Ordinal);
        Assert.Contains("class=\"spice-bypass-jumper\"", svg, StringComparison.Ordinal);
        Assert.Contains("SHORT", svg, StringComparison.Ordinal);

        // 3. Verify live HTTP /api/schematic/simulate returns power_soa + net_currents + voltage-colored SVG
        //    and GET / serves the upgraded #schem-stage + #live-hud + cursor time-scrubber UI
        await using var server = new WorkbenchServer(port: 0);
        server.Start();
        using var http = new HttpClient { BaseAddress = new Uri(server.BaseUrl) };

        var simResp = await http.PostAsJsonAsync("/api/schematic/simulate", new
        {
            document = baseDoc,
            analysis = "op",
            showOp = true,
            colorWiresByVoltage = true
        });
        simResp.EnsureSuccessStatusCode();
        var simJson = await simResp.Content.ReadFromJsonAsync<JsonElement>();
        Assert.True(simJson.GetProperty("erc_ok").GetBoolean());
        Assert.True(simJson.TryGetProperty("power_soa", out var ps) && ps.ValueKind == JsonValueKind.Object);
        Assert.True(simJson.TryGetProperty("net_currents", out var nc) && nc.ValueKind == JsonValueKind.Object);
        string liveSvg = simJson.GetProperty("svg").GetString() ?? "";
        Assert.Contains("class=\"spice-wire-flow\"", liveSvg, StringComparison.Ordinal);
        Assert.Contains("data-voltage=", liveSvg, StringComparison.Ordinal);

        string html = await http.GetStringAsync("/");
        Assert.Contains("id=\"schem-stage\"", html, StringComparison.Ordinal);
        Assert.Contains("id=\"live-hud\"", html, StringComparison.Ordinal);
        Assert.Contains("id=\"hud-scale-mode\"", html, StringComparison.Ordinal);
        Assert.Contains("id=\"hud-toggle-flow\"", html, StringComparison.Ordinal);
        Assert.Contains("id=\"hud-toggle-heat\"", html, StringComparison.Ordinal);
        Assert.Contains("__scrubSchematicToWaveform", html, StringComparison.Ordinal);
    }
}
