using System.Net;
using System.Net.Http.Json;
using System.Text.Json;
using Spice.App;
using Spice.Ir;
using Spice.Schematic;
using Spice.Sdk;
using Xunit;

namespace Spice.Tests;

public sealed class SchematicWiringAndGlossTests
{
    [Fact]
    public void AutoConnectComponentOnDrop_ConnectsTouchingPinsAndMergesNets()
    {
        var r1 = new PlacedComponent("R1", "spice.resistor", X: 160, Y: 120, RotationDegrees: 0,
            Parameters: new Dictionary<string, double> { ["ohms"] = 1000.0 });
        // R1.n is at (196, 120); placing R2 at X=240 puts R2.p at (204, 120) -> 8px separation (<= 14px touch tolerance)
        var r2 = new PlacedComponent("R2", "spice.resistor", X: 240, Y: 120, RotationDegrees: 0,
            Parameters: new Dictionary<string, double> { ["ohms"] = 1000.0 });
        var v1 = new PlacedComponent("V1", "spice.vsrc", X: 80, Y: 120, RotationDegrees: 0,
            Parameters: new Dictionary<string, double> { ["dc_volts"] = 10.0 });

        var sheet = new SchematicSheet(
            "root",
            "Touch Test",
            [v1, r1, r2],
            [
                new WireNet("in", [new PinRef("V1", "p"), new PinRef("R1", "p")]),
                new WireNet("GND", [new PinRef("V1", "n"), new PinRef("R2", "n")], IsGlobalGround: true)
            ]);
        var doc = new SchematicDocument("2.1", "touch_test", sheet);

        var res = SchematicWiringEngine.AutoConnectComponentOnDrop(doc, "root", "R2");
        Assert.Equal(2, res.PinsConnected);
        Assert.Contains(res.Actions, a => a.Kind == AutoConnectActionKind.PinToPinTouch);

        var midNet = res.UpdatedSheet.Nets.FirstOrDefault(n =>
            n.ConnectedPins.Any(p => p.InstanceId == "R1" && p.PinName == "n") &&
            n.ConnectedPins.Any(p => p.InstanceId == "R2" && p.PinName == "p"));
        Assert.NotNull(midNet);

        var compiled = SchematicCompiler.CompileToIr(doc with { RootSheet = res.UpdatedSheet });
        Assert.True(compiled.Succeeded, string.Join("; ", compiled.Diagnostics.Select(d => d.Message)));
    }

    [Fact]
    public async Task AutoConnectComponentOnDrop_SplitsWireInlineAndSimulatesLiveVoltageDivider()
    {
        // Initial circuit: vertical V1 (10V, rot=90 -> p at (80,124) exiting to Y=120 rail, n at (80,196) -> Y=200 GND rail)
        // wired across the top horizontal rail Y=120 to vertical R2 (1k, rot=90 -> p at (360,124), n at (360,196)).
        var v1 = new PlacedComponent("V1", "spice.vsrc", X: 80, Y: 160, RotationDegrees: 90,
            Parameters: new Dictionary<string, double> { ["dc_volts"] = 10.0 });
        var r2 = new PlacedComponent("R2", "spice.resistor", X: 360, Y: 160, RotationDegrees: 90,
            Parameters: new Dictionary<string, double> { ["ohms"] = 1000.0 });
        // Drop an unconnected horizontal 1k resistor R1 right on the top 'in' wire at (220, 120):
        // R1.p = (184, 120) and R1.n = (256, 120) both lie directly on the horizontal 'in' rail!
        var r1 = new PlacedComponent("R1", "spice.resistor", X: 220, Y: 120, RotationDegrees: 0,
            Parameters: new Dictionary<string, double> { ["ohms"] = 1000.0 });

        var sheet = new SchematicSheet(
            "root",
            "Inline Split Test",
            [v1, r2, r1],
            [
                new WireNet("in", [new PinRef("V1", "p"), new PinRef("R2", "p")]),
                new WireNet("GND", [new PinRef("V1", "n"), new PinRef("R2", "n")], IsGlobalGround: true)
            ]);
        var doc = new SchematicDocument("2.1", "inline_split_test", sheet);

        var res = SchematicWiringEngine.AutoConnectComponentOnDrop(doc, "root", "R1");
        Assert.Equal(1, res.WiresSplit);
        Assert.Equal(2, res.PinsConnected);
        Assert.Contains(res.Actions, a => a.Kind == AutoConnectActionKind.InlineWireSplit);

        var updatedDoc = doc with { RootSheet = res.UpdatedSheet };
        var compiled = SchematicCompiler.CompileToIr(updatedDoc);
        Assert.True(compiled.Succeeded, string.Join("; ", compiled.Diagnostics.Select(d => d.Message)));

        // Verify live C++20 simulation gives exact 5.0 V at the newly split midpoint net 'in_b'
        using var backend = new NativeCppBackend(enableAudits: true);
        var sim = await backend.RunAsync(new SimulationRequestIr(
            "inline_split_op",
            compiled.Circuit!,
            AnalysisKind.OperatingPoint));
        Assert.Equal(RunTerminalStatus.Succeeded, sim.Status);
        Assert.NotNull(sim.RealData);
        Assert.InRange(sim.RealData!.SignalValues["v(in_b)"][0], 4.999, 5.001);
    }

