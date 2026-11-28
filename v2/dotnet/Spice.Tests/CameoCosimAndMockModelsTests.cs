using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using Cameo.Cosim;
using Cameo.Cosim.Models;
using Cameo.Netlist;
using Cameo.Netlist.Scripting;
using Spice.Cameo;
using Spice.Sdk;
using Xunit;

namespace Spice.Tests;

public sealed class CameoCosimAndMockModelsTests
{
    private static string FindExamplesDir()
    {
        var dir = new DirectoryInfo(AppContext.BaseDirectory);
        while (dir is not null)
        {
            var candidate = Path.Combine(dir.FullName, "v2", "examples", "cosim");
            if (Directory.Exists(candidate)) return candidate;
            var direct = Path.Combine(dir.FullName, "examples", "cosim");
            if (Directory.Exists(direct)) return direct;
            dir = dir.Parent;
        }
        throw new DirectoryNotFoundException("Could not locate v2/examples/cosim directory from test base directory.");
    }

    [Fact]
    public void CameoCosim_HasZeroSpiceOrSharpTestBenchDependencies()
    {
        var referenced = typeof(CosimHub).Assembly.GetReferencedAssemblies()
            .Select(a => a.Name ?? "")
            .ToArray();

        Assert.Contains("Cameo.Netlist", referenced);
        Assert.DoesNotContain(referenced, n => n.StartsWith("Spice.", StringComparison.OrdinalIgnoreCase));
        Assert.DoesNotContain(referenced, n => n.StartsWith("SharpTestBench", StringComparison.OrdinalIgnoreCase));
        Assert.DoesNotContain(referenced, n => n.StartsWith("Cameo.Language", StringComparison.OrdinalIgnoreCase));
    }

    [Fact]
    public void DeclarativeSpicenetExample_ParsesFormatsHashesAndRoundTripsThroughVeloSimJson()
    {
        var path = Path.Combine(FindExamplesDir(), "dram_pdn_cosim.spicenet");
        var source = File.ReadAllText(path);

        var parsed = FlagshipNetlist.Parse(source);
        Assert.True(parsed.Succeeded, string.Join("; ", parsed.Diagnostics.Select(d => d.Message)));
        Assert.NotNull(parsed.Document);
        var doc = parsed.Document!;

        Assert.NotNull(doc.Mocks);
        Assert.Equal(2, doc.Mocks!.Count);

        var dram = doc.Mocks.Single(m => m.Name == "U_DRAM");
        Assert.Equal("cameo.dram.sdram", dram.KindId);
        Assert.Equal("sdram", dram.Protocol);
        Assert.Equal(4.0, dram.Parameters["banks"]);
        Assert.Equal(6, dram.Ports.Count);
        Assert.NotNull(dram.AnalogIo);
        Assert.Equal(1.8, dram.AnalogIo!.VHighVolts, 6);
        Assert.Equal(0.350, dram.AnalogIo.IActiveAmps, 6);

        // Canonical format + re-parse preserves exact electrical_sha256
        var formatted = FlagshipNetlist.Format(doc);
        var reparsed = FlagshipNetlist.Parse(formatted);
        Assert.True(reparsed.Succeeded, string.Join("; ", reparsed.Diagnostics.Select(d => d.Message)));
        Assert.Equal(doc.ElectricalSha256, reparsed.Document!.ElectricalSha256);

        // Mutating a mock parameter MUST change electrical_sha256
        var alteredSource = source.Replace("param banks = 4", "param banks = 8", StringComparison.Ordinal);
        var altered = FlagshipNetlist.Parse(alteredSource);
        Assert.True(altered.Succeeded);
        Assert.NotEqual(doc.ElectricalSha256, altered.Document!.ElectricalSha256);

        // VeloSim mixed-signal ingestion JSON round-trips Mocks + AnalogIo identically
        var json = VeloSimIngestion.ExportVeloSimNetlistJson(doc);
        var imported = VeloSimIngestion.ImportVeloSimNetlistJson(json);
        Assert.True(imported.Succeeded, string.Join("; ", imported.Diagnostics.Select(d => d.Message)));
        Assert.NotNull(imported.Document!.Mocks);
        Assert.Equal(2, imported.Document.Mocks!.Count);
        Assert.Equal("cameo.dram.sdram", imported.Document.Mocks[0].KindId);
        Assert.Equal(0.350, imported.Document.Mocks[0].AnalogIo!.IActiveAmps, 6);
    }

