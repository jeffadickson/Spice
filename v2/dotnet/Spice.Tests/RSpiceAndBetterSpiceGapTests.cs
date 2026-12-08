using System.Net;
using System.Net.Http.Json;
using System.Text;
using System.Text.Json;
using Spice.App;
using Spice.Ir;
using Spice.Schematic;
using Spice.Sdk;
using Xunit;

namespace Spice.Tests;

/// <summary>
/// End-to-end verification tests closing the remaining RSpice (PLAN-V2-007 M2c checkpoint/resume
/// and HDF5/Arrow binary waveform exports) and BetterSPICE (Altium .SchDoc &amp; Multisim XML
/// importers, shareable offline interactive HTML, live component quick-tweak sliders, direct
/// schematic .NOISE/.PZ/.STB analyses, and verification mutation auditing) gaps.
/// </summary>
public sealed class RSpiceAndBetterSpiceGapTests
{
    private static readonly JsonSerializerOptions JsonOpts = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        PropertyNameCaseInsensitive = true
    };

    // =========================================================================
    // Pillar 1: Native C++26 LiveSession Checkpoint / Resume via .NET C-API
    // =========================================================================

    [Fact]
    public void NativeLiveSession_CheckpointAndResume_MatchesUninterruptedTransientToMachinePrecision()
    {
        const string rlcDeck = """
            * RLC step for .NET C-API checkpoint/resume parity
            V1 in 0 PULSE(0 5 0 10u 10u 5m 10m)
            R1 in mid 50
            L1 mid out 2m
            C1 out 0 1u
            .end
            """;

        using var backend = new NativeCppBackend(enableAudits: false);
        const double dt = 20e-6;

        // Uninterrupted 0 -> 2 ms (100 steps)
        using var fullSess = backend.CreateLiveSession(rlcDeck, method: 1, startup: 0);
        var fullRes = fullSess.Step(dt, 100, "full_rlc");
        double vOutFull = fullRes.RealData!.SignalValues["v(out)"][^1];

        // Split run: 0 -> 1 ms (50 steps) -> SaveCheckpointJson -> fresh session -> LoadCheckpointJson -> 1 -> 2 ms
        using var part1 = backend.CreateLiveSession(rlcDeck, method: 1, startup: 0);
        part1.Step(dt, 50, "part1_rlc");
        string ckptJson = part1.SaveCheckpointJson();
        Assert.Contains("spice-v2.checkpoint.v1", ckptJson, StringComparison.Ordinal);

        using var part2 = backend.CreateLiveSession(rlcDeck, method: 1, startup: 0);
        part2.LoadCheckpointJson(ckptJson);
        var part2Res = part2.Step(dt, 50, "part2_rlc");
        double vOutResumed = part2Res.RealData!.SignalValues["v(out)"][^1];

        Assert.True(Math.Abs(vOutFull - vOutResumed) < 1e-11,
            $"Checkpoint resume drifted: uninterrupted={vOutFull:G17}, resumed={vOutResumed:G17}");

        // Fail-closed on corrupt checkpoint schema
        Assert.Throws<InvalidOperationException>(() => part2.LoadCheckpointJson("{\"schema\":\"corrupt\"}"));
    }

    // =========================================================================
    // Pillar 2: Managed HDF5 (.h5) & Apache Arrow IPC (.arrow) Waveform Round-Trips
    // =========================================================================

    [Fact]
    public async Task ScientificWaveformFormats_Hdf5AndArrow_RealAndComplexRoundTripsPreserveExactBitValues()
    {
        const string rcDeck = """
            * RC Low-Pass for HDF5 and Apache Arrow IPC round-trip
            V1 in 0 PULSE(0 5 0 1u 1u 5m 10m) AC 1
            R1 in out 1k
            C1 out 0 1u
            .end
            """;

        using var backend = new NativeCppBackend(enableAudits: false);

        // 1. Real transient dataset
        var tranRes = await backend.RunSpiceDeckAsync(
            "rc_tran_sci",
            rcDeck,
            AnalysisKind.Transient,
            new SpiceDeckExecutionOptions(NumericOptions: new Dictionary<string, double>
            {
                ["step_s"] = 50e-6,
                ["stop_s"] = 2e-3,
                ["method"] = 1.0
            }));
        Assert.Equal(RunTerminalStatus.Succeeded, tranRes.Status);
        var tranDs = WaveformDataset.FromManifest(tranRes, "ds_tran_sci");

        byte[] h5Tran = ScientificWaveformFormats.WriteHdf5Bytes(tranDs);
        Assert.True(h5Tran.Length > 64);
        Assert.Equal((byte)0x89, h5Tran[0]);
        Assert.Equal((byte)'H', h5Tran[1]);
        var h5Read = ScientificWaveformFormats.ReadHdf5Bytes(h5Tran);
        Assert.Equal("hdf5", h5Read.Format);
        Assert.False(h5Read.IsComplex);
        Assert.Equal(tranDs.Axis.Length, h5Read.Axis.Length);
        for (int i = 0; i < tranDs.Axis.Length; i++)
        {
            Assert.Equal(tranDs.Axis[i], h5Read.Axis[i]);
            Assert.Equal(tranDs.Series["v(out)"][i], h5Read.Columns["v(out)"][i]);
        }

        byte[] arrowTran = ScientificWaveformFormats.WriteArrowIpcBytes(tranDs);
        Assert.Equal("ARROW1", Encoding.ASCII.GetString(arrowTran, 0, 6));
        Assert.Equal("ARROW1", Encoding.ASCII.GetString(arrowTran, arrowTran.Length - 6, 6));
        var arrowRead = ScientificWaveformFormats.ReadArrowIpcBytes(arrowTran);
        Assert.Equal("arrow", arrowRead.Format);
        Assert.False(arrowRead.IsComplex);
        Assert.Equal(tranDs.Axis.Length, arrowRead.Axis.Length);
        for (int i = 0; i < tranDs.Axis.Length; i++)
        {
            Assert.Equal(tranDs.Axis[i], arrowRead.Axis[i]);
            Assert.Equal(tranDs.Series["v(out)"][i], arrowRead.Columns["v(out)"][i]);
        }

        // 2. Complex AC dataset (magnitude + re + im + unwrapped phase)
        var acRes = await backend.RunSpiceDeckAsync(
            "rc_ac_sci",
            rcDeck,
            AnalysisKind.Ac,
            new SpiceDeckExecutionOptions(NumericOptions: new Dictionary<string, double>
            {
                ["f_start_hz"] = 10.0,
                ["f_stop_hz"] = 100_000.0,
                ["points_per_decade"] = 10.0
            }));
        Assert.Equal(RunTerminalStatus.Succeeded, acRes.Status);
        var acDs = WaveformDataset.FromManifest(acRes, "ds_ac_sci");
        Assert.True(acDs.IsComplex);

        var h5Ac = ScientificWaveformFormats.ReadHdf5Bytes(ScientificWaveformFormats.WriteHdf5Bytes(acDs));
        Assert.True(h5Ac.IsComplex);
        Assert.NotNull(h5Ac.ComplexReal);
        Assert.NotNull(h5Ac.ComplexImag);
        Assert.NotNull(h5Ac.PhaseDeg);
        Assert.Equal(acDs.ComplexReal["v(out)"][^1], h5Ac.ComplexReal!["v(out)"][^1]);
        Assert.Equal(acDs.ComplexImag["v(out)"][^1], h5Ac.ComplexImag!["v(out)"][^1]);

        var arrowAc = ScientificWaveformFormats.ReadArrowIpcBytes(ScientificWaveformFormats.WriteArrowIpcBytes(acDs));
        Assert.True(arrowAc.IsComplex);
        Assert.NotNull(arrowAc.ComplexReal);
        Assert.NotNull(arrowAc.ComplexImag);
        Assert.NotNull(arrowAc.PhaseDeg);
        Assert.Equal(acDs.ComplexReal["v(out)"][^1], arrowAc.ComplexReal!["v(out)"][^1]);
        Assert.Equal(acDs.ComplexImag["v(out)"][^1], arrowAc.ComplexImag!["v(out)"][^1]);
        Assert.Equal(acDs.PhaseDeg["v(out)"][^1], arrowAc.PhaseDeg!["v(out)"][^1]);
    }

    // =========================================================================
    // Pillar 3: Altium .SchDoc ASCII & NI Multisim XML Importers + Shareable HTML
    // =========================================================================

    [Fact]
    public async Task ExternalImporters_AltiumSchDocAndMultisimXml_ImportCompileAndSimulateAccurately()
    {
        // 1. Altium Designer ASCII .SchDoc 10V 1k/1k resistive divider -> V(out) == 5.0 V
        const string altiumSchDoc = """
            |RECORD=31|HEADER=Protel for Windows - Schematic Capture Ascii File Version 5.0
            |RECORD=1|LIBREFERENCE=VSource|LOCATION.X=100|LOCATION.Y=200|ORIENTATION=0
            |RECORD=34|OWNERINDEX=1|TEXT=V1
            |RECORD=41|OWNERINDEX=1|NAME=Value|TEXT=10V
            |RECORD=2|OWNERINDEX=1|DESIGNATOR=1|NAME=+|LOCATION.X=100|LOCATION.Y=220|PINLENGTH=10|PINCONGLOMERATE=1
            |RECORD=2|OWNERINDEX=1|DESIGNATOR=2|NAME=-|LOCATION.X=100|LOCATION.Y=180|PINLENGTH=10|PINCONGLOMERATE=3
            |RECORD=1|LIBREFERENCE=Res1|LOCATION.X=200|LOCATION.Y=230|ORIENTATION=0
            |RECORD=34|OWNERINDEX=6|TEXT=R1
            |RECORD=41|OWNERINDEX=6|NAME=Value|TEXT=1k
            |RECORD=2|OWNERINDEX=6|DESIGNATOR=1|LOCATION.X=180|LOCATION.Y=230|PINLENGTH=10|PINCONGLOMERATE=2
            |RECORD=2|OWNERINDEX=6|DESIGNATOR=2|LOCATION.X=220|LOCATION.Y=230|PINLENGTH=10|PINCONGLOMERATE=0
            |RECORD=1|LIBREFERENCE=Res1|LOCATION.X=250|LOCATION.Y=200|ORIENTATION=0
            |RECORD=34|OWNERINDEX=11|TEXT=R2
            |RECORD=41|OWNERINDEX=11|NAME=Value|TEXT=1k
            |RECORD=2|OWNERINDEX=11|DESIGNATOR=1|LOCATION.X=250|LOCATION.Y=220|PINLENGTH=10|PINCONGLOMERATE=1
            |RECORD=2|OWNERINDEX=11|DESIGNATOR=2|LOCATION.X=250|LOCATION.Y=180|PINLENGTH=10|PINCONGLOMERATE=3
            |RECORD=27|LOCATIONCOUNT=2|X1=100|Y1=230|X2=170|Y2=230
            |RECORD=27|LOCATIONCOUNT=2|X1=230|Y1=230|X2=250|Y2=230
            |RECORD=27|LOCATIONCOUNT=2|X1=100|Y1=170|X2=250|Y2=170
            |RECORD=25|LOCATION.X=240|LOCATION.Y=230|TEXT=out
            |RECORD=17|LOCATION.X=100|LOCATION.Y=170|TEXT=GND
            |RECORD=4|LOCATION.X=100|LOCATION.Y=260|TEXT=.op
            """;

        var altImport = ExternalSchematicImporters.ImportAuto("divider.SchDoc", altiumSchDoc);
        Assert.Equal("altium.schdoc", altImport.SourceFormat);
        Assert.Equal(3, altImport.MappedComponentCount);
        Assert.Equal(1, altImport.DirectiveCount);

        var altCompiled = SchematicCompiler.CompileToIr(altImport.Document);
        Assert.True(altCompiled.Succeeded, string.Join("; ", altCompiled.Diagnostics.Select(d => d.Message)));

        using var backend = new NativeCppBackend(enableAudits: false);
        var altOp = await backend.RunAsync(new SimulationRequestIr(
            "altium_divider",
            altCompiled.Circuit!,
            AnalysisKind.OperatingPoint));
        Assert.Equal(RunTerminalStatus.Succeeded, altOp.Status);
        Assert.InRange(altOp.RealData!.SignalValues["v(out)"][0], 4.999, 5.001);

        // 2. NI Multisim XML (.ms14) 12V 2k/1k divider -> V(out) == 4.0 V
        const string multisimXml = """
            <?xml version="1.0" encoding="utf-8"?>
            <MultisimSchematic Name="Divider12V">
              <Components>
                <Component RefDes="V1" Type="DC_POWER" Value="12V" X="100" Y="160">
                  <Pin Name="1" Net="in" />
                  <Pin Name="2" Net="GND" />
                </Component>
                <Component RefDes="R1" Type="RESISTOR" Value="2k" X="220" Y="120">
                  <Pin Name="1" Net="in" />
                  <Pin Name="2" Net="out" />
                </Component>
                <Component RefDes="R2" Type="RESISTOR" Value="1k" X="320" Y="180">
                  <Pin Name="1" Net="out" />
                  <Pin Name="2" Net="0" />
                </Component>
              </Components>
              <Directive Text=".op" X="40" Y="40" />
            </MultisimSchematic>
            """;

        var msImport = ExternalSchematicImporters.ImportAuto("divider.ms14", multisimXml);
        Assert.Equal("multisim.xml", msImport.SourceFormat);
        Assert.Equal(3, msImport.MappedComponentCount);
        var msCompiled = SchematicCompiler.CompileToIr(msImport.Document);
        Assert.True(msCompiled.Succeeded, string.Join("; ", msCompiled.Diagnostics.Select(d => d.Message)));

        var msOp = await backend.RunAsync(new SimulationRequestIr(
            "multisim_divider",
            msCompiled.Circuit!,
            AnalysisKind.OperatingPoint));
        Assert.Equal(RunTerminalStatus.Succeeded, msOp.Status);
        Assert.InRange(msOp.RealData!.SignalValues["v(out)"][0], 3.999, 4.001);
    }

    // =========================================================================
    // Pillar 4: Native C++26 .PZ + Workbench HTTP (.NOISE/.PZ/.STB, H5/Arrow, Share HTML, UI)
    // =========================================================================

    [Fact]
    public async Task WorkbenchHttp_SupportsHdf5ArrowExports_InteractiveShareHtml_AndNoisePzStbAnalyses()
    {
        // Verify native C++26 RunPoleZeroJson directly on 1k + 1uF RC low-pass -> pole at 159.155 Hz
        const string rcDeck = """
            * RC Low-Pass Pole-Zero test
            V1 in 0 DC 5 AC 1
            R1 in out 1k
            C1 out 0 1u
            .end
            """;
        using (var backend = new NativeCppBackend(enableAudits: false))
        {
            string pzJson = backend.RunPoleZeroJson(rcDeck, "out", "0", "V1");
            using var pzDoc = JsonDocument.Parse(pzJson);
            Assert.True(pzDoc.RootElement.GetProperty("stable").GetBoolean());
            var poles = pzDoc.RootElement.GetProperty("poles");
            Assert.True(poles.GetArrayLength() >= 1);
            double fPole = poles[0].GetProperty("freq_hz").GetDouble();
            Assert.InRange(fPole, 155.0, 163.0);
        }

        // Verify live WorkbenchServer HTTP endpoints
        await using var server = new WorkbenchServer(port: 0);
        server.Start();
        using var http = new HttpClient { BaseAddress = new Uri(server.BaseUrl) };

        // 1. UI HTML contains all Pillar 2, 3, 4 controls
        string uiHtml = await http.GetStringAsync("/");
        Assert.Contains("btn-schem-h5", uiHtml, StringComparison.Ordinal);
        Assert.Contains("btn-schem-arrow", uiHtml, StringComparison.Ordinal);
        Assert.Contains("btn-share-interactive-html", uiHtml, StringComparison.Ordinal);
        Assert.Contains("insp-tweak-slider", uiHtml, StringComparison.Ordinal);
        Assert.Contains(".schdoc", uiHtml, StringComparison.Ordinal);
        Assert.Contains(".ms14", uiHtml, StringComparison.Ordinal);
        Assert.Contains("value=\"noise\"", uiHtml, StringComparison.Ordinal);
        Assert.Contains("value=\"pz\"", uiHtml, StringComparison.Ordinal);
        Assert.Contains("value=\"stb\"", uiHtml, StringComparison.Ordinal);

        // Build a clean 3-part RC low-pass schematic document (V1 + R1 1k + C1 1uF)
        var starterDoc = new SchematicDocument(
            SchemaVersion: "2.1",
            Name: "rc_lowpass_test",
            RootSheet: new SchematicSheet(
                "root",
                "RC Low-Pass",
                [
                    new PlacedComponent("V1", "spice.vsrc", 100, 180, 0,
                        new Dictionary<string, double> { ["dc_volts"] = 5.0, ["ac_mag"] = 1.0 }, DisplayValue: "5V"),
                    new PlacedComponent("R1", "spice.resistor", 220, 140, 0,
                        new Dictionary<string, double> { ["ohms"] = 1000.0 }, DisplayValue: "1k"),
                    new PlacedComponent("C1", "spice.capacitor", 320, 180, 0,
                        new Dictionary<string, double> { ["farads"] = 1e-6 }, DisplayValue: "1u")
                ],
                [
                    new WireNet("in", [new PinRef("V1", "p"), new PinRef("R1", "p")], false),
                    new WireNet("out", [new PinRef("R1", "n"), new PinRef("C1", "p")], false),
                    new WireNet("0", [new PinRef("V1", "n"), new PinRef("C1", "n")], true)
                ],
                []));

        // 2. Schematic .NOISE analysis
        var noiseResp = await http.PostAsJsonAsync("/api/schematic/simulate", new { document = starterDoc, analysis = "noise" }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, noiseResp.StatusCode);
        using (var j = JsonDocument.Parse(await noiseResp.Content.ReadAsStringAsync()))
        {
            Assert.Equal("Succeeded", j.RootElement.GetProperty("status").GetString());
            string dsId = j.RootElement.GetProperty("dataset_id").GetString()!;

            // 3. Export that exact dataset as HDF5 (.h5) & Apache Arrow IPC (.arrow) over HTTP!
            var h5Resp = await http.PostAsJsonAsync("/api/waveform/export", new { datasetId = dsId, format = "hdf5" }, JsonOpts);
            Assert.Equal(HttpStatusCode.OK, h5Resp.StatusCode);
            var h5Table = ScientificWaveformFormats.ReadHdf5Bytes(await h5Resp.Content.ReadAsByteArrayAsync());
            Assert.True(h5Table.Axis.Length > 5);

            var arrowResp = await http.PostAsJsonAsync("/api/waveform/export", new { datasetId = dsId, format = "arrow" }, JsonOpts);
            Assert.Equal(HttpStatusCode.OK, arrowResp.StatusCode);
            var arrowTable = ScientificWaveformFormats.ReadArrowIpcBytes(await arrowResp.Content.ReadAsByteArrayAsync());
            Assert.True(arrowTable.Axis.Length > 5);
        }

        // 4. Schematic .PZ analysis
        var pzResp = await http.PostAsJsonAsync("/api/schematic/simulate", new { document = starterDoc, analysis = "pz" }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, pzResp.StatusCode);
        using (var j = JsonDocument.Parse(await pzResp.Content.ReadAsStringAsync()))
        {
            Assert.Equal("Succeeded", j.RootElement.GetProperty("status").GetString());
            var pzEl = j.RootElement.GetProperty("pz_result");
            Assert.True(pzEl.GetProperty("stable").GetBoolean());
            Assert.True(pzEl.GetProperty("poles").GetArrayLength() >= 1);
        }

        // 5. Schematic .STB analysis
        var stbResp = await http.PostAsJsonAsync("/api/schematic/simulate", new { document = starterDoc, analysis = "stb" }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, stbResp.StatusCode);
        using (var j = JsonDocument.Parse(await stbResp.Content.ReadAsStringAsync()))
        {
            Assert.Equal("Succeeded", j.RootElement.GetProperty("status").GetString());
            var stbEl = j.RootElement.GetProperty("stability_summary");
            Assert.True(stbEl.GetProperty("stable").GetBoolean());
        }

        // 6. Shareable Standalone Interactive HTML export
        var shareResp = await http.PostAsJsonAsync(
            "/api/schematic/export-interactive-html",
            new { document = starterDoc, analysis = "tran" },
            JsonOpts);
        Assert.Equal(HttpStatusCode.OK, shareResp.StatusCode);
        string shareHtml = await shareResp.Content.ReadAsStringAsync();
        Assert.Contains("Spice V2 Interactive Share", shareHtml, StringComparison.Ordinal);
        Assert.Contains("<svg", shareHtml, StringComparison.Ordinal);
        Assert.Contains("canvas id=\"wave-cv\"", shareHtml, StringComparison.Ordinal);
        Assert.DoesNotContain("https://cdn.", shareHtml, StringComparison.OrdinalIgnoreCase);
    }

    // =========================================================================
    // Pillar 5: Verification Mutation Suite (Proves 100% of Planted Bugs Caught)
    // =========================================================================

    [Fact]
    public async Task VerificationMutationSuite_CatchesAllSixPlantedCircuitAndModelBugs()
    {
        var baseline = new List<CuratedExampleEntry>
        {
            new("mut_div", "MutationTest", "Divider", "10V 1k/1k divider -> 5V",
                AnalysisKind.OperatingPoint, "* Divider\nV1 in 0 DC 10\nR1 in out 1k\nR2 out 0 1k\n.end",
                "v(out)", 4.9, 5.1),
            new("mut_diode", "MutationTest", "DiodeClamp", "Forward diode drop ~0.6-0.8V",
                AnalysisKind.OperatingPoint, "* Diode Clamp\nV1 in 0 DC 5\nR1 in out 1k\nD1 out 0 D1N4148\n.model D1N4148 D(IS=2.52n N=1.75)\n.end",
                "v(out)", 0.50, 0.85),
            new("mut_rc_tran", "MutationTest", "RcStep", "RC step at t=1tau -> 5*(1-1/e)=3.16V",
                AnalysisKind.Transient, "* RC Step\nV1 in 0 PULSE(0 5 0 1u 1u 5m 10m)\nR1 in out 1k\nC1 out 0 1u\n.end",
                "v(out)", 2.95, 3.35, StepS: 20e-6, StopS: 1e-3, CheckLiveEquivalence: true),
            new("mut_opamp", "MutationTest", "OpAmpGain", "Non-inverting gain=3 -> 3V",
                AnalysisKind.OperatingPoint, "* OpAmp Gain\nV1 in 0 DC 1\nE1 out 0 in fb 1e5\nRf out fb 2k\nRg fb 0 1k\n.end",
                "v(out)", 2.95, 3.05),
            new("mut_ac_lpf", "MutationTest", "AcLpf", "RC LPF 1k+1uF in 1kHz-10kHz stopband attenuated to ~0.157",
                AnalysisKind.Ac, "* AC LPF\nV1 in 0 DC 0 AC 1\nR1 in out 1k\nC1 out 0 1u\n.end",
                "v(out)", 0.12, 0.22, FreqStartHz: 1000.0, FreqStopHz: 10000.0),
            new("mut_curr", "MutationTest", "CurrentMirror", "2mA into 1k -> 2V",
                AnalysisKind.OperatingPoint, "* Current Source\nI1 0 out DC 2m\nR1 out 0 1k\n.end",
                "v(out)", 1.95, 2.05)
        };

        using var backend = new NativeCppBackend(enableAudits: false);

        // 1. Unmutated baseline must pass 6/6
        var baseSummary = await CircuitVerificationRunner.RunEntriesAsync(backend, baseline, checkLive: true, checkNgspice: false);
        Assert.Equal(6, baseSummary.PassedCircuits);
        Assert.Equal(0, baseSummary.FailedCircuits);

        // 2. Plant 6 realistic domain bugs (one per circuit)
        var mutants = new List<CuratedExampleEntry>
        {
            // Bug 1: 10x resistor value mistake (R1=10k instead of 1k)
            baseline[0] with { Id = "mut_div_bug", Netlist = baseline[0].Netlist.Replace("R1 in out 1k", "R1 in out 10k") },
            // Bug 2: Inverted diode polarity (anode/cathode swapped -> reverse-biased 5V!)
            baseline[1] with { Id = "mut_diode_bug", Netlist = baseline[1].Netlist.Replace("D1 out 0", "D1 0 out") },
            // Bug 3: 10x capacitor sizing error (C1=10u -> much slower rise!)
            baseline[2] with { Id = "mut_rc_bug", Netlist = baseline[2].Netlist.Replace("C1 out 0 1u", "C1 out 0 10u") },
            // Bug 4: Wrong feedback resistor (Rf=20k -> gain=21 instead of 3!)
            baseline[3] with { Id = "mut_opamp_bug", Netlist = baseline[3].Netlist.Replace("Rf out fb 2k", "Rf out fb 20k") },
            // Bug 5: Missing shunt capacitor (C1=1p -> no attenuation at 1kHz!)
            baseline[4] with { Id = "mut_ac_bug", Netlist = baseline[4].Netlist.Replace("C1 out 0 1u", "C1 out 0 1p") },
            // Bug 6: Flipped current source polarity (-2V instead of +2V!)
            baseline[5] with { Id = "mut_curr_bug", Netlist = baseline[5].Netlist.Replace("I1 0 out DC 2m", "I1 out 0 DC 2m") }
        };

        var mutSummary = await CircuitVerificationRunner.RunEntriesAsync(backend, mutants, checkLive: true, checkNgspice: false);
        Assert.Equal(0, mutSummary.PassedCircuits);
        Assert.Equal(6, mutSummary.FailedCircuits);
    }
}