    [Fact]
    public void AutoConnectComponentOnDrop_PinOnWireTTapsExistingNet()
    {
        // Vertical V1 and R1 form top 'out' rail at Y=120 and bottom 'GND' rail at Y=200.
        var v1 = new PlacedComponent("V1", "spice.vsrc", X: 80, Y: 160, RotationDegrees: 90,
            Parameters: new Dictionary<string, double> { ["dc_volts"] = 5.0 });
        var r1 = new PlacedComponent("R1", "spice.resistor", X: 360, Y: 160, RotationDegrees: 90,
            Parameters: new Dictionary<string, double> { ["ohms"] = 1000.0 });
        // Drop vertical decoupling capacitor C1 at (220, 160, rot=90):
        // C1.p=(220,124) taps 'out' rail at Y=120 and C1.n=(220,196) taps 'GND' rail at Y=200!
        var c1 = new PlacedComponent("C1", "spice.capacitor", X: 220, Y: 160, RotationDegrees: 90,
            Parameters: new Dictionary<string, double> { ["farads"] = 1e-6 });

        var sheet = new SchematicSheet(
            "root",
            "T-Tap Test",
            [v1, r1, c1],
            [
                new WireNet("out", [new PinRef("V1", "p"), new PinRef("R1", "p")]),
                new WireNet("GND", [new PinRef("V1", "n"), new PinRef("R1", "n")], IsGlobalGround: true)
            ]);
        var doc = new SchematicDocument("2.1", "ttap_test", sheet);

        var res = SchematicWiringEngine.AutoConnectComponentOnDrop(doc, "root", "C1");
        Assert.Contains(res.Actions, a => a.Kind == AutoConnectActionKind.PinToWireTap && a.NetName == "out");
        Assert.Contains(res.Actions, a => a.Kind == AutoConnectActionKind.PinToWireTap && a.NetName == "GND");
        var outNet = res.UpdatedSheet.Nets.Single(n => n.NetName == "out");
        var gndNet = res.UpdatedSheet.Nets.Single(n => n.NetName == "GND");
        Assert.Contains(outNet.ConnectedPins, p => p.InstanceId == "C1" && p.PinName == "p");
        Assert.Contains(gndNet.ConnectedPins, p => p.InstanceId == "C1" && p.PinName == "n");
    }