    [Fact]
    public void CameoExampleScript_BuildsDramAndScriptedWatchdogWithSharpUnitsAndRejectsBadUnits()
    {
        var path = Path.Combine(FindExamplesDir(), "dram_pdn_cosim.cameo");
        var source = File.ReadAllText(path);

        var eval = CameoNetlistScriptHost.Evaluate(source);
        Assert.True(eval.Succeeded, string.Join("; ", eval.Diagnostics.Select(d => d.Message)));
        Assert.NotNull(eval.Document);
        Assert.NotNull(eval.Document!.Mocks);
        Assert.Equal(2, eval.Document.Mocks!.Count);

        var dram = eval.Document.Mocks.Single(m => m.Name == "U_DRAM");
        Assert.Equal(0.350, dram.AnalogIo!.IActiveAmps, 6);
        var wdog = eval.Document.Mocks.Single(m => m.Name == "U_WDOG");
        Assert.Equal("cameo.mock.script", wdog.KindId);
        Assert.False(string.IsNullOrWhiteSpace(wdog.ScriptSource));

        // Dimensional mismatch on mock_analog_io (passing Ohms where Volts expected) MUST fail closed
        var badUnitsScript = """
            net.design("bad_mock_units")
            net.mock("U_BAD", "cameo.dram.sdram", "sdram")
            net.mock_analog_io(units.qty(0.0, "V"), units.qty(50.0, "Ohm"))
            net.end_mock()
            """;
        var badEval = CameoNetlistScriptHost.Evaluate(badUnitsScript);
        Assert.False(badEval.Succeeded);
        Assert.Contains(badEval.Diagnostics, d => d.Message.Contains("Dimensional mismatch", StringComparison.OrdinalIgnoreCase));

        // Unclosed mock block MUST fail closed
        var unclosed = CameoNetlistScriptHost.Evaluate("""
            net.design("unclosed_mock")
            net.mock("U_OPEN", "cameo.dram.sdram", "sdram")
            """);
        Assert.False(unclosed.Succeeded);
        Assert.Contains(unclosed.Diagnostics, d => d.Code == "unclosed_mock");
    }

