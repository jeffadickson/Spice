// ============================================================================
// SharpTestBench <-> Cameo.Cosim Reference Adapter (Ready-to-Drop Template)
// ============================================================================
// Drop this file into any SharpTestBench (.NET 11) verification project that
// references `Cameo.Netlist` and `Cameo.Cosim` (zero dependency on Spice).
//
// It demonstrates:
//   1. Loading the EXACT same `.spicenet` (or `.cameo`) mock declaration used
//      by Spice V2 and VeloSim (`dram_pdn_cosim.spicenet`).
//   2. Driving a behavioral `DramMockModel` / `Axi4MemorySlaveMock` from a
//      SharpTestBench Verilator / VeloSim / VPI coroutine on `Triggers.RisingEdge`.
//   3. Registering BOTH an in-process scoreboard listener AND an external
//      loopback TCP NDJSON listener server (`TcpCosimEventServer`) so external
//      dashboards, Python analyzers, or waveform tools observe live events.
// ============================================================================

using System.Collections.Concurrent;
using Cameo.Cosim;
using Cameo.Cosim.Models;
using Cameo.Netlist;

namespace SharpTestBench.Examples.Cosim;

/// <summary>
/// Thin adapter bridging a SharpTestBench DUT pin interface (Verilator, VeloSim, or VPI)
/// to a target-agnostic <see cref="CosimHub"/> loaded from a shared <c>.spicenet</c> file.
/// </summary>
public sealed class SharpTestBenchCosimAdapter : IAsyncDisposable
{
    public CosimHub Hub { get; }
    public TcpCosimEventServer? ExternalServer { get; }
    public ConcurrentQueue<CosimEvent> Violations { get; } = new();

    public SharpTestBenchCosimAdapter(
        FlagshipNetlistDocument design,
        int externalNdjsonTcpPort = 0,
        bool enableExternalTcpServer = true)
    {
        Hub = new CosimHub(MockModelRegistry.CreateDefault());
        Hub.InstantiateFromNetlist(design);

        // 1) In-process verification listener: capture protocol violations (e.g., DRAM refresh overdue)
        Hub.AddListener(new DelegateCosimListener(
            listenerId: "stb-violation-monitor",
            callback: ev => Violations.Enqueue(ev),
            filter: new CosimEventFilter(Category: CosimEventCategory.ProtocolViolation)));

        // 2) Optional external out-of-process TCP NDJSON event stream (connect via `nc 127.0.0.1 <port>`)
        if (enableExternalTcpServer)
        {
            ExternalServer = new TcpCosimEventServer("stb-external-tcp", port: externalNdjsonTcpPort);
            ExternalServer.Start();
            Hub.AddListener(ExternalServer);
        }

        Hub.ResetAll(new CosimResetContext(CosimTime.Zero));
    }

    /// <summary>
    /// Example clock-edge bridge invoked inside a SharpTestBench coroutine:
    /// <code>
    /// await foreach (var _ in Triggers.RisingEdge(dut.clk, ct))
    /// {
    ///     var outputs = adapter.StepDramPinInterface(
    ///         CosimTime.FromNanoseconds(sim.TimeNs),
    ///         clk: dut.clk.Value,
    ///         cmd: (uint)dut.dram_cmd.Value,
    ///         addr: (uint)dut.dram_addr.Value,
    ///         wdata: (ulong)dut.dram_wdata.Value);
    ///     dut.dram_rdata.Drive(outputs["rdata"].Value);
    ///     dut.dram_ready.Drive(outputs["ready"].Value);
    /// }
    /// </code>
    /// </summary>
    public IReadOnlyDictionary<string, CosimVector> StepDramPinInterface(
        CosimTime time,
        bool clk,
        uint cmd,
        uint addr,
        ulong wdata,
        string instanceName = "U_DRAM")
    {
        var inputs = new Dictionary<string, CosimVector>(StringComparer.Ordinal)
        {
            ["clk"] = CosimVector.FromBool(clk),
            ["cmd"] = CosimVector.FromUInt(cmd, 3),
            ["addr"] = CosimVector.FromUInt(addr, 32),
            ["wdata"] = CosimVector.FromUInt(wdata, 32)
        };
        return Hub.StepModel(instanceName, time, inputs);
    }

    /// <summary>
    /// Example transaction-level AXI4 burst bridge for SharpTestBench.Protocols.Axi4Full monitors.
    /// </summary>
    public (ulong[] Data, int RResp) ExecuteAxiReadBurst(
        CosimTime time,
        ulong baseAddr,
        int beatCount,
        string instanceName = "U_AXI_RAM")
    {
        var axi = Hub.GetModel<Axi4MemorySlaveMock>(instanceName);
        var buf = new ulong[beatCount];
        int rresp = axi.BurstRead(time, baseAddr, buf, Hub);
        return (buf, rresp);
    }

    /// <summary>
    /// Registers an additional in-process listener (for example, forwarding DRAM/AXI transactions
    /// directly into a <c>SharpTestBench.Protocols.UvmLite.OutOfOrderScoreboard</c>).
    /// </summary>
    public void RegisterScoreboardListener(
        string listenerId,
        Action<CosimEvent> onTransaction,
        CosimEventFilter? filter = null)
    {
        Hub.AddListener(new DelegateCosimListener(listenerId, onTransaction, filter));
    }

    public async ValueTask DisposeAsync()
    {
        if (ExternalServer is not null)
        {
            await ExternalServer.DisposeAsync().ConfigureAwait(false);
        }
    }
}