    [Fact]
    public void AutoConnectSheet_SnapsGroundRolePortAndAlignedFloatingPins()
    {
        var lib = new ComponentLibraryStore();
        Assert.True(lib.TryGet("foundation.subckt.reg_7805", out var regPart) && regPart is not null);

        var vin = new PlacedComponent("V1", "spice.vsrc", X: 80, Y: 120, RotationDegrees: 0,
            Parameters: new Dictionary<string, double> { ["dc_volts"] = 12.0 });
        // 7805 pins: vin at (-40, 0) => (140, 120) [24px from V1.n? Wait V1.p is at (44,120), V1.n at (116,120)]
        // Put U1 at (180, 120): U1.vin at (140, 120) [24px aligned with V1.n=(116,120) -> AlignedProximityWire!],
        // U1.gnd at (180, 140) [role="ground" -> GroundRoleSnap!], U1.vout at (220, 120) [near SheetPort 'vout' at (230, 120) -> PortSnap!]
        var u1 = new PlacedComponent("U1", "spice.subckt", X: 180, Y: 120, RotationDegrees: 0,
            Parameters: new Dictionary<string, double>(),
            ModelName: "REG_7805",
            LibraryPartId: "foundation.subckt.reg_7805");

        var sheet = new SchematicSheet(
            "root",
            "Full Sheet AutoConnect",
            [vin, u1],
            [
                new WireNet("GND", [new PinRef("V1", "p")], IsGlobalGround: true)
            ],
            Ports: [new SheetPort("vout", 230, 120, "output")]);
        var doc = new SchematicDocument("2.1", "sheet_ac_test", sheet);

        var res = SchematicWiringEngine.AutoConnectSheet(doc, "root", lib);
        Assert.Contains(res.Actions, a => a.Kind == AutoConnectActionKind.GroundRoleSnap);
        Assert.Contains(res.Actions, a => a.Kind == AutoConnectActionKind.PortSnap && a.NetName == "vout");
        Assert.Contains(res.Actions, a => a.Kind == AutoConnectActionKind.AlignedProximityWire);
        Assert.True(res.PinsConnected >= 3);
    }

    [Fact]
    public void RouteAndGlossSheet_AvoidsInterveningComponentBodyObstacles()
    {
        // Route net 'sig' from V1.n at (116, 120) to Rload.p at (324, 120) with Rblock centered right at (220, 120)!
        var v1 = new PlacedComponent("V1", "spice.vsrc", X: 80, Y: 120, RotationDegrees: 0,
            Parameters: new Dictionary<string, double> { ["dc_volts"] = 5.0 });
        var rBlock = new PlacedComponent("Rblock", "spice.resistor", X: 220, Y: 120, RotationDegrees: 0,
            Parameters: new Dictionary<string, double> { ["ohms"] = 2000.0 });
        var rLoad = new PlacedComponent("Rload", "spice.resistor", X: 360, Y: 120, RotationDegrees: 0,
            Parameters: new Dictionary<string, double> { ["ohms"] = 1000.0 });

        var sheet = new SchematicSheet(
            "root",
            "Obstacle Avoidance",
            [v1, rBlock, rLoad],
            [
                new WireNet("sig", [new PinRef("V1", "n"), new PinRef("Rload", "p")]),
                new WireNet("GND", [new PinRef("V1", "p"), new PinRef("Rload", "n"), new PinRef("Rblock", "p"), new PinRef("Rblock", "n")], IsGlobalGround: true)
            ]);
        var doc = new SchematicDocument("2.1", "obstacle_test", sheet);

        var plan = SchematicWiringEngine.RouteAndGlossSheet(doc, sheet);
        Assert.Equal(0, plan.Metrics.ObstacleViolations);

        var sigNet = plan.Nets.Single(n => n.NetName == "sig");
        // Verify 'sig' actually detoured around Rblock's body (y != 120 on at least one segment)
        Assert.Contains(sigNet.Segments, s => Math.Abs(s.Y1 - 120.0) > 10.0 || Math.Abs(s.Y2 - 120.0) > 10.0);
    }

    [Fact]
    public void GlossNetSegments_RemovesSpursUnwindsUTurnsAndCollapsesStaircases()
    {
        // Craft noisy orthogonal route from pin (0, 0) to pin (100, 60) with:
        //   - split collinear runs
        //   - a dead-end backtrack spur (40,0)->(40,-40)
        //   - an unnecessary multi-step staircase (0,0)->(40,0)->(40,20)->(60,20)->(60,40)->(100,40)->(100,60)
        var raw = new List<WireSegment>
        {
            new(0, 0, 20, 0),
            new(20, 0, 40, 0),
            new(40, 0, 40, -40), // Dead-end spur!
            new(40, 0, 40, 20),
            new(40, 20, 60, 20),
            new(60, 20, 60, 40),
            new(60, 40, 100, 40),
            new(100, 40, 100, 60)
        };
        var pins = new List<(double X, double Y)> { (0, 0), (100, 60) };

        var glossed = SchematicWiringEngine.GlossNetSegments(raw, pins, obstacles: [], otherNetSegments: [], gridPitch: 20.0);

        // Must collapse cleanly to a single 1-bend L-route (2 segments total) with exact Manhattan length 160!
        Assert.Equal(2, glossed.Count);
        double totalLen = glossed.Sum(s => double.Hypot(s.X2 - s.X1, s.Y2 - s.Y1));
        Assert.InRange(totalLen, 159.9, 160.1);
        // Spur endpoint (40, -40) must be completely eliminated
        Assert.DoesNotContain(glossed, s => s.Y1 < -1 || s.Y2 < -1);
    }