    [Fact]
    public void DramMockModel_TracksRowHitOpenMissRefreshViolationsPinEvalAndAtomicRollback()
    {
        var cfg = new DramMockConfig(
            SizeBytes: 64 * 1024,
            BankCount: 4,
            RowBytes: 1024,
            BusWidthBits: 64,
            TRcdNs: 15.0,
            TCasNs: 15.0,
            TRpNs: 15.0,
            RefreshIntervalUs: 10.0,
            IStandbyAmps: 0.010,
            IActiveAmps: 0.150,
            IRefreshAmps: 0.280);

        var dram = new DramMockModel("U_DRAM", cfg);
        var hub = new CosimHub();
        hub.AddModel(dram);
        var log = new InMemoryCosimEventLog("all");
        var violations = new InMemoryCosimEventLog("violations", new CosimEventFilter(Category: CosimEventCategory.ProtocolViolation));
        hub.AddListener(log);
        hub.AddListener(violations);
        hub.ResetAll();

        // Standby initial current
        Assert.Equal(0.010, dram.GetAnalogLoad().SupplyCurrentAmps, 6);

        // 1) First write to bank 0, row 0 -> row_open (tRCD + tCAS = 30ns)
        var w1 = dram.WriteWord(CosimTime.FromNanoseconds(10), 0x0000, 0xCAFE_BABE_1234_5678UL, hub);
        Assert.True(w1.Succeeded);
        Assert.Equal("row_open", w1.RowStatus);
        Assert.Equal(30_000L, w1.LatencyPs);
        Assert.Equal(0.150, dram.GetAnalogLoad().SupplyCurrentAmps, 6);

        // 2) Same bank & row read -> row_hit (tCAS = 15ns)
        var r1 = dram.ReadWord(CosimTime.FromNanoseconds(50), 0x0000, hub);
        Assert.True(r1.Succeeded);
        Assert.Equal("row_hit", r1.RowStatus);
        Assert.Equal(15_000L, r1.LatencyPs);
        Assert.Equal(0xCAFE_BABE_1234_5678UL, r1.Data);

        // 3) Checkpoint before row miss and bit-flip
        var snap = hub.SnapshotAll();

        // Different row in same bank 0 (stride = BankCount * RowBytes = 4096) -> row_miss (tRP + tRCD + tCAS = 45ns)
        var w2 = dram.WriteWord(CosimTime.FromNanoseconds(100), 4096, 0xDEAD_BEEF_0000_0001UL, hub);
        Assert.True(w2.Succeeded);
        Assert.Equal("row_miss", w2.RowStatus);
        Assert.Equal(45_000L, w2.LatencyPs);

        // Fault injection (bit flip on byte 0)
        dram.InjectBitFlip(0, 0xFF);
        var corrupted = dram.ReadWord(CosimTime.FromNanoseconds(150), 0x0000, hub);
        Assert.NotEqual(0xCAFE_BABE_1234_5678UL, corrupted.Data);

        // Restore atomic checkpoint -> row 0 open again & original word restored!
        hub.RestoreAll(snap);
        Assert.Equal(0, dram.GetOpenRow(0));
        var restored = dram.ReadWord(CosimTime.FromNanoseconds(60), 0x0000, hub);
        Assert.Equal("row_hit", restored.RowStatus);
        Assert.Equal(0xCAFE_BABE_1234_5678UL, restored.Data);

        // 4) PrechargeAll returns to standby; Refresh enters high-current refresh state
        dram.PrechargeAll(CosimTime.FromNanoseconds(100), hub);
        Assert.Equal(0.010, dram.GetAnalogLoad().SupplyCurrentAmps, 6);
        dram.Refresh(CosimTime.FromNanoseconds(120), hub);
        Assert.Equal(0.280, dram.GetAnalogLoad().SupplyCurrentAmps, 6);

        // 5) Overdue refresh (>10us later) emits ProtocolViolation
        var overdue = dram.ReadWord(CosimTime.FromMicroseconds(25.0), 0x0000, hub);
        Assert.True(overdue.Succeeded);
        Assert.Contains(violations.Events, e => e.Kind == "dram_refresh_overdue");

        // 6) Out-of-bounds address fails closed and emits violation
        var oob = dram.ReadWord(CosimTime.FromMicroseconds(25.1), 0xFFFF_0000UL, hub);
        Assert.False(oob.Succeeded);
        Assert.Contains(violations.Events, e => e.Kind == "dram_out_of_bounds");

        // 7) Rising-edge pin-level Evaluate (reset, write, read)
        hub.ResetAll();
        hub.StepModel("U_DRAM", CosimTime.FromNanoseconds(10), new Dictionary<string, CosimVector>
        {
            ["rst_n"] = CosimVector.One(),
            ["clk"] = CosimVector.Zero(),
            ["cmd"] = CosimVector.FromUInt(3, 3),
            ["addr"] = CosimVector.FromUInt(0x40, 32),
            ["wdata"] = CosimVector.FromUInt(0x1122_3344_5566_7788UL, 64)
        });
        hub.StepModel("U_DRAM", CosimTime.FromNanoseconds(20), new Dictionary<string, CosimVector>
        {
            ["rst_n"] = CosimVector.One(),
            ["clk"] = CosimVector.One(),
            ["cmd"] = CosimVector.FromUInt(3, 3),
            ["addr"] = CosimVector.FromUInt(0x40, 32),
            ["wdata"] = CosimVector.FromUInt(0x1122_3344_5566_7788UL, 64)
        });
        hub.StepModel("U_DRAM", CosimTime.FromNanoseconds(30), new Dictionary<string, CosimVector>
        {
            ["rst_n"] = CosimVector.One(),
            ["clk"] = CosimVector.Zero(),
            ["cmd"] = CosimVector.FromUInt(2, 3),
            ["addr"] = CosimVector.FromUInt(0x40, 32)
        });
        var readPins = hub.StepModel("U_DRAM", CosimTime.FromNanoseconds(40), new Dictionary<string, CosimVector>
        {
            ["rst_n"] = CosimVector.One(),
            ["clk"] = CosimVector.One(),
            ["cmd"] = CosimVector.FromUInt(2, 3),
            ["addr"] = CosimVector.FromUInt(0x40, 32)
        });
        Assert.True(readPins["valid"].IsHigh);
        Assert.Equal(0x1122_3344_5566_7788UL, readPins["rdata"].Value);
    }

