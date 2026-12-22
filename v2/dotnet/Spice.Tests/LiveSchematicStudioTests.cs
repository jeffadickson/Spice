using System.Globalization;
using System.Net;
using System.Net.Http.Json;
using System.Text.Json;
using System.Text.RegularExpressions;
using Spice.App;
using Spice.Ir;
using Spice.Schematic;
using Spice.Sdk;
using Xunit;

namespace Spice.Tests;

/// <summary>
/// End-to-end verification tests for the Live Lab Bench and Interactive Schematic Studio:
/// topological auto-layout, waveform-aware SPICE import (SIN/PULSE/S/X), photonic LED glow,
/// reactive energy gauges, FLIR thermal badges, and live time-machine checkpoint rewind/reset.
/// </summary>
public sealed class LiveSchematicStudioTests
{
    private static readonly JsonSerializerOptions JsonOpts = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        PropertyNameCaseInsensitive = true
    };

    [Fact]
    public async Task SchematicLayoutEngine_AutoLayoutAndWaveformImport_ParsesSinPulseAndRunsInNativeEngine()
    {
        const string rlcPulseNet = """
            * Underdamped RLC Pulse Tank
            V1 in 0 PULSE(0 5 0 1u 1u 1.5m 3m)
            R1 in mid 22
            L1 mid out 2.2m
            C1 out 0 1u
            .end
            """;

        var rlcDoc = SchematicExporter.ImportFromSpiceNetlist(rlcPulseNet, "rlc_pulse_import", autoLayout: true);
        var byId = rlcDoc.RootSheet.Components.ToDictionary(c => c.InstanceId, StringComparer.OrdinalIgnoreCase);

        // Verify PULSE waveform parameters survived import.
        Assert.Equal(0.0, byId["V1"].Parameters["pulse_v1"]);
        Assert.Equal(5.0, byId["V1"].Parameters["pulse_v2"]);
        Assert.Equal(1.5e-3, byId["V1"].Parameters["pulse_pw"]);
        Assert.Equal(3e-3, byId["V1"].Parameters["pulse_per"]);

        // Verify left-to-right BFS topological X ordering and smart ground orientation.
        Assert.True(byId["V1"].X < byId["R1"].X, $"Expected V1.X ({byId["V1"].X}) < R1.X ({byId["R1"].X})");
        Assert.True(byId["R1"].X < byId["L1"].X, $"Expected R1.X ({byId["R1"].X}) < L1.X ({byId["L1"].X})");
        Assert.True(byId["L1"].X < byId["C1"].X, $"Expected L1.X ({byId["L1"].X}) < C1.X ({byId["C1"].X})");
        Assert.Equal(90, byId["V1"].RotationDegrees);
        Assert.Equal(90, byId["C1"].RotationDegrees);
        Assert.Equal(0, byId["R1"].RotationDegrees);
        Assert.Equal(0, byId["L1"].RotationDegrees);

        // Verify grid snapping (20 px pitch).
        foreach (var c in rlcDoc.RootSheet.Components)
        {
            Assert.Equal(0.0, c.X % 20.0, precision: 6);
            Assert.Equal(0.0, c.Y % 20.0, precision: 6);
        }

        // Verify imported document compiles and simulates cleanly in native C++26 KLU backend.
        using var backend = new NativeCppBackend(enableAudits: false);
        string exported = SchematicCompiler.ExportSpiceNetlist(rlcDoc, AnalysisKind.Transient);
        Assert.Contains("PULSE(", exported, StringComparison.OrdinalIgnoreCase);
        var tranRes = await backend.RunSpiceDeckAsync(
            "rlc_import_tran",
            exported,
            AnalysisKind.Transient,
            new SpiceDeckExecutionOptions(NumericOptions: new Dictionary<string, double>
            {
                ["step_s"] = 20e-6,
                ["stop_s"] = 1e-3,
                ["method"] = 1.0
            }));
        Assert.Equal(RunTerminalStatus.Succeeded, tranRes.Status);
        Assert.True(tranRes.RealData!.SignalValues["v(out)"].Max() > 5.0,
            "Expected underdamped RLC overshoot > 5V.");

        // Verify SIN + diode bridge import.
        const string bridgeNet = """
            * 60 Hz Bridge Rectifier
            V1 ac_p ac_n SIN(0 12 60)
            D1 ac_p out D1N4148
            D2 ac_n out D1N4148
            D3 0 ac_p D1N4148
            D4 0 ac_n D1N4148
            C1 out 0 47u
            Rload out 0 470
            .MODEL D1N4148 D(IS=2.52n N=1.752)
            .end
            """;

        var bridgeDoc = SchematicExporter.ImportFromSpiceNetlist(bridgeNet, "bridge_sin", autoLayout: true);
        var bv1 = bridgeDoc.RootSheet.Components.First(c => c.InstanceId == "V1");
        Assert.Equal(0.0, bv1.Parameters["sin_offset"]);
        Assert.Equal(12.0, bv1.Parameters["sin_amp"]);
        Assert.Equal(60.0, bv1.Parameters["sin_freq_hz"]);
        Assert.Equal(7, bridgeDoc.RootSheet.Components.Count);

        string bridgeExported = SchematicCompiler.ExportSpiceNetlist(bridgeDoc, AnalysisKind.Transient);
        Assert.Contains("SIN(", bridgeExported, StringComparison.OrdinalIgnoreCase);
    }

    [Fact]
    public async Task SchematicCompiler_ExportSvg_EmitsLedPhotonicGlowEnergyGaugesAndThermalBadges()
    {
        static SchematicDocument BuildLedRlc(double vSupply) => new(
            SchemaVersion: "2.1",
            Name: "led_rlc_glow_test",
            RootSheet: new SchematicSheet(
                "root",
                "LED RLC Test",
                [
                    new PlacedComponent("V1", "spice.vsrc", 80, 180, 90,
                        new Dictionary<string, double> { ["dc_volts"] = vSupply }, DisplayValue: $"{vSupply}V"),
                    new PlacedComponent("R1", "spice.resistor", 200, 100, 0,
                        new Dictionary<string, double> { ["ohms"] = 150.0 }, DisplayValue: "150"),
                    new PlacedComponent("L1", "spice.inductor", 320, 100, 0,
                        new Dictionary<string, double> { ["henries"] = 2.2e-3 }, DisplayValue: "2.2m"),
                    new PlacedComponent("C1", "spice.capacitor", 420, 180, 90,
                        new Dictionary<string, double> { ["farads"] = 1e-6 }, DisplayValue: "1u"),
                    new PlacedComponent("D1", "spice.diode", 520, 180, 90,
                        new Dictionary<string, double> { ["is_amps"] = 1e-18, ["n_emission"] = 2.0 },
                        ModelName: "LED_RED", LibraryPartId: "foundation.diode.led_red")
                ],
                [
                    new WireNet("in", [new PinRef("V1", "p"), new PinRef("R1", "p")], false),
                    new WireNet("mid", [new PinRef("R1", "n"), new PinRef("L1", "p")], false),
                    new WireNet("out", [new PinRef("L1", "n"), new PinRef("C1", "p"), new PinRef("D1", "p")], false),
                    new WireNet("GND", [new PinRef("V1", "n"), new PinRef("C1", "n"), new PinRef("D1", "n")], true)
                ]));

        static double ExtractLedOpacity(string svg)
        {
            var m = Regex.Match(svg, @"<circle class=""spice-led-glow""[^>]*opacity=""([0-9.]+)""");
            Assert.True(m.Success, "Missing spice-led-glow circle in SVG.");
            return double.Parse(m.Groups[1].Value, CultureInfo.InvariantCulture);
        }

        using var backend = new NativeCppBackend(enableAudits: false);

        var fwdDoc = BuildLedRlc(5.0);
        string fwdNet = SchematicCompiler.ExportSpiceNetlist(fwdDoc, AnalysisKind.OperatingPoint);
        var fwdOp = await backend.RunSpiceDeckAsync("led_fwd", fwdNet, AnalysisKind.OperatingPoint);
        Assert.Equal(RunTerminalStatus.Succeeded, fwdOp.Status);
        var fwdOverlay = SchematicCompiler.BuildOperatingPointOverlay(fwdDoc, fwdOp, showOperatingPoint: true);
        // Supply branch current for series R-L-LED at DC (cap open) equals LED forward current.
        double iLedFwd = Math.Abs(fwdOverlay.BranchCurrents.GetValueOrDefault("V1", 0.0));
        var fwdOverlayWithLedI = fwdOverlay with
        {
            BranchCurrents = new Dictionary<string, double>(fwdOverlay.BranchCurrents) { ["D1"] = iLedFwd }
        };
        string fwdSvg = SchematicCompiler.ExportSvg(fwdDoc, fwdOverlayWithLedI);

        Assert.Contains("data-is-led=\"true\"", fwdSvg, StringComparison.Ordinal);
        Assert.Contains("data-led-color=\"#ff3b30\"", fwdSvg, StringComparison.Ordinal);
        Assert.Contains("data-reactive-kind=\"cap\"", fwdSvg, StringComparison.Ordinal);
        Assert.Contains("data-reactive-kind=\"ind\"", fwdSvg, StringComparison.Ordinal);
        Assert.Contains("spice-energy-gauge", fwdSvg, StringComparison.Ordinal);
        Assert.Contains("spice-thermal-badge", fwdSvg, StringComparison.Ordinal);
        Assert.Contains("25°C", fwdSvg, StringComparison.Ordinal);

        double opFwd = ExtractLedOpacity(fwdSvg);
        Assert.True(opFwd > 0.25, $"Expected bright forward LED glow opacity > 0.25, got {opFwd}");

        var revDoc = BuildLedRlc(-5.0);
        string revNet = SchematicCompiler.ExportSpiceNetlist(revDoc, AnalysisKind.OperatingPoint);
        var revOp = await backend.RunSpiceDeckAsync("led_rev", revNet, AnalysisKind.OperatingPoint);
        Assert.Equal(RunTerminalStatus.Succeeded, revOp.Status);
        var revOverlay = SchematicCompiler.BuildOperatingPointOverlay(revDoc, revOp, showOperatingPoint: true);
        string revSvg = SchematicCompiler.ExportSvg(revDoc, revOverlay);
        double opRev = ExtractLedOpacity(revSvg);
        Assert.True(opRev < opFwd, $"Expected reverse-biased LED glow ({opRev}) < forward glow ({opFwd}).");
        Assert.Equal(0.0, opRev);
    }

    [Fact]
    public async Task WorkbenchServer_LiveTimeMachine_SnapshotRewindHotSwapResetAndAutoLayout_EndToEnd()
    {
        await using var server = new WorkbenchServer(port: 0);
        server.Start();
        using var http = new HttpClient { BaseAddress = new Uri(server.BaseUrl) };

        // 1. UI HTML contains all new Live Lab Bench & Interactive Studio controls.
        string uiHtml = await http.GetStringAsync("/");
        foreach (string token in new[]
        {
            "live-deck-bar",
            "btn-live-step1",
            "btn-live-reset",
            "btn-live-snap",
            "btn-live-rewind",
            "btn-live-restore",
            "btn-live-ghost",
            "live-fg-src",
            "btn-live-glitch",
            "btn-auto-layout",
            "btn-schem-xy",
            "pinned-scopes-layer",
            "hud-pin-scope",
            "rlc_ring",
            "led_pwm",
            "bridge_rect",
            "sallen_key",
            "Open in Schematic"
        })
        {
            Assert.Contains(token, uiHtml, StringComparison.Ordinal);
        }

        // 2. Build RLC pulse schematic and start a live session.
        var rlcDoc = new SchematicDocument(
            SchemaVersion: "2.1",
            Name: "rlc_timemachine",
            RootSheet: new SchematicSheet(
                "root",
                "RLC Time Machine",
                [
                    new PlacedComponent("V1", "spice.vsrc", 80, 180, 90,
                        new Dictionary<string, double>
                        {
                            ["dc_volts"] = 0.0,
                            ["pulse_v1"] = 0.0,
                            ["pulse_v2"] = 5.0,
                            ["pulse_td"] = 0.0,
                            ["pulse_tr"] = 1e-6,
                            ["pulse_tf"] = 1e-6,
                            ["pulse_pw"] = 5e-3,
                            ["pulse_per"] = 10e-3
                        }),
                    new PlacedComponent("R1", "spice.resistor", 200, 100, 0,
                        new Dictionary<string, double> { ["ohms"] = 50.0 }),
                    new PlacedComponent("L1", "spice.inductor", 320, 100, 0,
                        new Dictionary<string, double> { ["henries"] = 2e-3 }),
                    new PlacedComponent("C1", "spice.capacitor", 420, 180, 90,
                        new Dictionary<string, double> { ["farads"] = 1e-6 })
                ],
                [
                    new WireNet("in", [new PinRef("V1", "p"), new PinRef("R1", "p")], false),
                    new WireNet("mid", [new PinRef("R1", "n"), new PinRef("L1", "p")], false),
                    new WireNet("out", [new PinRef("L1", "n"), new PinRef("C1", "p")], false),
                    new WireNet("GND", [new PinRef("V1", "n"), new PinRef("C1", "n")], true)
                ]));

        const double dt = 20e-6;
        var startResp = await http.PostAsJsonAsync("/api/live/start", new { document = rlcDoc }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, startResp.StatusCode);
        string sid;
        using (var sj = JsonDocument.Parse(await startResp.Content.ReadAsStringAsync()))
        {
            sid = sj.RootElement.GetProperty("session_id").GetString()!;
            Assert.True(sj.RootElement.TryGetProperty("live_telemetry", out _));
        }

        // Advance 25 steps and verify live_telemetry contains stored energy & component temp.
        var s1Resp = await http.PostAsJsonAsync("/api/live/step", new { sessionId = sid, dtS = dt, steps = 25, document = rlcDoc }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, s1Resp.StatusCode);
        using (var s1j = JsonDocument.Parse(await s1Resp.Content.ReadAsStringAsync()))
        {
            var tel = s1j.RootElement.GetProperty("live_telemetry");
            Assert.True(tel.GetProperty("total_stored_energy_j").GetDouble() > 0.0);
            Assert.True(tel.GetProperty("components").GetProperty("R1").GetProperty("temp_c").GetDouble() >= 25.0);
        }

        // Save snapshot at t = 0.5 ms.
        var saveResp = await http.PostAsJsonAsync("/api/live/checkpoint/save", new { sessionId = sid, label = "t05", document = rlcDoc }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, saveResp.StatusCode);
        string snapId;
        using (var svj = JsonDocument.Parse(await saveResp.Content.ReadAsStringAsync()))
        {
            snapId = svj.RootElement.GetProperty("snapshot_id").GetString()!;
            Assert.True(svj.RootElement.GetProperty("bytes").GetInt32() > 100);
        }

        // Continue 25 more steps -> record reference v(out) at t = 1.0 ms.
        double vOutRef;
        var s2Resp = await http.PostAsJsonAsync("/api/live/step", new { sessionId = sid, dtS = dt, steps = 25, document = rlcDoc }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, s2Resp.StatusCode);
        using (var s2j = JsonDocument.Parse(await s2Resp.Content.ReadAsStringAsync()))
        {
            vOutRef = s2j.RootElement.GetProperty("latest_signals").GetProperty("v(out)").GetDouble();
        }

        // Fail-closed 400 on corrupt checkpoint JSON.
        var badResp = await http.PostAsJsonAsync(
            "/api/live/checkpoint/load",
            new { sessionId = sid, checkpointJson = "{\"schema\":\"bad\"}" },
            JsonOpts);
        Assert.Equal(HttpStatusCode.BadRequest, badResp.StatusCode);

        // Hot-swap R1 to 500 ohms, then rewind + restoreDocument -> replay 25 steps -> verify < 1e-11 V exact parity!
        var editedComps = rlcDoc.RootSheet.Components
            .Select(c => c.InstanceId == "R1" ? c with { Parameters = new Dictionary<string, double> { ["ohms"] = 500.0 } } : c)
            .ToList();
        var editedDoc = rlcDoc with { RootSheet = rlcDoc.RootSheet with { Components = editedComps } };
        var editResp = await http.PostAsJsonAsync("/api/live/edit", new { sessionId = sid, document = editedDoc }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, editResp.StatusCode);

        var rewindResp = await http.PostAsJsonAsync(
            "/api/live/checkpoint/load",
            new { sessionId = sid, snapshotId = snapId, restoreDocument = true, document = editedDoc },
            JsonOpts);
        Assert.Equal(HttpStatusCode.OK, rewindResp.StatusCode);
        using (var rj = JsonDocument.Parse(await rewindResp.Content.ReadAsStringAsync()))
        {
            Assert.True(rj.RootElement.GetProperty("restored_time_s").GetDouble() > 0.0);
            Assert.Equal("rlc_timemachine", rj.RootElement.GetProperty("restored_document").GetProperty("name").GetString());
        }

        double vOutReplayed;
        var s3Resp = await http.PostAsJsonAsync("/api/live/step", new { sessionId = sid, dtS = dt, steps = 25, document = rlcDoc }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, s3Resp.StatusCode);
        using (var s3j = JsonDocument.Parse(await s3Resp.Content.ReadAsStringAsync()))
        {
            vOutReplayed = s3j.RootElement.GetProperty("latest_signals").GetProperty("v(out)").GetDouble();
        }
        Assert.True(Math.Abs(vOutRef - vOutReplayed) < 1e-11,
            $"Rewind + restore parity drifted: ref={vOutRef:G17}, replayed={vOutReplayed:G17}");

        // Reset session to t = 0 s.
        var resetResp = await http.PostAsJsonAsync("/api/live/reset", new { sessionId = sid, document = rlcDoc }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, resetResp.StatusCode);
        using (var rsj = JsonDocument.Parse(await resetResp.Content.ReadAsStringAsync()))
        {
            Assert.Equal(0.0, rsj.RootElement.GetProperty("current_time_s").GetDouble());
        }

        // Stop session cleanly.
        var stopResp = await http.PostAsJsonAsync("/api/live/stop", new { sessionId = sid }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, stopResp.StatusCode);

        // 3. Test /api/schematic/auto-layout on a curated example from CuratedExampleCatalog.
        var ex = CuratedExampleCatalog.Query(null, null).First();
        var alResp = await http.PostAsJsonAsync("/api/schematic/auto-layout", new { netlist = ex.Netlist, name = ex.Id }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, alResp.StatusCode);
        using (var alj = JsonDocument.Parse(await alResp.Content.ReadAsStringAsync()))
        {
            Assert.True(alj.RootElement.GetProperty("component_count").GetInt32() > 0);
            Assert.Contains("<svg", alj.RootElement.GetProperty("svg").GetString(), StringComparison.Ordinal);
        }
    }

    [Fact]
    public async Task InteractiveToggleSwitchPotentiometerAndLiveSpectrum_VerifiedInNativeCpp26Engine()
    {
        static SchematicDocument BuildTogglePotDoc(bool swClosed, double wiper) => new(
            SchemaVersion: "2.1",
            Name: "toggle_pot_live_test",
            RootSheet: new SchematicSheet(
                "root",
                "Interactive Switch + Potentiometer",
                [
                    new PlacedComponent("V1", "spice.vsrc", 80, 180, 90,
                        new Dictionary<string, double> { ["dc_volts"] = 10.0 }),
                    new PlacedComponent("SW1", "spice.toggle", 180, 100, 0,
                        new Dictionary<string, double> { ["closed"] = swClosed ? 1.0 : 0.0, ["ron_ohms"] = 1e-3, ["roff_ohms"] = 1e12 }),
                    new PlacedComponent("POT1", "spice.pot", 300, 100, 0,
                        new Dictionary<string, double> { ["ohms"] = 1000.0, ["wiper"] = wiper }),
                    new PlacedComponent("C1", "spice.capacitor", 420, 180, 90,
                        new Dictionary<string, double> { ["farads"] = 1e-6, ["ic_volts"] = 0.0 })
                ],
                [
                    new WireNet("vin", [new PinRef("V1", "p"), new PinRef("SW1", "p")], false),
                    new WireNet("sw_out", [new PinRef("SW1", "n"), new PinRef("POT1", "p")], false),
                    new WireNet("out", [new PinRef("POT1", "w"), new PinRef("C1", "p")], false),
                    new WireNet("GND", [new PinRef("V1", "n"), new PinRef("POT1", "n"), new PinRef("C1", "n")], true)
                ]));

        // 1. Verify SVG attributes & symbols for spice.toggle, spice.pot, and SOA smoke wisps.
        var docOn80 = BuildTogglePotDoc(swClosed: true, wiper: 0.80);
        string svgOn = SchematicCompiler.ExportSvg(docOn80);
        Assert.Contains("data-toggle-closed=\"true\"", svgOn, StringComparison.Ordinal);
        Assert.Contains("data-pot-wiper=\"0.8000\"", svgOn, StringComparison.Ordinal);
        Assert.Contains("spice-toggle-blade", svgOn, StringComparison.Ordinal);
        Assert.Contains("spice-pot-knob", svgOn, StringComparison.Ordinal);
        Assert.Contains("spice-smoke-group", svgOn, StringComparison.Ordinal);

        // 2. Verify live C++26 hot-swap toggling SW1 ON -> OFF and sweeping POT1 wiper 80% -> 20%!
        await using var server = new WorkbenchServer(port: 0);
        server.Start();
        using var http = new HttpClient { BaseAddress = new Uri(server.BaseUrl) };

        // Start live session with SW1 closed and POT1 at 80% -> steady v(out) approaches 8.0 V.
        var startResp = await http.PostAsJsonAsync("/api/live/start", new { document = docOn80 }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, startResp.StatusCode);
        string sid;
        using (var sj = JsonDocument.Parse(await startResp.Content.ReadAsStringAsync()))
        {
            sid = sj.RootElement.GetProperty("session_id").GetString()!;
        }

        double vOut80;
        var st1 = await http.PostAsJsonAsync("/api/live/step", new { sessionId = sid, dtS = 1e-4, steps = 40, document = docOn80 }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, st1.StatusCode);
        using (var j1 = JsonDocument.Parse(await st1.Content.ReadAsStringAsync()))
        {
            vOut80 = j1.RootElement.GetProperty("latest_signals").GetProperty("v(out)").GetDouble();
            // Aggregated telemetry should include SW1 and POT1.
            var comps = j1.RootElement.GetProperty("live_telemetry").GetProperty("components");
            Assert.True(comps.TryGetProperty("SW1", out _));
            Assert.True(comps.TryGetProperty("POT1", out _));
        }
        Assert.True(Math.Abs(vOut80 - 8.0) < 0.05, $"Expected v(out) ~ 8.0 V at 80% wiper, got {vOut80:F4} V");

        // Hot-swap POT1 wiper to 20% -> steady v(out) approaches 2.0 V.
        var docOn20 = BuildTogglePotDoc(swClosed: true, wiper: 0.20);
        var ed1 = await http.PostAsJsonAsync("/api/live/edit", new { sessionId = sid, document = docOn20 }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, ed1.StatusCode);
        double vOut20;
        var st2 = await http.PostAsJsonAsync("/api/live/step", new { sessionId = sid, dtS = 1e-4, steps = 40, document = docOn20 }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, st2.StatusCode);
        using (var j2 = JsonDocument.Parse(await st2.Content.ReadAsStringAsync()))
        {
            vOut20 = j2.RootElement.GetProperty("latest_signals").GetProperty("v(out)").GetDouble();
        }
        Assert.True(Math.Abs(vOut20 - 2.0) < 0.05, $"Expected v(out) ~ 2.0 V at 20% wiper, got {vOut20:F4} V");

        // Hot-swap SW1 OPEN -> capacitor discharges through lower leg of POT1 toward 0 V!
        var docOff = BuildTogglePotDoc(swClosed: false, wiper: 0.20);
        var ed2 = await http.PostAsJsonAsync("/api/live/edit", new { sessionId = sid, document = docOff }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, ed2.StatusCode);
        double vOutOff;
        var st3 = await http.PostAsJsonAsync("/api/live/step", new { sessionId = sid, dtS = 1e-4, steps = 40, document = docOff }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, st3.StatusCode);
        using (var j3 = JsonDocument.Parse(await st3.Content.ReadAsStringAsync()))
        {
            vOutOff = j3.RootElement.GetProperty("latest_signals").GetProperty("v(out)").GetDouble();
        }
        Assert.True(vOutOff < 0.05, $"Expected v(out) -> 0 V when SW1 OPEN, got {vOutOff:F4} V");

        await http.PostAsJsonAsync("/api/live/stop", new { sessionId = sid }, JsonOpts);

        // 3. Verify POST /api/live/spectrum on a 1 kHz sine + 10% 3rd-harmonic distortion signal.
        int n = 256;
        double fs = 32_000.0; // 32 kHz -> 1 kHz lands exactly on bin 8, 3 kHz on bin 24!
        double[] axis = new double[n];
        double[] values = new double[n];
        for (int i = 0; i < n; i++)
        {
            double t = i / fs;
            axis[i] = t;
            values[i] = 1.5 + 2.0 * Math.Sin(2.0 * Math.PI * 1000.0 * t) + 0.2 * Math.Sin(2.0 * Math.PI * 3000.0 * t);
        }
        var specResp = await http.PostAsJsonAsync("/api/live/spectrum", new { axis, values }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, specResp.StatusCode);
        using (var spj = JsonDocument.Parse(await specResp.Content.ReadAsStringAsync()))
        {
            double f0 = spj.RootElement.GetProperty("fundamental_hz").GetDouble();
            double thd = spj.RootElement.GetProperty("thd_pct").GetDouble();
            double dc = spj.RootElement.GetProperty("dc_offset_v").GetDouble();
            Assert.InRange(f0, 950.0, 1050.0);
            Assert.InRange(thd, 8.5, 11.5); // Exact theoretical THD = 0.2/2.0 = 10.0%
            Assert.InRange(dc, 1.4, 1.6);
        }

        // 4. Verify embedded HTML UI has Wave 2 DMM, Trigger Lock, Live FFT, Fault Lab, and interactive presets.
        string html = await http.GetStringAsync("/");
        Assert.Contains("id=\"dmm-hud\"", html, StringComparison.Ordinal);
        Assert.Contains("id=\"btn-live-trig\"", html, StringComparison.Ordinal);
        Assert.Contains("id=\"btn-live-fft\"", html, StringComparison.Ordinal);
        Assert.Contains("id=\"sel-live-fault\"", html, StringComparison.Ordinal);
        Assert.Contains("switch_dimmer", html, StringComparison.Ordinal);
        Assert.Contains("lc_tank_sw", html, StringComparison.Ordinal);
    }

    [Fact]
    public async Task Wave3MomentaryButtonParamSweepAndUiControls_VerifiedInNativeCpp26Engine()
    {
        static SchematicDocument BuildButtonDoc(bool pressed) => new(
            SchemaVersion: "2.1",
            Name: "button_live_test",
            RootSheet: new SchematicSheet(
                "root",
                "Momentary Button + RC Load",
                [
                    new PlacedComponent("V1", "spice.vsrc", 80, 180, 90,
                        new Dictionary<string, double> { ["dc_volts"] = 5.0 }),
                    new PlacedComponent("BTN1", "spice.button", 180, 100, 0,
                        new Dictionary<string, double> { ["pressed"] = pressed ? 1.0 : 0.0, ["ron_ohms"] = 1e-3, ["roff_ohms"] = 1e12 }),
                    new PlacedComponent("R1", "spice.resistor", 300, 180, 90,
                        new Dictionary<string, double> { ["ohms"] = 1000.0 }),
                    new PlacedComponent("C1", "spice.capacitor", 400, 180, 90,
                        new Dictionary<string, double> { ["farads"] = 1e-7, ["ic_volts"] = 0.0 })
                ],
                [
                    new WireNet("vin", [new PinRef("V1", "p"), new PinRef("BTN1", "p")], false),
                    new WireNet("out", [new PinRef("BTN1", "n"), new PinRef("R1", "p"), new PinRef("C1", "p")], false),
                    new WireNet("GND", [new PinRef("V1", "n"), new PinRef("R1", "n"), new PinRef("C1", "n")], true)
                ]));

        // 1. ERC + SVG rendering for spice.button (released vs pressed).
        var docOpen = BuildButtonDoc(pressed: false);
        var docHeld = BuildButtonDoc(pressed: true);
        Assert.True(SchematicCompiler.CompileToIr(docOpen).Succeeded);
        Assert.Contains("data-btn-pressed=\"false\"", SchematicCompiler.ExportSvg(docOpen), StringComparison.Ordinal);
        Assert.Contains("data-btn-pressed=\"true\"", SchematicCompiler.ExportSvg(docHeld), StringComparison.Ordinal);

        await using var server = new WorkbenchServer(port: 0);
        server.Start();
        using var http = new HttpClient { BaseAddress = new Uri(server.BaseUrl) };

        // 2. LiveSession hot-swap: open -> 0 V, held -> 5 V, released -> discharges back toward 0 V.
        var startResp = await http.PostAsJsonAsync("/api/live/start", new { document = docOpen }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, startResp.StatusCode);
        string sid;
        using (var sj = JsonDocument.Parse(await startResp.Content.ReadAsStringAsync()))
        {
            sid = sj.RootElement.GetProperty("session_id").GetString()!;
        }

        double vOpen;
        var s1 = await http.PostAsJsonAsync("/api/live/step", new { sessionId = sid, dtS = 2e-5, steps = 20, document = docOpen }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, s1.StatusCode);
        using (var j1 = JsonDocument.Parse(await s1.Content.ReadAsStringAsync()))
        {
            vOpen = j1.RootElement.GetProperty("latest_signals").GetProperty("v(out)").GetDouble();
            Assert.True(j1.RootElement.GetProperty("live_telemetry").GetProperty("components").TryGetProperty("BTN1", out _));
        }
        Assert.True(Math.Abs(vOpen) < 0.05, $"Expected v(out) ~ 0 V when BTN1 open, got {vOpen:F4} V");

        Assert.Equal(HttpStatusCode.OK, (await http.PostAsJsonAsync("/api/live/edit", new { sessionId = sid, document = docHeld }, JsonOpts)).StatusCode);
        double vHeld;
        var s2 = await http.PostAsJsonAsync("/api/live/step", new { sessionId = sid, dtS = 2e-5, steps = 20, document = docHeld }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, s2.StatusCode);
        using (var j2 = JsonDocument.Parse(await s2.Content.ReadAsStringAsync()))
        {
            vHeld = j2.RootElement.GetProperty("latest_signals").GetProperty("v(out)").GetDouble();
        }
        Assert.True(Math.Abs(vHeld - 5.0) < 0.05, $"Expected v(out) ~ 5 V when BTN1 held, got {vHeld:F4} V");

        Assert.Equal(HttpStatusCode.OK, (await http.PostAsJsonAsync("/api/live/edit", new { sessionId = sid, document = docOpen }, JsonOpts)).StatusCode);
        double vRel;
        var s3 = await http.PostAsJsonAsync("/api/live/step", new { sessionId = sid, dtS = 2e-5, steps = 40, document = docOpen }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, s3.StatusCode);
        using (var j3 = JsonDocument.Parse(await s3.Content.ReadAsStringAsync()))
        {
            vRel = j3.RootElement.GetProperty("latest_signals").GetProperty("v(out)").GetDouble();
        }
        Assert.True(vRel < 0.05, $"Expected v(out) -> 0 V after BTN1 released, got {vRel:F4} V");
        await http.PostAsJsonAsync("/api/live/stop", new { sessionId = sid }, JsonOpts);

        // 3. Real C++26 POST /api/schematic/param-sweep on RC low-pass filter (AC 5-point log sweep of R1).
        var rcDoc = new SchematicDocument(
            SchemaVersion: "2.1",
            Name: "rc_family_sweep",
            RootSheet: new SchematicSheet(
                "root",
                "RC Family Sweep",
                [
                    new PlacedComponent("V1", "spice.vsrc", 80, 180, 90,
                        new Dictionary<string, double> { ["dc_volts"] = 0.0, ["ac_mag"] = 1.0 }),
                    new PlacedComponent("R1", "spice.resistor", 200, 100, 0,
                        new Dictionary<string, double> { ["ohms"] = 1000.0 }),
                    new PlacedComponent("C1", "spice.capacitor", 320, 180, 90,
                        new Dictionary<string, double> { ["farads"] = 1e-6 })
                ],
                [
                    new WireNet("in", [new PinRef("V1", "p"), new PinRef("R1", "p")], false),
                    new WireNet("out", [new PinRef("R1", "n"), new PinRef("C1", "p")], false),
                    new WireNet("GND", [new PinRef("V1", "n"), new PinRef("C1", "n")], true)
                ]));

        var swpResp = await http.PostAsJsonAsync("/api/schematic/param-sweep", new
        {
            document = rcDoc,
            instanceId = "R1",
            parameter = "ohms",
            start = 100.0,
            stop = 10000.0,
            steps = 5,
            logScale = true,
            analysisMode = "ac",
            signal = "v(out)"
        }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, swpResp.StatusCode);
        using (var swj = JsonDocument.Parse(await swpResp.Content.ReadAsStringAsync()))
        {
            var curves = swj.RootElement.GetProperty("curves");
            Assert.Equal(5, curves.GetArrayLength());
            double prevFinal = double.PositiveInfinity;
            for (int i = 0; i < 5; i++)
            {
                double fv = curves[i].GetProperty("final_value").GetDouble();
                Assert.True(fv < prevFinal, $"Expected strictly decreasing |V(out)| at fmax as R1 rises: {fv} vs {prevFinal}");
                prevFinal = fv;
            }
        }

        // 4. Verify embedded UI includes all Wave 3 elements.
        string html = await http.GetStringAsync("/");
        foreach (string token in new[]
        {
            "spice.button",
            "button_rc_pulse",
            "buck_pot_lc",
            "/api/schematic/param-sweep",
            "btn-param-sweep",
            "param-sweep-bar",
            "btn-live-logic",
            "btn-live-csv",
            "btn-live-png",
            "live-tune-hud"
        })
        {
            Assert.Contains(token, html, StringComparison.Ordinal);
        }
    }

    [Fact]
    public async Task Wave4_SpdtSwitch_LiveBodeAnalyzer_AndUiHooks_ExecuteOnRealCpp26Engine()
    {
        await using var server = new WorkbenchServer(port: 0);
        server.Start();
        using var http = new HttpClient { BaseAddress = new Uri(server.BaseUrl), Timeout = TimeSpan.FromSeconds(30) };

        // 1. Interactive spice.spdt ERC, SVG, netlist, and real C++26 live hot-swap throw A vs throw B + SW1 telemetry.
        SchematicDocument BuildSpdtDoc(double throwVal) => new(
            SchemaVersion: "2.1",
            Name: "spdt_charge_pump_test",
            RootSheet: new SchematicSheet(
                "root",
                "SPDT Tank Test",
                [
                    new PlacedComponent("V1", "spice.vsrc", 80, 180, 90,
                        new Dictionary<string, double> { ["dc_volts"] = 9.0, ["ac_mag"] = 1.0 }),
                    new PlacedComponent("R1", "spice.resistor", 180, 100, 0,
                        new Dictionary<string, double> { ["ohms"] = 100.0 }),
                    new PlacedComponent("SW1", "spice.spdt", 300, 140, 0,
                        new Dictionary<string, double> { ["throw"] = throwVal, ["ron_ohms"] = 1e-3, ["roff_ohms"] = 1e12 }),
                    new PlacedComponent("C1", "spice.capacitor", 240, 220, 90,
                        new Dictionary<string, double> { ["farads"] = 22e-6, ["ic_volts"] = 0.0 }),
                    new PlacedComponent("R2", "spice.resistor", 420, 160, 0,
                        new Dictionary<string, double> { ["ohms"] = 220.0 }),
                    new PlacedComponent("D1", "spice.diode", 520, 220, 90,
                        new Dictionary<string, double> { ["is_amps"] = 1e-18, ["n_emission"] = 2.0 },
                        ModelName: "LED_RED",
                        LibraryPartId: "foundation.diode.led_red")
                ],
                [
                    new WireNet("vin", [new PinRef("V1", "p"), new PinRef("R1", "p")], false),
                    new WireNet("chg", [new PinRef("R1", "n"), new PinRef("SW1", "a")], false),
                    new WireNet("tank", [new PinRef("SW1", "c"), new PinRef("C1", "p")], false),
                    new WireNet("led_a", [new PinRef("SW1", "b"), new PinRef("R2", "p")], false),
                    new WireNet("led_d", [new PinRef("R2", "n"), new PinRef("D1", "p")], false),
                    new WireNet("GND", [new PinRef("V1", "n"), new PinRef("C1", "n"), new PinRef("D1", "n")], true)
                ]));

        var docA = BuildSpdtDoc(0.0);
        var docB = BuildSpdtDoc(1.0);
        Assert.True(SchematicCompiler.CompileToIr(docA).Succeeded);
        Assert.Contains("data-spdt-throw=\"a\"", SchematicCompiler.ExportSvg(docA), StringComparison.Ordinal);
        Assert.Contains("data-spdt-throw=\"b\"", SchematicCompiler.ExportSvg(docB), StringComparison.Ordinal);
        string netA = SchematicCompiler.ExportSpiceNetlist(docA, AnalysisKind.OperatingPoint);
        Assert.Contains("R__spdt_a_", netA, StringComparison.Ordinal);
        Assert.Contains("R__spdt_b_", netA, StringComparison.Ordinal);

        var startResp = await http.PostAsJsonAsync("/api/live/start", new { document = docA }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, startResp.StatusCode);
        string sid;
        using (var sj = JsonDocument.Parse(await startResp.Content.ReadAsStringAsync()))
        {
            sid = sj.RootElement.GetProperty("session_id").GetString()!;
        }

        double vTankA;
        var stA = await http.PostAsJsonAsync("/api/live/step", new { sessionId = sid, dtS = 1e-3, steps = 25, document = docA }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, stA.StatusCode);
        using (var jA = JsonDocument.Parse(await stA.Content.ReadAsStringAsync()))
        {
            vTankA = jA.RootElement.GetProperty("latest_signals").GetProperty("v(tank)").GetDouble();
            Assert.True(jA.RootElement.GetProperty("live_telemetry").GetProperty("components").TryGetProperty("SW1", out _));
        }
        Assert.True(vTankA > 8.5, $"Throw A should charge tank near 9V, got {vTankA}");

        Assert.Equal(HttpStatusCode.OK, (await http.PostAsJsonAsync("/api/live/edit", new { sessionId = sid, document = docB }, JsonOpts)).StatusCode);
        double vTankB;
        double vLedB;
        var stB = await http.PostAsJsonAsync("/api/live/step", new { sessionId = sid, dtS = 5e-4, steps = 20, document = docB }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, stB.StatusCode);
        using (var jB = JsonDocument.Parse(await stB.Content.ReadAsStringAsync()))
        {
            var sigs = jB.RootElement.GetProperty("latest_signals");
            vTankB = sigs.GetProperty("v(tank)").GetDouble();
            vLedB = sigs.GetProperty("v(led_d)").GetDouble();
        }
        Assert.True(vTankB < vTankA - 1.0 && vLedB > 0.5, $"Throw B should discharge tank into LED: vTank={vTankB}, vLed={vLedB}");
        await http.PostAsJsonAsync("/api/live/stop", new { sessionId = sid }, JsonOpts);

        // 2. Real C++26 POST /api/schematic/bode-live on RLC resonant filter (f0 ~= 1591.5 Hz for 10mH/1uF).
        SchematicDocument BuildRlcDoc(double capF) => new(
            SchemaVersion: "2.1",
            Name: "rlc_bode_live_test",
            RootSheet: new SchematicSheet(
                "root",
                "RLC Bode Test",
                [
                    new PlacedComponent("V1", "spice.vsrc", 80, 180, 90,
                        new Dictionary<string, double> { ["dc_volts"] = 0.0, ["ac_mag"] = 1.0 }),
                    new PlacedComponent("R1", "spice.resistor", 180, 100, 0,
                        new Dictionary<string, double> { ["ohms"] = 25.0 }),
                    new PlacedComponent("L1", "spice.inductor", 300, 100, 0,
                        new Dictionary<string, double> { ["henries"] = 10e-3 }),
                    new PlacedComponent("C1", "spice.capacitor", 400, 180, 90,
                        new Dictionary<string, double> { ["farads"] = capF, ["ic_volts"] = 0.0 }),
                    new PlacedComponent("R2", "spice.resistor", 500, 180, 90,
                        new Dictionary<string, double> { ["ohms"] = 1000.0 })
                ],
                [
                    new WireNet("in", [new PinRef("V1", "p"), new PinRef("R1", "p")], false),
                    new WireNet("n1", [new PinRef("R1", "n"), new PinRef("L1", "p")], false),
                    new WireNet("out", [new PinRef("L1", "n"), new PinRef("C1", "p"), new PinRef("R2", "p")], false),
                    new WireNet("GND", [new PinRef("V1", "n"), new PinRef("C1", "n"), new PinRef("R2", "n")], true)
                ]));

        var bResp1 = await http.PostAsJsonAsync("/api/schematic/bode-live", new
        {
            document = BuildRlcDoc(1e-6),
            signal = "v(out)",
            fStart = 100.0,
            fStop = 100000.0,
            pointsPerDec = 32
        }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, bResp1.StatusCode);
        double peakF1;
        using (var bj1 = JsonDocument.Parse(await bResp1.Content.ReadAsStringAsync()))
        {
            Assert.True(bj1.RootElement.GetProperty("ok").GetBoolean());
            Assert.True(bj1.RootElement.GetProperty("frequencies_hz").GetArrayLength() >= 40);
            Assert.True(bj1.RootElement.GetProperty("mag_db").GetArrayLength() >= 40);
            Assert.True(bj1.RootElement.GetProperty("phase_deg").GetArrayLength() >= 40);
            var m1 = bj1.RootElement.GetProperty("metrics");
            peakF1 = m1.GetProperty("peak_freq_hz").GetDouble();
            double fc1 = m1.GetProperty("cutoff_3db_hz").GetDouble();
            Assert.InRange(peakF1, 1200.0, 2000.0);
            Assert.True(double.IsFinite(fc1) && fc1 > peakF1);
        }

        // Quadrupling C1 (1uF -> 4uF) must halve the resonant peak frequency (~796 Hz).
        var bResp2 = await http.PostAsJsonAsync("/api/schematic/bode-live", new
        {
            document = BuildRlcDoc(4e-6),
            signal = "v(out)",
            fStart = 100.0,
            fStop = 100000.0,
            pointsPerDec = 32
        }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, bResp2.StatusCode);
        using (var bj2 = JsonDocument.Parse(await bResp2.Content.ReadAsStringAsync()))
        {
            double peakF2 = bj2.RootElement.GetProperty("metrics").GetProperty("peak_freq_hz").GetDouble();
            Assert.InRange(peakF2, 550.0, 1000.0);
            Assert.True(peakF2 < peakF1 * 0.65, $"Expected 4x capacitance to shift resonance ~2x lower: {peakF2} vs {peakF1}");
        }

        // 3. Verify embedded UI includes all Wave 4 elements.
        string html = await http.GetStringAsync("/");
        foreach (string token in new[]
        {
            "spice.spdt",
            "spdt_charge_pump",
            "active_bode_rlc",
            "/api/schematic/bode-live",
            "btn-live-bode",
            "bode-kpi-bar",
            "btn-scope-cursors",
            "cursor-readout-bar",
            "btn-dmm-mode-i",
            "btn-dmm-mode-p"
        })
        {
            Assert.Contains(token, html, StringComparison.Ordinal);
        }
    }

    [Fact]
    public async Task Wave5_CurveTracer_Relay_SevenSeg_Waterfall_SigGen_ExecuteOnRealCpp26Engine()
    {
        await using var server = new WorkbenchServer(port: 0);
        server.Start();
        using var http = new HttpClient { BaseAddress = new Uri(server.BaseUrl), Timeout = TimeSpan.FromSeconds(45) };

        // 1. spice.relay ERC, SVG, netlist, and real C++26 live switching (coil off -> NC on; coil on -> NO on).
        SchematicDocument BuildRelayDoc(double swClosed) => new(
            SchemaVersion: "2.1",
            Name: "relay_driver_flyback_test",
            RootSheet: new SchematicSheet(
                "root",
                "Relay Driver Test",
                [
                    new PlacedComponent("V1", "spice.vsrc", 80, 180, 90,
                        new Dictionary<string, double> { ["dc_volts"] = 12.0 }),
                    new PlacedComponent("SW1", "spice.toggle", 180, 120, 0,
                        new Dictionary<string, double> { ["closed"] = swClosed, ["ron_ohms"] = 1e-3, ["roff_ohms"] = 1e12 }),
                    new PlacedComponent("D_fly", "spice.diode", 240, 200, 270,
                        new Dictionary<string, double> { ["is_amps"] = 2.52e-9, ["n_emission"] = 1.752 },
                        ModelName: "D1N4148",
                        LibraryPartId: "foundation.diode.1n4148"),
                    new PlacedComponent("K1", "spice.relay", 340, 160, 0,
                        new Dictionary<string, double> { ["v_pull"] = 5.0, ["coil_ohms"] = 250.0, ["coil_henries"] = 20e-3 }),
                    new PlacedComponent("R_no", "spice.resistor", 460, 100, 0,
                        new Dictionary<string, double> { ["ohms"] = 330.0 }),
                    new PlacedComponent("D_no", "spice.diode", 560, 140, 90,
                        new Dictionary<string, double> { ["is_amps"] = 1e-18, ["n_emission"] = 2.0 },
                        ModelName: "LED_RED",
                        LibraryPartId: "foundation.diode.led_red"),
                    new PlacedComponent("R_nc", "spice.resistor", 460, 220, 0,
                        new Dictionary<string, double> { ["ohms"] = 330.0 }),
                    new PlacedComponent("D_nc", "spice.diode", 560, 260, 90,
                        new Dictionary<string, double> { ["is_amps"] = 1e-18, ["n_emission"] = 2.0 },
                        ModelName: "LED_RED",
                        LibraryPartId: "foundation.diode.led_red")
                ],
                [
                    new WireNet("vcc", [new PinRef("V1", "p"), new PinRef("SW1", "p"), new PinRef("K1", "c")], false),
                    new WireNet("coil_hi", [new PinRef("SW1", "n"), new PinRef("K1", "cp"), new PinRef("D_fly", "n")], false),
                    new WireNet("no_out", [new PinRef("K1", "no"), new PinRef("R_no", "p")], false),
                    new WireNet("no_led", [new PinRef("R_no", "n"), new PinRef("D_no", "p")], false),
                    new WireNet("nc_out", [new PinRef("K1", "nc"), new PinRef("R_nc", "p")], false),
                    new WireNet("nc_led", [new PinRef("R_nc", "n"), new PinRef("D_nc", "p")], false),
                    new WireNet("GND", [new PinRef("V1", "n"), new PinRef("K1", "cn"), new PinRef("D_fly", "p"), new PinRef("D_no", "n"), new PinRef("D_nc", "n")], true)
                ]));

        var rlyOff = BuildRelayDoc(0.0);
        var rlyOn = BuildRelayDoc(1.0);
        Assert.True(SchematicCompiler.CompileToIr(rlyOff).Succeeded);
        string rlySvg = SchematicCompiler.ExportSvg(rlyOff);
        Assert.Contains("spice-relay-blade", rlySvg, StringComparison.Ordinal);
        Assert.Contains("spice-relay-coil-glow", rlySvg, StringComparison.Ordinal);
        string rlyNet = SchematicCompiler.ExportSpiceNetlist(rlyOff, AnalysisKind.Transient);
        Assert.Contains("R__rly_coil_", rlyNet, StringComparison.Ordinal);
        Assert.Contains("L__rly_coil_", rlyNet, StringComparison.Ordinal);
        Assert.Contains("S__rly_no_", rlyNet, StringComparison.Ordinal);
        Assert.Contains("S__rly_nc_", rlyNet, StringComparison.Ordinal);

        var rlyStart = await http.PostAsJsonAsync("/api/live/start", new { document = rlyOff }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, rlyStart.StatusCode);
        string rlySid;
        using (var sj = JsonDocument.Parse(await rlyStart.Content.ReadAsStringAsync()))
        {
            rlySid = sj.RootElement.GetProperty("session_id").GetString()!;
        }

        var stOff = await http.PostAsJsonAsync("/api/live/step", new { sessionId = rlySid, dtS = 5e-4, steps = 25, document = rlyOff }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, stOff.StatusCode);
        using (var jOff = JsonDocument.Parse(await stOff.Content.ReadAsStringAsync()))
        {
            var sigs = jOff.RootElement.GetProperty("latest_signals");
            var comps = jOff.RootElement.GetProperty("live_telemetry").GetProperty("components");
            Assert.False(comps.GetProperty("K1").GetProperty("energized").GetBoolean());
            Assert.True(comps.GetProperty("D_nc").GetProperty("current_a").GetDouble() > 1e-2, $"Expected NC LED conducting, got {comps.GetProperty("D_nc").GetProperty("current_a").GetDouble()}");
            Assert.True(comps.GetProperty("D_nc").GetProperty("led_luminance").GetDouble() > 0.5);
            Assert.True(comps.GetProperty("D_no").GetProperty("current_a").GetDouble() < 1e-6, $"Expected NO LED dark (~10nA leakage), got {comps.GetProperty("D_no").GetProperty("current_a").GetDouble()}");
            Assert.Equal(0.0, comps.GetProperty("D_no").GetProperty("led_luminance").GetDouble());
            Assert.True(sigs.GetProperty("v(nc_led)").GetDouble() > sigs.GetProperty("v(no_led)").GetDouble() + 0.3);
        }

        Assert.Equal(HttpStatusCode.OK, (await http.PostAsJsonAsync("/api/live/edit", new { sessionId = rlySid, document = rlyOn }, JsonOpts)).StatusCode);
        var stOn = await http.PostAsJsonAsync("/api/live/step", new { sessionId = rlySid, dtS = 5e-4, steps = 40, document = rlyOn }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, stOn.StatusCode);
        using (var jOn = JsonDocument.Parse(await stOn.Content.ReadAsStringAsync()))
        {
            var sigs = jOn.RootElement.GetProperty("latest_signals");
            var comps = jOn.RootElement.GetProperty("live_telemetry").GetProperty("components");
            Assert.True(comps.GetProperty("K1").GetProperty("energized").GetBoolean());
            Assert.True(comps.GetProperty("D_no").GetProperty("current_a").GetDouble() > 1e-2, $"Expected NO LED conducting, got {comps.GetProperty("D_no").GetProperty("current_a").GetDouble()}");
            Assert.True(comps.GetProperty("D_no").GetProperty("led_luminance").GetDouble() > 0.5);
            Assert.True(comps.GetProperty("D_nc").GetProperty("current_a").GetDouble() < 1e-6, $"Expected NC LED dark (~10nA leakage), got {comps.GetProperty("D_nc").GetProperty("current_a").GetDouble()}");
            Assert.Equal(0.0, comps.GetProperty("D_nc").GetProperty("led_luminance").GetDouble());
            Assert.True(sigs.GetProperty("v(no_led)").GetDouble() > sigs.GetProperty("v(nc_led)").GetDouble() + 0.3);
        }
        await http.PostAsJsonAsync("/api/live/stop", new { sessionId = rlySid }, JsonOpts);

        // 2. spice.sevenseg ERC, SVG, netlist, and real C++26 OP hex digit decode ("3").
        var sevenSegDoc = new SchematicDocument(
            SchemaVersion: "2.1",
            Name: "sevenseg_digit3_test",
            RootSheet: new SchematicSheet(
                "root",
                "7-Seg Digit 3 Test",
                [
                    new PlacedComponent("V1", "spice.vsrc", 80, 180, 90, new Dictionary<string, double> { ["dc_volts"] = 5.0 }),
                    new PlacedComponent("SWA", "spice.toggle", 200, 60, 0, new Dictionary<string, double> { ["closed"] = 1.0, ["ron_ohms"] = 1e-3, ["roff_ohms"] = 1e12 }),
                    new PlacedComponent("SWB", "spice.toggle", 200, 100, 0, new Dictionary<string, double> { ["closed"] = 1.0, ["ron_ohms"] = 1e-3, ["roff_ohms"] = 1e12 }),
                    new PlacedComponent("SWC", "spice.toggle", 200, 140, 0, new Dictionary<string, double> { ["closed"] = 1.0, ["ron_ohms"] = 1e-3, ["roff_ohms"] = 1e12 }),
                    new PlacedComponent("SWD", "spice.toggle", 200, 180, 0, new Dictionary<string, double> { ["closed"] = 1.0, ["ron_ohms"] = 1e-3, ["roff_ohms"] = 1e12 }),
                    new PlacedComponent("SWE", "spice.toggle", 200, 220, 0, new Dictionary<string, double> { ["closed"] = 0.0, ["ron_ohms"] = 1e-3, ["roff_ohms"] = 1e12 }),
                    new PlacedComponent("SWF", "spice.toggle", 200, 260, 0, new Dictionary<string, double> { ["closed"] = 0.0, ["ron_ohms"] = 1e-3, ["roff_ohms"] = 1e12 }),
                    new PlacedComponent("SWG", "spice.toggle", 200, 300, 0, new Dictionary<string, double> { ["closed"] = 1.0, ["ron_ohms"] = 1e-3, ["roff_ohms"] = 1e12 }),
                    new PlacedComponent("DISP1", "spice.sevenseg", 380, 180, 0, new Dictionary<string, double> { ["r_seg_ohms"] = 220.0 })
                ],
                [
                    new WireNet("vcc", [new PinRef("V1", "p"), new PinRef("SWA", "p"), new PinRef("SWB", "p"), new PinRef("SWC", "p"), new PinRef("SWD", "p"), new PinRef("SWE", "p"), new PinRef("SWF", "p"), new PinRef("SWG", "p")], false),
                    new WireNet("seg_a", [new PinRef("SWA", "n"), new PinRef("DISP1", "a")], false),
                    new WireNet("seg_b", [new PinRef("SWB", "n"), new PinRef("DISP1", "b")], false),
                    new WireNet("seg_c", [new PinRef("SWC", "n"), new PinRef("DISP1", "c")], false),
                    new WireNet("seg_d", [new PinRef("SWD", "n"), new PinRef("DISP1", "d")], false),
                    new WireNet("seg_e", [new PinRef("SWE", "n"), new PinRef("DISP1", "e")], false),
                    new WireNet("seg_f", [new PinRef("SWF", "n"), new PinRef("DISP1", "f")], false),
                    new WireNet("seg_g", [new PinRef("SWG", "n"), new PinRef("DISP1", "g")], false),
                    new WireNet("GND", [new PinRef("V1", "n"), new PinRef("DISP1", "com")], true)
                ]));

        Assert.True(SchematicCompiler.CompileToIr(sevenSegDoc).Succeeded);
        Assert.Contains("spice-7seg-seg", SchematicCompiler.ExportSvg(sevenSegDoc), StringComparison.Ordinal);
        string segNet = SchematicCompiler.ExportSpiceNetlist(sevenSegDoc, AnalysisKind.OperatingPoint);
        Assert.Contains("R__7s_a_", segNet, StringComparison.Ordinal);
        Assert.Contains("D__7s_a_", segNet, StringComparison.Ordinal);

        var segResp = await http.PostAsJsonAsync("/api/schematic/simulate", new { document = sevenSegDoc, analysis = "op" }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, segResp.StatusCode);
        using (var segJson = JsonDocument.Parse(await segResp.Content.ReadAsStringAsync()))
        {
            var disp = segJson.RootElement.GetProperty("live_telemetry").GetProperty("components").GetProperty("DISP1");
            Assert.Equal("3", disp.GetProperty("digit").GetString());
            var segs = disp.GetProperty("segments");
            Assert.True(segs.GetProperty("a").GetDouble() > 0.4);
            Assert.True(segs.GetProperty("g").GetDouble() > 0.4);
            Assert.True(segs.GetProperty("e").GetDouble() < 0.05);
            Assert.True(segs.GetProperty("f").GetDouble() < 0.05);
        }

        // 3. Real C++26 POST /api/schematic/curve-tracer (isolated BJT Q2N2222 and BSIM4 NMOS NCH65) + fixed AC param-sweep.
        var bjtDoc = new SchematicDocument(
            SchemaVersion: "2.1",
            Name: "ct_bjt_test",
            RootSheet: new SchematicSheet(
                "root",
                "BJT Curve Tracer",
                [
                    new PlacedComponent("Q1", "spice.bjt", 240, 160, 0,
                        new Dictionary<string, double> { ["area"] = 1.0 },
                        ModelName: "Q2N2222",
                        LibraryPartId: "foundation.bjt.2n2222")
                ],
                []));

        var ctBjtResp = await http.PostAsJsonAsync("/api/schematic/curve-tracer", new
        {
            document = bjtDoc,
            targetDeviceId = "Q1",
            useIsolatedBench = true,
            stepCount = 5
        }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, ctBjtResp.StatusCode);
        using (var ctBjt = JsonDocument.Parse(await ctBjtResp.Content.ReadAsStringAsync()))
        {
            Assert.True(ctBjt.RootElement.GetProperty("ok").GetBoolean());
            Assert.True(ctBjt.RootElement.GetProperty("axis").GetArrayLength() >= 20);
            var curves = ctBjt.RootElement.GetProperty("curves");
            Assert.Equal(5, curves.GetArrayLength());
            var v0 = curves[0].GetProperty("values");
            var v4 = curves[4].GetProperty("values");
            double icLow = v0[v0.GetArrayLength() - 1].GetDouble();
            double icHigh = v4[v4.GetArrayLength() - 1].GetDouble();
            Assert.True(icHigh > icLow, $"Expected higher Ib to produce higher Ic: {icHigh} vs {icLow}");
            var metrics = ctBjt.RootElement.GetProperty("metrics");
            Assert.True(metrics.GetProperty("max_current_a").GetDouble() > 1e-3);
            Assert.True(metrics.GetProperty("gm_or_beta_est").GetDouble() > 50.0);
        }

        var mosDoc = new SchematicDocument(
            SchemaVersion: "2.1",
            Name: "ct_mos_test",
            RootSheet: new SchematicSheet(
                "root",
                "MOS Curve Tracer",
                [
                    new PlacedComponent("M1", "spice.mosfet", 260, 180, 0,
                        new Dictionary<string, double> { ["w_m"] = 1e-6, ["l_m"] = 65e-9, ["level"] = 54, ["vth0_volts"] = 0.35 },
                        ModelName: "NCH65",
                        LibraryPartId: "foundation.mos.bsim4_nch65")
                ],
                []));

        var ctMosResp = await http.PostAsJsonAsync("/api/schematic/curve-tracer", new
        {
            document = mosDoc,
            targetDeviceId = "M1",
            useIsolatedBench = true,
            stepCount = 5
        }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, ctMosResp.StatusCode);
        using (var ctMos = JsonDocument.Parse(await ctMosResp.Content.ReadAsStringAsync()))
        {
            Assert.True(ctMos.RootElement.GetProperty("ok").GetBoolean());
            var curves = ctMos.RootElement.GetProperty("curves");
            Assert.Equal(5, curves.GetArrayLength());
            var m0 = curves[0].GetProperty("values");
            var m4 = curves[4].GetProperty("values");
            double idLow = m0[m0.GetArrayLength() - 1].GetDouble();
            double idHigh = m4[m4.GetArrayLength() - 1].GetDouble();
            Assert.True(idHigh > idLow, $"Expected higher Vgs to produce higher Id: {idHigh} vs {idLow}");
            Assert.True(ctMos.RootElement.GetProperty("metrics").GetProperty("max_current_a").GetDouble() > 1e-5);
        }

        var rcDoc = new SchematicDocument(
            SchemaVersion: "2.1",
            Name: "ac_param_sweep_test",
            RootSheet: new SchematicSheet(
                "root",
                "RC AC Sweep Test",
                [
                    new PlacedComponent("V1", "spice.vsrc", 80, 160, 90, new Dictionary<string, double> { ["dc_volts"] = 0.0, ["ac_mag"] = 1.0 }),
                    new PlacedComponent("R1", "spice.resistor", 220, 80, 0, new Dictionary<string, double> { ["ohms"] = 1000.0 }),
                    new PlacedComponent("C1", "spice.capacitor", 340, 160, 90, new Dictionary<string, double> { ["farads"] = 1e-6, ["ic_volts"] = 0.0 })
                ],
                [
                    new WireNet("in", [new PinRef("V1", "p"), new PinRef("R1", "p")], false),
                    new WireNet("out", [new PinRef("R1", "n"), new PinRef("C1", "p")], false),
                    new WireNet("GND", [new PinRef("V1", "n"), new PinRef("C1", "n")], true)
                ]));

        var swpResp = await http.PostAsJsonAsync("/api/schematic/param-sweep", new
        {
            document = rcDoc,
            instanceId = "R1",
            parameter = "ohms",
            start = 500.0,
            stop = 2000.0,
            steps = 3,
            logScale = true,
            analysisMode = "ac",
            signal = "v(out)"
        }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, swpResp.StatusCode);
        using (var swpJson = JsonDocument.Parse(await swpResp.Content.ReadAsStringAsync()))
        {
            Assert.Equal("ac", swpJson.RootElement.GetProperty("analysis_mode").GetString());
            var axis = swpJson.RootElement.GetProperty("axis");
            Assert.True(axis.GetArrayLength() > 5);
            Assert.True(axis[axis.GetArrayLength() - 1].GetDouble() > axis[0].GetDouble());
            Assert.Equal(3, swpJson.RootElement.GetProperty("curves").GetArrayLength());
        }

        // 4. Verify embedded UI contains all Wave 5 hooks.
        string html = await http.GetStringAsync("/");
        foreach (string token in new[]
        {
            "spice.relay",
            "spice.sevenseg",
            "relay_driver_flyback",
            "sevenseg_led_demo",
            "curve_tracer_mos",
            "/api/schematic/curve-tracer",
            "btn-curve-tracer",
            "curve-tracer-bar",
            "btn-live-waterfall",
            "btn-live-siggen",
            "siggen-panel",
            "btn-sg-sweep-toggle"
        })
        {
            Assert.Contains(token, html, StringComparison.Ordinal);
        }
    }

    [Fact]
    public async Task Wave6_Fuse_LogicGates_PoleZeroMap_And_MonteCarlo_ExecuteOnRealCpp26Engine()
    {
        await using var server = new WorkbenchServer(port: 0);
        server.Start();
        using var http = new HttpClient { BaseAddress = new Uri(server.BaseUrl), Timeout = TimeSpan.FromSeconds(45) };

        // 1. spice.fuse: intact carries current & trips > rating; blown opens circuit (~0 V).
        SchematicDocument BuildFuseDoc(double blown, double loadOhms) => new(
            SchemaVersion: "2.1",
            Name: "fuse_overcurrent_test",
            RootSheet: new SchematicSheet(
                "root",
                "Fuse Test",
                [
                    new PlacedComponent("V1", "spice.vsrc", 80, 160, 90, new Dictionary<string, double> { ["dc_volts"] = 12.0 }),
                    new PlacedComponent("F1", "spice.fuse", 200, 80, 0, new Dictionary<string, double> { ["i_rating_amps"] = 0.1, ["r_cold_ohms"] = 0.2, ["blown"] = blown }),
                    new PlacedComponent("R1", "spice.resistor", 320, 160, 90, new Dictionary<string, double> { ["ohms"] = loadOhms })
                ],
                [
                    new WireNet("vin", [new PinRef("V1", "p"), new PinRef("F1", "p")], false),
                    new WireNet("out", [new PinRef("F1", "n"), new PinRef("R1", "p")], false),
                    new WireNet("GND", [new PinRef("V1", "n"), new PinRef("R1", "n")], true)
                ]));

        var fuseOk = await http.PostAsJsonAsync("/api/schematic/simulate", new { document = BuildFuseDoc(0.0, 200.0), analysis = "op" }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, fuseOk.StatusCode);
        using (var fj = JsonDocument.Parse(await fuseOk.Content.ReadAsStringAsync()))
        {
            Assert.True(fj.RootElement.GetProperty("erc_ok").GetBoolean());
            double vOut = fj.RootElement.GetProperty("op_voltages").GetProperty("out").GetDouble();
            Assert.InRange(vOut, 11.8, 12.1);
            var fTel = fj.RootElement.GetProperty("live_telemetry").GetProperty("components").GetProperty("F1");
            Assert.False(fTel.GetProperty("blown").GetBoolean());
        }

        var fuseOver = await http.PostAsJsonAsync("/api/schematic/simulate", new { document = BuildFuseDoc(0.0, 40.0), analysis = "op" }, JsonOpts);
        using (var foj = JsonDocument.Parse(await fuseOver.Content.ReadAsStringAsync()))
        {
            Assert.True(foj.RootElement.GetProperty("live_telemetry").GetProperty("components").GetProperty("F1").GetProperty("blown").GetBoolean());
        }

        var fuseBlown = await http.PostAsJsonAsync("/api/schematic/simulate", new { document = BuildFuseDoc(1.0, 200.0), analysis = "op" }, JsonOpts);
        using (var fbj = JsonDocument.Parse(await fuseBlown.Content.ReadAsStringAsync()))
        {
            double vOut = fbj.RootElement.GetProperty("op_voltages").GetProperty("out").GetDouble();
            Assert.True(Math.Abs(vOut) < 0.01, $"Blown fuse should block current, got v(out)={vOut}");
        }

        // 2. spice.logic_in + spice.gate (AND/XOR/NOT) + spice.logic_probe truth verification on real C++26 engine.
        async Task<int> EvalGateAsync(int gType, int a, int b)
        {
            var doc = new SchematicDocument(
                SchemaVersion: "2.1",
                Name: "logic_gate_test",
                RootSheet: new SchematicSheet(
                    "root",
                    "Logic Gate Test",
                    [
                        new PlacedComponent("INA", "spice.logic_in", 80, 100, 0, new Dictionary<string, double> { ["state"] = a, ["v_high"] = 5.0 }),
                        new PlacedComponent("INB", "spice.logic_in", 80, 180, 0, new Dictionary<string, double> { ["state"] = b, ["v_high"] = 5.0 }),
                        new PlacedComponent("U1", "spice.gate", 240, 140, 0, new Dictionary<string, double> { ["gate_type"] = gType, ["vdd"] = 5.0, ["v_th"] = 2.5 }),
                        new PlacedComponent("P1", "spice.logic_probe", 380, 140, 0, new Dictionary<string, double> { ["v_th"] = 2.5, ["r_in_ohms"] = 1e7 }),
                        new PlacedComponent("Rref", "spice.resistor", 160, 240, 90, new Dictionary<string, double> { ["ohms"] = 1e7 })
                    ],
                    [
                        new WireNet("a", [new PinRef("INA", "out"), new PinRef("U1", "a"), new PinRef("Rref", "p")], false),
                        new WireNet("b", [new PinRef("INB", "out"), new PinRef("U1", "b")], false),
                        new WireNet("out", [new PinRef("U1", "y"), new PinRef("P1", "in")], false),
                        new WireNet("GND", [new PinRef("Rref", "n")], true)
                    ]));
            var resp = await http.PostAsJsonAsync("/api/schematic/simulate", new { document = doc, analysis = "op" }, JsonOpts);
            Assert.Equal(HttpStatusCode.OK, resp.StatusCode);
            using var j = JsonDocument.Parse(await resp.Content.ReadAsStringAsync());
            Assert.True(j.RootElement.GetProperty("erc_ok").GetBoolean());
            return j.RootElement.GetProperty("live_telemetry").GetProperty("components").GetProperty("P1").GetProperty("logic").GetInt32();
        }
        Assert.Equal(1, await EvalGateAsync(0, 1, 1)); // AND
        Assert.Equal(0, await EvalGateAsync(0, 1, 0));
        Assert.Equal(1, await EvalGateAsync(4, 1, 0)); // XOR
        Assert.Equal(0, await EvalGateAsync(4, 1, 1));
        Assert.Equal(0, await EvalGateAsync(6, 1, 0)); // NOT
        Assert.Equal(1, await EvalGateAsync(6, 0, 0));

        // 3. pz_rlc_stability .PZ pole-zero analysis returns LHP poles.
        var rlcDoc = new SchematicDocument(
            SchemaVersion: "2.1",
            Name: "pz_rlc_test",
            RootSheet: new SchematicSheet(
                "root",
                "PZ RLC Test",
                [
                    new PlacedComponent("V1", "spice.vsrc", 80, 160, 90, new Dictionary<string, double> { ["dc_volts"] = 0.0, ["ac_mag"] = 1.0 }),
                    new PlacedComponent("R1", "spice.resistor", 180, 80, 0, new Dictionary<string, double> { ["ohms"] = 100.0 }),
                    new PlacedComponent("L1", "spice.inductor", 300, 80, 0, new Dictionary<string, double> { ["henries"] = 1e-3 }),
                    new PlacedComponent("C1", "spice.capacitor", 400, 160, 90, new Dictionary<string, double> { ["farads"] = 1e-6 }),
                    new PlacedComponent("RL", "spice.resistor", 500, 160, 90, new Dictionary<string, double> { ["ohms"] = 1000.0 })
                ],
                [
                    new WireNet("in", [new PinRef("V1", "p"), new PinRef("R1", "p")], false),
                    new WireNet("mid", [new PinRef("R1", "n"), new PinRef("L1", "p")], false),
                    new WireNet("out", [new PinRef("L1", "n"), new PinRef("C1", "p"), new PinRef("RL", "p")], false),
                    new WireNet("GND", [new PinRef("V1", "n"), new PinRef("C1", "n"), new PinRef("RL", "n")], true)
                ]));
        var pzResp = await http.PostAsJsonAsync("/api/schematic/simulate", new { document = rlcDoc, analysis = "pz" }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, pzResp.StatusCode);
        using (var pzJ = JsonDocument.Parse(await pzResp.Content.ReadAsStringAsync()))
        {
            var pzr = pzJ.RootElement.GetProperty("pz_result");
            Assert.True(pzr.GetProperty("poles").GetArrayLength() >= 1);
            Assert.True(pzr.GetProperty("stable").GetBoolean());
        }

        // 4. POST /api/schematic/monte-carlo determinism, non-zero spread, 10-bin histogram, yield/Cp/Cpk.
        var divDoc = new SchematicDocument(
            SchemaVersion: "2.1",
            Name: "mc_divider_test",
            RootSheet: new SchematicSheet(
                "root",
                "MC Divider",
                [
                    new PlacedComponent("V1", "spice.vsrc", 80, 160, 90, new Dictionary<string, double> { ["dc_volts"] = 10.0 }),
                    new PlacedComponent("R1", "spice.resistor", 200, 80, 0, new Dictionary<string, double> { ["ohms"] = 1000.0 }),
                    new PlacedComponent("R2", "spice.resistor", 320, 160, 90, new Dictionary<string, double> { ["ohms"] = 1000.0 })
                ],
                [
                    new WireNet("vin", [new PinRef("V1", "p"), new PinRef("R1", "p")], false),
                    new WireNet("out", [new PinRef("R1", "n"), new PinRef("R2", "p")], false),
                    new WireNet("GND", [new PinRef("V1", "n"), new PinRef("R2", "n")], true)
                ]));
        var mc1 = await http.PostAsJsonAsync("/api/schematic/monte-carlo", new
        {
            document = divDoc, analysisMode = "op", signal = "v(out)", metric = "final",
            runs = 15, tolerancePct = 5.0, seed = 123, lowerSpec = 4.7, upperSpec = 5.3
        }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, mc1.StatusCode);
        double mean1, sd1;
        using (var mj1 = JsonDocument.Parse(await mc1.Content.ReadAsStringAsync()))
        {
            Assert.True(mj1.RootElement.GetProperty("ok").GetBoolean());
            Assert.Equal(15, mj1.RootElement.GetProperty("runs").GetInt32());
            Assert.Equal(10, mj1.RootElement.GetProperty("bins").GetArrayLength());
            mean1 = mj1.RootElement.GetProperty("mean").GetDouble();
            sd1 = mj1.RootElement.GetProperty("std_dev").GetDouble();
            Assert.InRange(mean1, 4.7, 5.3);
            Assert.True(sd1 > 0.01);
            var vals = mj1.RootElement.GetProperty("values");
            Assert.True(vals[vals.GetArrayLength() - 1].GetDouble() > 0.0);
            Assert.True(mj1.RootElement.GetProperty("yield_pct").GetDouble() >= 0.0);
            Assert.True(double.IsFinite(mj1.RootElement.GetProperty("cp").GetDouble()));
            Assert.True(double.IsFinite(mj1.RootElement.GetProperty("cpk").GetDouble()));
        }
        var mc2 = await http.PostAsJsonAsync("/api/schematic/monte-carlo", new
        {
            document = divDoc, analysisMode = "op", signal = "v(out)", metric = "final",
            runs = 15, tolerancePct = 5.0, seed = 123, lowerSpec = 4.7, upperSpec = 5.3
        }, JsonOpts);
        using (var mj2 = JsonDocument.Parse(await mc2.Content.ReadAsStringAsync()))
        {
            Assert.Equal(mean1, mj2.RootElement.GetProperty("mean").GetDouble(), 12);
            Assert.Equal(sd1, mj2.RootElement.GetProperty("std_dev").GetDouble(), 12);
        }

        // 5. Verify embedded UI includes all Wave 6 hooks.
        string html = await http.GetStringAsync("/");
        foreach (string token in new[]
        {
            "spice.fuse",
            "spice.logic_in",
            "spice.logic_probe",
            "spice.gate",
            "fuse_overcurrent_lab",
            "digital_logic_bench",
            "pz_rlc_stability",
            "drawPoleZeroMap",
            "drawNoiseHudOverlay",
            "btn-monte-carlo",
            "mc-studio-bar",
            "/api/schematic/monte-carlo"
        })
        {
            Assert.Contains(token, html, StringComparison.Ordinal);
        }
    }

    private static SchematicDocument BuildPiMatchingDoc() => new(
        SchemaVersion: "2.1",
        Name: "rf_pi_matching_50ohm",
        RootSheet: new SchematicSheet(
            "root", "50Ω Pi Matching / Low-Pass Network",
            [
                new PlacedComponent("P1", "spice.rf_port", 80, 140, 0, new Dictionary<string, double> { ["port_num"] = 1.0, ["z0_ohms"] = 50.0, ["dc_volts"] = 0.0, ["ac_mag"] = 1.0 }),
                new PlacedComponent("C1", "spice.capacitor", 180, 200, 90, new Dictionary<string, double> { ["farads"] = 31.831e-12 }),
                new PlacedComponent("L1", "spice.inductor", 280, 140, 0, new Dictionary<string, double> { ["henries"] = 159.155e-9 }),
                new PlacedComponent("C2", "spice.capacitor", 380, 200, 90, new Dictionary<string, double> { ["farads"] = 31.831e-12 }),
                new PlacedComponent("P2", "spice.rf_port", 480, 140, 180, new Dictionary<string, double> { ["port_num"] = 2.0, ["z0_ohms"] = 50.0, ["dc_volts"] = 0.0, ["ac_mag"] = 0.0 })
            ],
            [
                new WireNet("in", [new PinRef("P1", "p"), new PinRef("C1", "p"), new PinRef("L1", "p")], false),
                new WireNet("out", [new PinRef("L1", "n"), new PinRef("C2", "p"), new PinRef("P2", "p")], false),
                new WireNet("GND", [new PinRef("P1", "n"), new PinRef("C1", "n"), new PinRef("C2", "n"), new PinRef("P2", "n")], true)
            ]));

    private static SchematicDocument BuildStubNotchDoc() => new(
        SchemaVersion: "2.1",
        Name: "rf_tline_stub_filter",
        RootSheet: new SchematicSheet(
            "root", "Quarter-Wave Open T-Line Stub Notch",
            [
                new PlacedComponent("P1", "spice.rf_port", 80, 120, 0, new Dictionary<string, double> { ["port_num"] = 1.0, ["z0_ohms"] = 50.0, ["dc_volts"] = 0.0, ["ac_mag"] = 1.0 }),
                new PlacedComponent("Rthru", "spice.resistor", 200, 120, 0, new Dictionary<string, double> { ["ohms"] = 0.1 }),
                new PlacedComponent("T1", "spice.tline", 300, 220, 90, new Dictionary<string, double> { ["z0_ohms"] = 50.0, ["td_s"] = 250e-12 }),
                new PlacedComponent("Ropen", "spice.resistor", 400, 260, 90, new Dictionary<string, double> { ["ohms"] = 1e9 }),
                new PlacedComponent("P2", "spice.rf_port", 440, 120, 180, new Dictionary<string, double> { ["port_num"] = 2.0, ["z0_ohms"] = 50.0, ["dc_volts"] = 0.0, ["ac_mag"] = 0.0 })
            ],
            [
                new WireNet("in", [new PinRef("P1", "p"), new PinRef("Rthru", "p")], false),
                new WireNet("out", [new PinRef("Rthru", "n"), new PinRef("T1", "p1"), new PinRef("P2", "p")], false),
                new WireNet("stub_open", [new PinRef("T1", "p2"), new PinRef("Ropen", "p")], false),
                new WireNet("GND", [new PinRef("P1", "n"), new PinRef("T1", "n1"), new PinRef("T1", "n2"), new PinRef("Ropen", "n"), new PinRef("P2", "n")], true)
            ]));

    private static SchematicDocument BuildDiodeMixerHbDoc() => new(
        SchemaVersion: "2.1",
        Name: "rf_diode_mixer_hb",
        RootSheet: new SchematicSheet(
            "root", "Pumped Diode RF Mixer",
            [
                new PlacedComponent("Vlo", "spice.vsrc", 100, 160, 90, new Dictionary<string, double> { ["dc_volts"] = 0.4, ["ac_mag"] = 1.0, ["sin_offset"] = 0.4, ["sin_amp"] = 0.8, ["sin_freq_hz"] = 1e6 }),
                new PlacedComponent("R1", "spice.resistor", 220, 100, 0, new Dictionary<string, double> { ["ohms"] = 500.0 }),
                new PlacedComponent("C1", "spice.capacitor", 340, 160, 90, new Dictionary<string, double> { ["farads"] = 200e-12 }),
                new PlacedComponent("D1", "spice.diode", 440, 160, 90, new Dictionary<string, double> { ["is_amps"] = 1e-14, ["n_emission"] = 1.0, ["cjo_farads"] = 5e-12 })
            ],
            [
                new WireNet("in", [new PinRef("Vlo", "p"), new PinRef("R1", "p")], false),
                new WireNet("out", [new PinRef("R1", "n"), new PinRef("C1", "p"), new PinRef("D1", "p")], false),
                new WireNet("GND", [new PinRef("Vlo", "n"), new PinRef("C1", "n"), new PinRef("D1", "n")], true)
            ]));

    [Fact]
    public void Wave12_01_TlineAndRfPort_RegistryCompileSvgAndSpiceEmission()
    {
        var reg = DeviceRegistry.Default;
        Assert.True(reg.TryGet("spice.tline", out _));
        Assert.True(reg.TryGet("spice.rf_port", out _));

        var stub = BuildStubNotchDoc();
        var compiled = SchematicCompiler.CompileToIr(stub, reg);
        Assert.True(compiled.Succeeded);
        Assert.NotNull(compiled.Circuit);

        string svg = SchematicCompiler.ExportSvg(stub);
        Assert.Contains("TLINE", svg, StringComparison.Ordinal);
        Assert.Contains("P1", svg, StringComparison.Ordinal);
        Assert.Contains("P2", svg, StringComparison.Ordinal);

        string spice = SchematicCompiler.ExportSpiceNetlist(stub, AnalysisKind.OperatingPoint, registry: reg);
        Assert.Contains("T1 out 0 stub_open 0 Z0=50 TD=2.5", spice, StringComparison.OrdinalIgnoreCase);
        Assert.Contains("E-10", spice, StringComparison.OrdinalIgnoreCase);
        Assert.Contains("RP1_term", spice, StringComparison.OrdinalIgnoreCase);
        Assert.Contains("VP1_rfsrc", spice, StringComparison.OrdinalIgnoreCase);

        string spectre = SchematicExporter.ExportNetlist(
            stub,
            new SchematicExportOptions(Dialect: NetlistDialect.Spectre, Analysis: AnalysisKind.OperatingPoint),
            registry: reg);
        Assert.Contains("tline z0=50", spectre, StringComparison.OrdinalIgnoreCase);
        Assert.Contains("port num=1 r=50", spectre, StringComparison.OrdinalIgnoreCase);
    }

    [Fact]
    public void Wave12_02_NativeRunSpJson_PiNetwork_SatisfiesPassivityReciprocityAndTouchstone()
    {
        using var backend = new NativeCppBackend();
        const string deck = """
            pi_match_50
            C1 in 0 31.831p
            L1 in out 159.155n
            C2 out 0 31.831p
            .END
            """;
        string json = backend.RunSpJson(deck, "in:0:50,out:0:50", 1e6, 5e8, numPoints: 41, logSweep: true, z0Ohms: 50.0);
        using var doc = JsonDocument.Parse(json);
        var root = doc.RootElement;
        Assert.Equal(2, root.GetProperty("port_count").GetInt32());
        Assert.Equal(50.0, root.GetProperty("z0_ohms").GetDouble(), 6);
        Assert.Contains("# Hz S RI R 50", root.GetProperty("touchstone").GetString(), StringComparison.OrdinalIgnoreCase);

        var s11 = root.GetProperty("s11");
        var s21 = root.GetProperty("s21");
        var s12 = root.GetProperty("s12");
        Assert.Equal(41, s11.GetArrayLength());
        for (int i = 0; i < s11.GetArrayLength(); i++)
        {
            double m11 = s11[i].GetProperty("mag").GetDouble();
            double m21 = s21[i].GetProperty("mag").GetDouble();
            Assert.True(m11 * m11 + m21 * m21 <= 1.0 + 1e-6);
            double dRe = s12[i].GetProperty("re").GetDouble() - s21[i].GetProperty("re").GetDouble();
            double dIm = s12[i].GetProperty("im").GetDouble() - s21[i].GetProperty("im").GetDouble();
            Assert.True(Math.Sqrt(dRe * dRe + dIm * dIm) < 1e-6);
        }
        Assert.True(s21[0].GetProperty("mag").GetDouble() > 0.99);
    }

    [Fact]
    public void Wave12_03_NativeRunSpJson_QuarterWaveOpenStub_ShowsDeep1GHzNotch()
    {
        using var backend = new NativeCppBackend();
        const string deck = """
            qwave_stub
            Rthru in out 0.1
            T1 out 0 stub_open 0 Z0=50 TD=250p
            Ropen stub_open 0 1e9
            .END
            """;
        string json = backend.RunSpJson(deck, "in:0:50,out:0:50", 1e7, 1e9, numPoints: 100, logSweep: false, z0Ohms: 50.0);
        using var doc = JsonDocument.Parse(json);
        var s21 = doc.RootElement.GetProperty("s21");
        double passDb = s21[0].GetProperty("db").GetDouble();
        double notchDb = s21[s21.GetArrayLength() - 1].GetProperty("db").GetDouble();
        Assert.True(passDb > -0.5, $"Expected passband > -0.5 dB, got {passDb}");
        Assert.True(notchDb < -20.0, $"Expected 1 GHz notch < -20 dB, got {notchDb}");
    }

    [Fact]
    public void Wave12_04_NativeRunHbJson_PumpedDiodeMixer_ConvergesWithHarmonicsAndThd()
    {
        using var backend = new NativeCppBackend();
        const string deck = """
            diode_mixer_hb
            .MODEL D1 D(IS=1e-14 N=1 CJO=5p)
            Vlo in 0 DC 0.4 SIN(0.4 0.8 1Meg)
            R1 in out 500
            C1 out 0 200p
            D1 out 0 D1
            .END
            """;
        string json = backend.RunHbJson(deck, 1e6, harmonics: 7, outSignal: "v(out)");
        using var doc = JsonDocument.Parse(json);
        var root = doc.RootElement;
        Assert.True(root.GetProperty("converged").GetBoolean());
        Assert.True(root.GetProperty("thd_percent").GetDouble() > 0.1);
        var spec = root.GetProperty("spectrum");
        Assert.Equal(8, spec.GetArrayLength());
        Assert.True(spec[2].GetProperty("mag").GetDouble() > 1e-4);
        Assert.True(spec[3].GetProperty("mag").GetDouble() > 1e-4);
        Assert.Equal(15, root.GetProperty("waveform_v").GetArrayLength());
    }

    [Fact]
    public void Wave12_05_NativeVerifyModelPackJson_AcceptsValidAndRejectsTampered()
    {
        using var backend = new NativeCppBackend();
        string tmpDir = Path.Combine(Path.GetTempPath(), $"spice_w12_pack_{Guid.NewGuid():N}");
        Directory.CreateDirectory(Path.Combine(tmpDir, "models"));
        try
        {
            const string pubHex = "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";
            const string manifest = "{\"pack_id\":\"rf-pack\",\"version\":\"1.0.0\",\"signer_key_id\":\"k1\",\"files\":[{\"path\":\"models/rf.va\",\"sha256\":\"0153928ca1e66ae221d74072901df05f38fb0e1a0c497b455e6b52c5c4e072eb\"}]}";
            const string sigHex = "a79726487413062c40562bac8a02cdb9155e397a4af9e8ce12264f87406a2d8f2c7536a2a854e3b910c4fd1db47118d30a423fbe6e75b7b9246b1c4a9a357f08";
            File.WriteAllText(Path.Combine(tmpDir, "models", "rf.va"), "module rf_test(p,n); endmodule\n");
            File.WriteAllText(Path.Combine(tmpDir, "manifest.json"), manifest);
            File.WriteAllText(Path.Combine(tmpDir, "manifest.sig"), sigHex);

            var (okValid, okJson) = backend.VerifyModelPackJson(tmpDir, pubHex);
            Assert.True(okValid, okJson);
            using (var j = JsonDocument.Parse(okJson))
            {
                Assert.True(j.RootElement.GetProperty("valid").GetBoolean());
                Assert.Equal("rf-pack", j.RootElement.GetProperty("pack_id").GetString());
            }

            File.AppendAllText(Path.Combine(tmpDir, "models", "rf.va"), "// tampered\n");
            var (badValid, badJson) = backend.VerifyModelPackJson(tmpDir, pubHex);
            Assert.False(badValid);
            using (var j = JsonDocument.Parse(badJson))
            {
                Assert.False(j.RootElement.GetProperty("valid").GetBoolean());
            }
        }
        finally
        {
            if (Directory.Exists(tmpDir)) Directory.Delete(tmpDir, recursive: true);
        }
    }

    [Fact]
    public async Task Wave12_06_HttpRfVna_PiMatching_NoDoubleTerminationLoss()
    {
        await using var server = new WorkbenchServer(port: 0);
        server.Start();
        using var http = new HttpClient { BaseAddress = new Uri(server.BaseUrl), Timeout = TimeSpan.FromSeconds(30) };

        var resp = await http.PostAsJsonAsync("/api/schematic/rf-vna", new
        {
            document = BuildPiMatchingDoc(),
            fStartHz = 1e6,
            fStopHz = 1e9,
            numPoints = 51,
            logSweep = true,
            z0Ohms = 50.0
        }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, resp.StatusCode);
        using var j = JsonDocument.Parse(await resp.Content.ReadAsStringAsync());
        var root = j.RootElement;
        Assert.True(root.GetProperty("ok").GetBoolean());
        Assert.Equal(2, root.GetProperty("port_count").GetInt32());
        double lowFreqS21 = root.GetProperty("s21")[0].GetProperty("mag").GetDouble();
        Assert.True(lowFreqS21 > 0.98, $"Expected |S21(1 MHz)| > 0.98 (no double termination), got {lowFreqS21}");
        Assert.True(root.GetProperty("vswr").GetArrayLength() == 51);
        Assert.Contains("# Hz S RI R 50", root.GetProperty("touchstone").GetString(), StringComparison.OrdinalIgnoreCase);
    }

    [Fact]
    public async Task Wave12_07_HttpRfVna_QuarterWaveStub_Shows1GHzNotch()
    {
        await using var server = new WorkbenchServer(port: 0);
        server.Start();
        using var http = new HttpClient { BaseAddress = new Uri(server.BaseUrl), Timeout = TimeSpan.FromSeconds(30) };

        var resp = await http.PostAsJsonAsync("/api/schematic/rf-vna", new
        {
            document = BuildStubNotchDoc(),
            fStartHz = 1e7,
            fStopHz = 1e9,
            numPoints = 100,
            logSweep = false,
            z0Ohms = 50.0
        }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, resp.StatusCode);
        using var j = JsonDocument.Parse(await resp.Content.ReadAsStringAsync());
        var s21 = j.RootElement.GetProperty("s21");
        Assert.True(s21[0].GetProperty("db").GetDouble() > -0.5);
        Assert.True(s21[s21.GetArrayLength() - 1].GetProperty("db").GetDouble() < -20.0);
    }

    [Fact]
    public async Task Wave12_08_HttpHarmonicBalance_DiodeMixer_ReturnsSpectrumAndWaveform()
    {
        await using var server = new WorkbenchServer(port: 0);
        server.Start();
        using var http = new HttpClient { BaseAddress = new Uri(server.BaseUrl), Timeout = TimeSpan.FromSeconds(30) };

        var resp = await http.PostAsJsonAsync("/api/schematic/harmonic-balance", new
        {
            document = BuildDiodeMixerHbDoc(),
            harmonics = 7,
            outSignal = "v(out)"
        }, JsonOpts);
        Assert.Equal(HttpStatusCode.OK, resp.StatusCode);
        using var j = JsonDocument.Parse(await resp.Content.ReadAsStringAsync());
        var root = j.RootElement;
        Assert.True(root.GetProperty("ok").GetBoolean());
        Assert.True(root.GetProperty("converged").GetBoolean());
        Assert.True(root.GetProperty("thd_percent").GetDouble() > 0.1);
        Assert.Equal(8, root.GetProperty("spectrum").GetArrayLength());
        Assert.True(root.GetProperty("waveform_v").GetArrayLength() >= 15);
    }

    [Fact]
    public async Task Wave12_09_HttpRfVnaAndHb_MissingDocument_ReturnsBadRequest()
    {
        await using var server = new WorkbenchServer(port: 0);
        server.Start();
        using var http = new HttpClient { BaseAddress = new Uri(server.BaseUrl), Timeout = TimeSpan.FromSeconds(15) };

        var r1 = await http.PostAsJsonAsync("/api/schematic/rf-vna", new { }, JsonOpts);
        Assert.Equal(HttpStatusCode.BadRequest, r1.StatusCode);

        var r2 = await http.PostAsJsonAsync("/api/schematic/harmonic-balance", new { }, JsonOpts);
        Assert.Equal(HttpStatusCode.BadRequest, r2.StatusCode);

        var r3 = await http.PostAsJsonAsync("/api/model-pack/verify", new { }, JsonOpts);
        Assert.Equal(HttpStatusCode.BadRequest, r3.StatusCode);
    }

    [Fact]
    public async Task Wave12_10_WorkbenchUi_ContainsRfVnaSmithChartHbAndAllThreePresets()
    {
        await using var server = new WorkbenchServer(port: 0);
        server.Start();
        using var http = new HttpClient { BaseAddress = new Uri(server.BaseUrl), Timeout = TimeSpan.FromSeconds(15) };

        string html = await http.GetStringAsync("/");
        foreach (string token in new[]
        {
            "spice.tline",
            "spice.rf_port",
            "rf_pi_matching_50ohm",
            "rf_tline_stub_filter",
            "rf_diode_mixer_hb",
            "btn-rf-vna",
            "btn-hb-studio",
            "rf-vna-bar",
            "hb-studio-bar",
            "drawSmithChartSvg",
            "drawVnaBodeSvg",
            "drawHbSpectrumSvg",
            "/api/schematic/rf-vna",
            "/api/schematic/harmonic-balance"
        })
        {
            Assert.Contains(token, html, StringComparison.Ordinal);
        }
    }
}