    [Fact]
    public void RouteAndGlossSheet_DetectsTJunctionsCrossingBridgeHopsAndPersistsRoundTrip()
    {
        // Horizontal net 'net_h' from (80, 160) to (320, 160)
        // Vertical net 'net_v' from (200, 60) to (200, 260) -> crosses 'net_h' at (200, 160)
        // Plus a 3rd pin on 'net_h' to form a genuine T-junction
        var rLeft = new PlacedComponent("R1", "spice.resistor", X: 60, Y: 160, RotationDegrees: 0,
            Parameters: new Dictionary<string, double> { ["ohms"] = 1000.0 });
        var rRight = new PlacedComponent("R2", "spice.resistor", X: 340, Y: 160, RotationDegrees: 0,
            Parameters: new Dictionary<string, double> { ["ohms"] = 1000.0 });
        var rBranch = new PlacedComponent("R3", "spice.resistor", X: 260, Y: 240, RotationDegrees: 90,
            Parameters: new Dictionary<string, double> { ["ohms"] = 1000.0 });
        var rTop = new PlacedComponent("R4", "spice.resistor", X: 200, Y: 40, RotationDegrees: 90,
            Parameters: new Dictionary<string, double> { ["ohms"] = 1000.0 });
        var rBot = new PlacedComponent("R5", "spice.resistor", X: 200, Y: 280, RotationDegrees: 90,
            Parameters: new Dictionary<string, double> { ["ohms"] = 1000.0 });

        var sheet = new SchematicSheet(
            "root",
            "Crossings and Junctions",
            [rLeft, rRight, rBranch, rTop, rBot],
            [
                new WireNet("net_h", [new PinRef("R1", "n"), new PinRef("R2", "p"), new PinRef("R3", "p")]),
                new WireNet("net_v", [new PinRef("R4", "n"), new PinRef("R5", "p")]),
                new WireNet("GND", [new PinRef("R1", "p"), new PinRef("R2", "n"), new PinRef("R3", "n"), new PinRef("R4", "p"), new PinRef("R5", "n")], IsGlobalGround: true)
            ]);
        var doc = new SchematicDocument("2.1", "crossing_test", sheet);

        var gloss = SchematicWiringEngine.GlossDocument(doc, "root");
        Assert.True(gloss.RoutingPlan.Crossings.Count >= 1, "Expected at least one perpendicular wire crossing.");
        Assert.True(gloss.RoutingPlan.Metrics.JunctionCount >= 1, "Expected at least one genuine T-junction dot.");
        Assert.True(gloss.RoutingPlan.Metrics.SegmentsAfterGloss <= gloss.RoutingPlan.Metrics.SegmentsBeforeGloss);
        Assert.All(gloss.UpdatedDocument.RootSheet.Nets, n => Assert.NotNull(n.RoutedSegments));

        var svg = SchematicCompiler.ExportSvg(gloss.UpdatedDocument);
        Assert.Contains("spice-wire-hop", svg, StringComparison.Ordinal);
        Assert.Contains("spice-junction", svg, StringComparison.Ordinal);
        Assert.Contains("autoconnect-halo", svg, StringComparison.Ordinal);

        // Verify .spice.json persistence round-trip preserves RoutedSegments cleanly
        var json = SchematicCompiler.SerializeJson(gloss.UpdatedDocument);
        var loaded = SchematicCompiler.DeserializeJson(json, verifyChecksum: true);
        Assert.Equal(gloss.UpdatedDocument.RootSheet.Nets.Count, loaded.RootSheet.Nets.Count);
        Assert.All(loaded.RootSheet.Nets, n => Assert.NotNull(n.RoutedSegments));
    }