    [Fact]
    public void PeripheralMocks_SpiFlashI2cSensorAndAxi4SlaveWorkWithViolationsAndRollback()
    {
        var hub = new CosimHub();
        var violations = new InMemoryCosimEventLog("v", new CosimEventFilter(Category: CosimEventCategory.ProtocolViolation));
        hub.AddListener(violations);

        // --- SPI Flash ---
        var flash = new SpiFlashMockModel("U_FLASH", sizeBytes: 16 * 1024, jedecId: 0xEF4018);
        hub.AddModel(flash);

        // JEDEC ID
        var jedec = flash.TransferTransaction(CosimTime.FromNanoseconds(10), [0x9F, 0x00, 0x00, 0x00], hub);
        Assert.Equal((byte)0xEF, jedec[0]);
        Assert.Equal((byte)0x40, jedec[1]);
        Assert.Equal((byte)0x18, jedec[2]);

        // Page program without WREN -> violation
        flash.TransferTransaction(CosimTime.FromNanoseconds(20), [0x02, 0x00, 0x00, 0x10, 0xA5], hub);
        Assert.Contains(violations.Events, e => e.Kind == "spi_write_without_wren");

        // WREN + RDSR + Page Program + Read + Snapshot + Erase + Rollback
        flash.TransferTransaction(CosimTime.FromNanoseconds(30), [0x06], hub);
        var sr = flash.TransferTransaction(CosimTime.FromNanoseconds(35), [0x05, 0x00], hub);
        Assert.Equal((byte)0x02, sr[0]);

        flash.TransferTransaction(CosimTime.FromNanoseconds(40), [0x02, 0x00, 0x00, 0x10, 0xA5, 0x5A], hub);
        var rd = flash.TransferTransaction(CosimTime.FromNanoseconds(50), [0x03, 0x00, 0x00, 0x10, 0x00, 0x00], hub);
        Assert.Equal((byte)0xA5, rd[3]);
        Assert.Equal((byte)0x5A, rd[4]);

        var flashSnap = flash.SnapshotState();
        flash.TransferTransaction(CosimTime.FromNanoseconds(60), [0x06], hub);
        flash.TransferTransaction(CosimTime.FromNanoseconds(70), [0x20, 0x00, 0x00, 0x00], hub);
        var erased = flash.TransferTransaction(CosimTime.FromNanoseconds(80), [0x03, 0x00, 0x00, 0x10, 0x00], hub);
        Assert.Equal((byte)0xFF, erased[3]);

        flash.RestoreState(flashSnap);
        var restoredFlash = flash.TransferTransaction(CosimTime.FromNanoseconds(90), [0x03, 0x00, 0x00, 0x10, 0x00], hub);
        Assert.Equal((byte)0xA5, restoredFlash[3]);

        // Bit-banged 4-pin SPI Evaluate (High-Z when CS=1, shift 0x9F when CS=0)
        var idleOut = hub.StepModel("U_FLASH", CosimTime.FromNanoseconds(100), new Dictionary<string, CosimVector>
        {
            ["cs_n"] = CosimVector.One(),
            ["sclk"] = CosimVector.Zero(),
            ["mosi"] = CosimVector.Zero()
        });
        Assert.False(idleOut["miso"].IsKnown); // High-Z

        long tNs = 110;
        byte ShiftByte(byte tx)
        {
            byte rx = 0;
            for (int bit = 7; bit >= 0; bit--)
            {
                var lo = hub.StepModel("U_FLASH", CosimTime.FromNanoseconds(tNs++), new Dictionary<string, CosimVector>
                {
                    ["cs_n"] = CosimVector.Zero(),
                    ["sclk"] = CosimVector.Zero(),
                    ["mosi"] = CosimVector.FromBool(((tx >> bit) & 1) != 0)
                });
                if (lo["miso"].IsHigh) rx |= (byte)(1 << bit);
                hub.StepModel("U_FLASH", CosimTime.FromNanoseconds(tNs++), new Dictionary<string, CosimVector>
                {
                    ["cs_n"] = CosimVector.Zero(),
                    ["sclk"] = CosimVector.One(),
                    ["mosi"] = CosimVector.FromBool(((tx >> bit) & 1) != 0)
                });
            }
            return rx;
        }
        _ = ShiftByte(0x9F);
        Assert.Equal((byte)0xEF, ShiftByte(0x00));
        Assert.Equal((byte)0x40, ShiftByte(0x00));
        Assert.Equal((byte)0x18, ShiftByte(0x00));

        // --- I2C Sensor ---
        var sensor = new I2cSensorMockModel("U_TEMP", address7Bit: 0x48, initialTempC: 37.5);
        hub.AddModel(sensor);
        Assert.True(sensor.TryReadRegister(CosimTime.FromNanoseconds(200), 0x48, 0x0F, out var whoAmI, hub));
        Assert.Equal((byte)0x5A, whoAmI);
        Assert.False(sensor.TryReadRegister(CosimTime.FromNanoseconds(205), 0x49, 0x0F, out _, hub)); // wrong addr NACK
        Assert.True(sensor.TryReadRegister(CosimTime.FromNanoseconds(210), 0x48, 0x00, out var msb, hub));
        Assert.True(sensor.TryReadRegister(CosimTime.FromNanoseconds(215), 0x48, 0x01, out var lsb, hub));
        Assert.Equal(37.5, ((short)((msb << 8) | lsb)) / 256.0, 6);

        var sensorSnap = sensor.SnapshotState();
        Assert.True(sensor.WriteRegister(CosimTime.FromNanoseconds(220), 0x10, 0x48, 0x00, hub) == false); // swapped args fail
        Assert.True(sensor.WriteRegister(CosimTime.FromNanoseconds(225), 0x48, 0x10, 0x77, hub));
        sensor.RestoreState(sensorSnap);
        Assert.True(sensor.TryReadRegister(CosimTime.FromNanoseconds(230), 0x48, 0x10, out var reg10, hub));
        Assert.Equal((byte)0x00, reg10);

        // --- AXI4 Memory Slave ---
        var axi = new Axi4MemorySlaveMock("U_AXI_RAM", baseAddress: 0x1000_0000, sizeBytes: 4096, waitStates: 2);
        hub.AddModel(axi);
        ulong[] txBeats = [0x0123_4567_89AB_CDEFUL, 0xFEDC_BA98_7654_3210UL];
        Assert.Equal(0, axi.BurstWrite(CosimTime.FromNanoseconds(300), 0x1000_0000, txBeats, wstrb: 0xFF, events: hub));

        var rxBeats = new ulong[2];
        Assert.Equal(0, axi.BurstRead(CosimTime.FromNanoseconds(320), 0x1000_0000, rxBeats, events: hub));
        Assert.Equal(txBeats, rxBeats);

        // Out-of-range burst -> SLVERR (2) + ProtocolViolation
        Assert.Equal(2, axi.BurstRead(CosimTime.FromNanoseconds(340), 0x2000_0000, rxBeats, events: hub));
        Assert.Contains(violations.Events, e => e.Kind == "axi4_slverr_read");

        var axiSnap = axi.SnapshotState();
        Assert.Equal(0, axi.BurstWrite(CosimTime.FromNanoseconds(350), 0x1000_0000, [0UL], wstrb: 0x0F, events: hub));
        axi.RestoreState(axiSnap);
        var restoredBeats = new ulong[2];
        Assert.Equal(0, axi.BurstRead(CosimTime.FromNanoseconds(360), 0x1000_0000, restoredBeats, events: hub));
        Assert.Equal(txBeats, restoredBeats);
    }

    [Fact]
    public void CameoScriptMockModel_ExecutesCustomWatchdogEmitsEventsAndRollsBackState()
    {
        var path = Path.Combine(FindExamplesDir(), "dram_pdn_cosim.cameo");
        var eval = CameoNetlistScriptHost.Evaluate(File.ReadAllText(path));
        Assert.True(eval.Succeeded, string.Join("; ", eval.Diagnostics.Select(d => d.Message)));

        var hub = new CosimHub(CameoCosimRegistryExtensions.CreateDefaultWithCameoScripts());
        hub.InstantiateFromNetlist(eval.Document!);
        var log = new InMemoryCosimEventLog("wdog", new CosimEventFilter(SourceInstance: "U_WDOG"));
        hub.AddListener(log);
        hub.ResetAll();

        var wdog = hub.GetModel<CameoScriptMockModel>("U_WDOG");
        Assert.Equal(0.001, wdog.GetAnalogLoad().SupplyCurrentAmps, 6);

        // Step 1 & 2: count=1,2 -> trip=0, active current=8mA
        var o1 = hub.StepModel("U_WDOG", CosimTime.FromNanoseconds(10), new Dictionary<string, CosimVector> { ["req"] = CosimVector.One() });
        var o2 = hub.StepModel("U_WDOG", CosimTime.FromNanoseconds(20), new Dictionary<string, CosimVector> { ["req"] = CosimVector.One() });
        Assert.True(o1["trip"].IsLow);
        Assert.True(o2["trip"].IsLow);
        Assert.Equal(0.008, wdog.GetAnalogLoad().SupplyCurrentAmps, 6);

        // Snapshot at count=2
        var snap = hub.SnapshotAll();

        // Step 3: count=3 -> threshold met -> trip=1 and watchdog_tripped event emitted!
        var o3 = hub.StepModel("U_WDOG", CosimTime.FromNanoseconds(30), new Dictionary<string, CosimVector> { ["req"] = CosimVector.One() });
        Assert.True(o3["trip"].IsHigh);
        Assert.Contains(log.Events, e => e.Kind == "watchdog_tripped" && e.Address == 3UL);

        // Rollback to count=2 -> register restored and idle step drops current back to 1mA
        hub.RestoreAll(snap);
        Assert.Equal(2L, wdog.GetRegister("count"));
        var idle = hub.StepModel("U_WDOG", CosimTime.FromNanoseconds(25), new Dictionary<string, CosimVector> { ["req"] = CosimVector.Zero() });
        Assert.True(idle["trip"].IsLow);
        Assert.Equal(0.001, wdog.GetAnalogLoad().SupplyCurrentAmps, 6);
        wdog.Dispose();
    }