    [Fact]
    public async Task WorkbenchServer_AutoConnectAndGlossEndpoints_WorkEndToEnd()
    {
        var tmpDir = Path.Combine(Path.GetTempPath(), $"spice-wiring-srv-{Guid.NewGuid():N}");
        Directory.CreateDirectory(tmpDir);
        try
        {
            var store = new ComponentLibraryStore(Path.Combine(tmpDir, "lib.json"));
            await using var server = new WorkbenchServer(port: 0, library: store);
            server.Start();
            using var http = new HttpClient { BaseAddress = new Uri(server.BaseUrl) };

            // 1. UI HTML includes Auto-Connect & Gloss Wires controls and live halo
            var html = await http.GetStringAsync("/");
            Assert.Contains("id=\"btn-auto-connect\"", html, StringComparison.Ordinal);
            Assert.Contains("id=\"btn-gloss-wires\"", html, StringComparison.Ordinal);
            Assert.Contains("runAutoConnect", html, StringComparison.Ordinal);
            Assert.Contains("runGlossWires", html, StringComparison.Ordinal);

            // 2. Build a divider with R1 dropped inline on V1->R2 top wire and call POST /api/schematic/auto-connect
            var doc = new SchematicDocument(
                "2.1",
                "srv_wiring_test",
                new SchematicSheet(
                    "root",
                    "Server Wiring",
                    [
                        new PlacedComponent("V1", "spice.vsrc", 80, 160, 90, new Dictionary<string, double> { ["dc_volts"] = 10.0 }),
                        new PlacedComponent("R2", "spice.resistor", 360, 160, 90, new Dictionary<string, double> { ["ohms"] = 1000.0 }),
                        new PlacedComponent("R1", "spice.resistor", 220, 120, 0, new Dictionary<string, double> { ["ohms"] = 1000.0 })
                    ],
                    [
                        new WireNet("in", [new PinRef("V1", "p"), new PinRef("R2", "p")]),
                        new WireNet("GND", [new PinRef("V1", "n"), new PinRef("R2", "n")], IsGlobalGround: true)
                    ]));

            using var acResp = await http.PostAsJsonAsync("/api/schematic/auto-connect", new
            {
                document = doc,
                activeSheetId = "root",
                droppedInstanceId = "R1"
            });
            Assert.Equal(HttpStatusCode.OK, acResp.StatusCode);
            using var acJson = JsonDocument.Parse(await acResp.Content.ReadAsStringAsync());
            Assert.Equal(1, acJson.RootElement.GetProperty("wires_split").GetInt32());
            Assert.Equal(2, acJson.RootElement.GetProperty("pins_connected").GetInt32());
            Assert.Contains("autoconnect-halo", acJson.RootElement.GetProperty("svg").GetString(), StringComparison.Ordinal);

            var updatedDoc = acJson.RootElement.GetProperty("document").Deserialize<SchematicDocument>(
                new JsonSerializerOptions { PropertyNameCaseInsensitive = true })!;

            // 3. Call POST /api/schematic/gloss on the auto-connected document
            using var glResp = await http.PostAsJsonAsync("/api/schematic/gloss", new
            {
                document = updatedDoc,
                activeSheetId = "root"
            });
            Assert.Equal(HttpStatusCode.OK, glResp.StatusCode);
            using var glJson = JsonDocument.Parse(await glResp.Content.ReadAsStringAsync());
            var metrics = glJson.RootElement.GetProperty("metrics");
            Assert.Equal(0, metrics.GetProperty("obstacleViolations").GetInt32());
            Assert.True(metrics.GetProperty("segmentsAfterGloss").GetInt32() <= metrics.GetProperty("segmentsBeforeGloss").GetInt32());

            // 4. Fail-closed 400 on missing document
            using var badResp = await http.PostAsJsonAsync("/api/schematic/gloss", new { activeSheetId = "root" });
            Assert.Equal(HttpStatusCode.BadRequest, badResp.StatusCode);
        }
        finally
        {
            try { Directory.Delete(tmpDir, recursive: true); } catch { /* best-effort cleanup */ }
        }
    }