    [Fact]
    public async Task ExternalTcpCosimEventServer_StreamsLiveNdjsonFramesToOutOfProcessTcpClient()
    {
        var hub = new CosimHub();
        var dram = new DramMockModel("U_DRAM");
        hub.AddModel(dram);

        // Also exercise NdjsonStreamCosimListener to an in-memory StringWriter
        using var sw = new StringWriter();
        hub.AddListener(new NdjsonStreamCosimListener("ndjson-writer", sw));

        await using var server = new TcpCosimEventServer("tcp-live", port: 0);
        server.Start();
        hub.AddListener(server);

        using var client = new TcpClient();
        await client.ConnectAsync(IPAddress.Loopback, server.Port);

        // Wait briefly for AcceptLoopAsync to register the connected writer
        var deadline = DateTime.UtcNow.AddSeconds(3);
        while (server.ConnectedClientCount == 0 && DateTime.UtcNow < deadline)
        {
            await Task.Delay(15);
        }
        Assert.Equal(1, server.ConnectedClientCount);

        dram.WriteWord(CosimTime.FromNanoseconds(10), 0x100, 0xABCD_EF01UL, hub);
        dram.ReadWord(CosimTime.FromNanoseconds(40), 0x100, hub);

        using var reader = new StreamReader(client.GetStream(), Encoding.UTF8);
        var received = new List<CosimEvent>();
        using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(3));
        while (received.Count < 2)
        {
            var line = await reader.ReadLineAsync(cts.Token);
            Assert.NotNull(line);
            var ev = JsonSerializer.Deserialize<CosimEvent>(line!, new JsonSerializerOptions
            {
                PropertyNameCaseInsensitive = true
            });
            Assert.NotNull(ev);
            received.Add(ev!);
        }

        Assert.Contains(received, e => e.SourceInstance == "U_DRAM" && e.Address == 0x100UL);
        Assert.Contains("\"sourceInstance\":\"U_DRAM\"", sw.ToString(), StringComparison.Ordinal);
        Assert.True(hub.RemoveListener("ndjson-writer"));
    }

    [Fact]
    public async Task SpiceCosimBridge_DrivesLiveCppTransientPdnDroopFromDramMockWorkload()
    {
        var path = Path.Combine(FindExamplesDir(), "dram_pdn_cosim.spicenet");
        var parsed = FlagshipNetlist.Parse(File.ReadAllText(path));
        Assert.True(parsed.Succeeded, string.Join("; ", parsed.Diagnostics.Select(d => d.Message)));
        var doc = parsed.Document!;

        var hub = new CosimHub();
        var powerEvents = new InMemoryCosimEventLog("pdn-telemetry", new CosimEventFilter(Category: CosimEventCategory.PowerState));
        var violations = new InMemoryCosimEventLog("pdn-violations", new CosimEventFilter(Category: CosimEventCategory.ProtocolViolation));
        hub.AddListener(powerEvents);
        hub.AddListener(violations);

        var workload = new List<CosimWorkloadStep>
        {
            new(CosimTime.FromNanoseconds(20), "DRAM Bank 0 Active Write Burst", h =>
                h.GetModel<DramMockModel>("U_DRAM").WriteWord(CosimTime.FromNanoseconds(20), 0x0000, 0xCAFE_BABEUL, h)),
            new(CosimTime.FromNanoseconds(60), "DRAM Auto-Refresh Surge", h =>
                h.GetModel<DramMockModel>("U_DRAM").Refresh(CosimTime.FromNanoseconds(60), h)),
            new(CosimTime.FromNanoseconds(120), "DRAM Precharge All to Standby", h =>
                h.GetModel<DramMockModel>("U_DRAM").PrechargeAll(CosimTime.FromNanoseconds(120), h))
        };

        using var backend = new NativeCppBackend();
        var result = await SpiceCosimBridge.RunPdnDroopCoSimAsync(
            doc,
            hub,
            backend,
            workload,
            new SpicePdnCosimOptions(
                SupplyNetName: "vdd_rail",
                StepSeconds: 1e-9,
                StopSeconds: 180e-9,
                TransitionEdgeSeconds: 1e-9,
                MaxAllowedDroopVolts: 0.5));

        Assert.True(result.Succeeded, result.ErrorMessage ?? "PDN co-sim failed");
        Assert.InRange(result.NominalVolts, 1.75, 1.85);
        Assert.True(result.PeakCurrentAmps >= 0.35, $"Expected >=350mA DRAM surge, got {result.PeakCurrentAmps:F3}A");
        Assert.True(result.PeakDroopVolts > 0.015, $"Expected measurable PDN droop >15mV, got {result.PeakDroopVolts * 1e3:F2}mV");
        Assert.Contains(powerEvents.Events, e => e.Kind == "pdn_current_step");
        Assert.Contains(powerEvents.Events, e => e.Kind == "pdn_droop_summary");
        Assert.Empty(violations.Events);

        // Tighter droop budget (5mV) MUST fail closed and emit pdn_droop_exceeded violation
        var strictResult = await SpiceCosimBridge.RunPdnDroopCoSimAsync(
            doc,
            hub,
            backend,
            workload,
            new SpicePdnCosimOptions(
                SupplyNetName: "vdd_rail",
                StepSeconds: 1e-9,
                StopSeconds: 180e-9,
                TransitionEdgeSeconds: 1e-9,
                MaxAllowedDroopVolts: 0.005));

        Assert.False(strictResult.Succeeded);
        Assert.Contains(violations.Events, e => e.Kind == "pdn_droop_exceeded");
    }
}