    [Fact]
    public void GlossNetSegments_SeededPropertyTrials_PreserveConnectivityAndAreIdempotent()
    {
        var rng = new Random(20261130);
        for (int trial = 0; trial < 30; trial++)
        {
            double x = 0.0, y = 0.0;
            var raw = new List<WireSegment>();
            var start = (x, y);

            // Generate a random orthogonal staircase/detour walk of 4..10 steps
            int steps = rng.Next(4, 11);
            for (int s = 0; s < steps; s++)
            {
                double nx = x, ny = y;
                if (s % 2 == 0)
                    nx += rng.Next(1, 5) * 20.0;
                else
                    ny += (rng.Next(0, 2) == 0 ? 1 : -1) * rng.Next(1, 4) * 20.0;

                // Occasionally split a straight segment into 2 collinear pieces
                if (rng.NextDouble() < 0.4)
                {
                    double mx = (x + nx) * 0.5;
                    double my = (y + ny) * 0.5;
                    raw.Add(new WireSegment(x, y, mx, my));
                    raw.Add(new WireSegment(mx, my, nx, ny));
                }
                else
                {
                    raw.Add(new WireSegment(x, y, nx, ny));
                }

                // Occasionally append a dead-end non-pin spur at the intermediate vertex
                if (rng.NextDouble() < 0.35)
                {
                    double sx = nx + (rng.Next(0, 2) == 0 ? 0.0 : 20.0);
                    double sy = ny + (sx == nx ? 20.0 : 0.0);
                    raw.Add(new WireSegment(nx, ny, sx, sy));
                }

                x = nx;
                y = ny;
            }
            var end = (x, y);
            var pins = new List<(double X, double Y)> { start, end };

            double rawLen = raw.Sum(s => double.Hypot(s.X2 - s.X1, s.Y2 - s.Y1));
            var gloss1 = SchematicWiringEngine.GlossNetSegments(raw, pins, obstacles: [], otherNetSegments: []);
            double len1 = gloss1.Sum(s => double.Hypot(s.X2 - s.X1, s.Y2 - s.Y1));

            // Property 1: Glossing never increases total wire length or segment count
            Assert.True(len1 <= rawLen + 1e-6, $"Trial {trial}: gloss length {len1} exceeded raw {rawLen}");
            Assert.True(gloss1.Count <= raw.Count, $"Trial {trial}: gloss segments {gloss1.Count} exceeded raw {raw.Count}");

            // Property 2: Glossing preserves electrical connectivity between start & end pins
            Assert.True(AreConnected(gloss1, start, end), $"Trial {trial}: gloss broke connectivity between {start} and {end}");

            // Property 3: Glossing is idempotent
            var gloss2 = SchematicWiringEngine.GlossNetSegments(gloss1, pins, obstacles: [], otherNetSegments: []);
            double len2 = gloss2.Sum(s => double.Hypot(s.X2 - s.X1, s.Y2 - s.Y1));
            Assert.Equal(gloss1.Count, gloss2.Count);
            Assert.InRange(len2, len1 - 1e-6, len1 + 1e-6);
        }
    }

    private static bool AreConnected(IReadOnlyList<WireSegment> segments, (double X, double Y) a, (double X, double Y) b)
    {
        static (long, long) Key((double X, double Y) p) => ((long)Math.Round(p.X * 10.0), (long)Math.Round(p.Y * 10.0));
        var startKey = Key(a);
        var goalKey = Key(b);
        if (startKey == goalKey) return true;

        var adj = new Dictionary<(long, long), List<(long, long)>>();
        foreach (var s in segments)
        {
            var k1 = Key((s.X1, s.Y1));
            var k2 = Key((s.X2, s.Y2));
            if (!adj.TryGetValue(k1, out var l1)) adj[k1] = l1 = [];
            if (!adj.TryGetValue(k2, out var l2)) adj[k2] = l2 = [];
            l1.Add(k2);
            l2.Add(k1);
        }

        var visited = new HashSet<(long, long)> { startKey };
        var q = new Queue<(long, long)>();
        q.Enqueue(startKey);
        while (q.Count > 0)
        {
            var cur = q.Dequeue();
            if (cur == goalKey) return true;
            if (!adj.TryGetValue(cur, out var nbrs)) continue;
            foreach (var nb in nbrs)
            {
                if (visited.Add(nb)) q.Enqueue(nb);
            }
        }
        return false;
    }
}
