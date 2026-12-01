using System.Globalization;
using System.Text;
using Cameo.Cosim;
using Cameo.Netlist;
using Spice.Ir;
using Spice.Schematic;
using Spice.Sdk;

namespace Spice.Cameo;

/// <summary>
/// Configuration for live Spice V2 mixed-signal PDN + behavioral mock co-simulation.
/// </summary>
public sealed record SpicePdnCosimOptions(
    string SupplyNetName = "vdd_rail",
    double StepSeconds = 1e-9,
    double StopSeconds = 200e-9,
    double TransitionEdgeSeconds = 1e-9,
    double? MaxAllowedDroopVolts = null);

/// <summary>
/// Single discrete workload event applied to a <see cref="CosimHub"/> during PDN co-simulation.
/// </summary>
public sealed record CosimWorkloadStep(
    CosimTime Time,
    string Label,
    Action<CosimHub> Execute);

/// <summary>
/// Deterministic result of a live Spice V2 C++20 transient PDN co-simulation driven by
/// behavioral <see cref="ICosimModel"/> supply-current activity.
/// </summary>
public sealed record SpicePdnCosimResult(
    bool Succeeded,
    string SupplyNetName,
    double NominalVolts,
    double MinRailVolts,
    double MaxRailVolts,
    double PeakDroopVolts,
    double PeakOvershootVolts,
    double PeakCurrentAmps,
    IReadOnlyList<(double TimeSeconds, double CurrentAmps)> CurrentProfile,
    string EmittedSpiceDeck,
    ResultManifestIr TransientResult,
    string? ErrorMessage = null);

/// <summary>
/// Bridges target-agnostic <see cref="Cameo.Cosim.CosimHub"/> behavioral mock models
/// (DRAM, SPI Flash, AXI4 RAM, Cameo-scripted mocks) onto Spice V2's native C++20 transient
/// engine (<see cref="NativeCppBackend"/>).
///
/// Architectural separation (ARCH-DSL-002): behavioral mock stepping and PWL current-profile
/// synthesis occur cleanly outside the C++20 Newton/device hot loop; the native transient
/// solver then solves the full RLC PDN network in-process and feeds rail-droop telemetry
/// back onto the <see cref="CosimHub"/> listener bus (in-process + external TCP NDJSON).
/// </summary>
public static class SpiceCosimBridge
{
    public static async Task<SpicePdnCosimResult> RunPdnDroopCoSimAsync(
        FlagshipNetlistDocument document,
        CosimHub hub,
        NativeCppBackend backend,
        IReadOnlyList<CosimWorkloadStep> workload,
        SpicePdnCosimOptions? options = null,
        ComponentLibraryStore? library = null,
        CancellationToken cancellationToken = default)
    {
        ArgumentNullException.ThrowIfNull(document);
        ArgumentNullException.ThrowIfNull(hub);
        ArgumentNullException.ThrowIfNull(backend);
        ArgumentNullException.ThrowIfNull(workload);

        var opts = options ?? new SpicePdnCosimOptions();
        if (opts.StepSeconds <= 0.0 || opts.StopSeconds <= 0.0)
        {
            throw new ArgumentOutOfRangeException(nameof(options), "StepSeconds and StopSeconds must be strictly positive.");
        }

        // Instantiate any declarative mocks from the flagship document not already loaded in hub.
        if (document.Mocks is not null)
        {
            foreach (var block in document.Mocks)
            {
                if (!hub.Models.ContainsKey(block.Name))
                {
                    hub.AddModel(hub.Registry.Create(block));
                }
            }
        }

        hub.ResetAll(new CosimResetContext(CosimTime.Zero));

        // 1) Execute ordered discrete behavioral mock workload and capture PWL I(t) supply profile.
        var ordered = workload.OrderBy(w => w.Time.Picoseconds).ToList();
        var pwl = new List<(double TimeSeconds, double CurrentAmps)>();
        double initialCurrent = Math.Max(0.0, hub.GetTotalSupplyCurrentAmps());
        pwl.Add((0.0, initialCurrent));
        double lastTimeS = 0.0;
        double lastCurrent = initialCurrent;
        double edgeS = Math.Max(1e-12, opts.TransitionEdgeSeconds);

        foreach (var step in ordered)
        {
            double tS = step.Time.Seconds;
            if (tS > lastTimeS + 1e-15)
            {
                pwl.Add((tS, lastCurrent));
                lastTimeS = tS;
            }

            step.Execute(hub);

            double newCurrent = Math.Max(0.0, hub.GetTotalSupplyCurrentAmps());
            if (Math.Abs(newCurrent - lastCurrent) > 1e-12)
            {
                double rampEnd = tS + edgeS;
                pwl.Add((rampEnd, newCurrent));
                lastTimeS = rampEnd;
                lastCurrent = newCurrent;

                hub.Emit(new CosimEvent(
                    step.Time.Picoseconds,
                    "SpiceCosimBridge",
                    CosimEventCategory.PowerState,
                    "pdn_current_step",
                    $"PDN load stepped to {newCurrent * 1e3:F2}mA ({step.Label})",
                    CurrentAmps: newCurrent));
            }
        }

        double stopS = Math.Max(opts.StopSeconds, lastTimeS + 5.0 * opts.StepSeconds);
        if (stopS > lastTimeS + 1e-15)
        {
            pwl.Add((stopS, lastCurrent));
        }

        // 2) Compile the analog PDN circuit from the same FlagshipNetlistDocument to SPICE deck.
        var compiled = CameoNetlistBridge.CompileToIr(document, library: library);
        if (!compiled.Succeeded || compiled.Circuit is null)
        {
            var err = string.Join("; ", compiled.Diagnostics.Select(d => d.Message));
            var failedManifest = new ResultManifestIr(
                $"{document.Name}_pdn_cosim", backend.BackendId, RunTerminalStatus.Failed, false, [],
                "compile_failed", err);
            return new SpicePdnCosimResult(false, opts.SupplyNetName, 0, 0, 0, 0, 0, 0, pwl, "", failedManifest, err);
        }

        var dummyReq = new SimulationRequestIr($"{document.Name}_pdn_cosim", compiled.Circuit, AnalysisKind.OperatingPoint);
        var baseDeck = SpiceNetlistEmitter.EmitNetlist(dummyReq);
        var injectedDeck = InjectCosimCurrentLoad(baseDeck, opts.SupplyNetName, pwl);

        // 3) Run live C++20 native transient simulation with the dynamic behavioral PWL current load.
        var tranOpts = new SpiceDeckExecutionOptions(
            NumericOptions: new Dictionary<string, double>
            {
                ["step_s"] = opts.StepSeconds,
                ["stop_s"] = stopS
            });

        var tranResult = await backend.RunSpiceDeckAsync(
            $"{document.Name}_pdn_cosim",
            injectedDeck,
            AnalysisKind.Transient,
            tranOpts,
            cancellationToken).ConfigureAwait(false);

        double peakCurrent = pwl.Max(p => p.CurrentAmps);
        if (tranResult.Status != RunTerminalStatus.Succeeded || tranResult.RealData is null)
        {
            return new SpicePdnCosimResult(
                false, opts.SupplyNetName, 0, 0, 0, 0, 0, peakCurrent, pwl, injectedDeck, tranResult,
                tranResult.ErrorMessage ?? "Native transient PDN simulation failed.");
        }

        // 4) Extract rail voltage series v(<supplyNet>) and compute droop metrics.
        if (!TryFindRailSeries(tranResult.RealData, opts.SupplyNetName, out var series) || series.Count == 0)
        {
            var available = string.Join(", ", tranResult.RealData.SignalValues.Keys);
            var err = $"Supply rail node '{opts.SupplyNetName}' not found in transient output (available: {available}).";
            return new SpicePdnCosimResult(
                false, opts.SupplyNetName, 0, 0, 0, 0, 0, peakCurrent, pwl, injectedDeck, tranResult, err);
        }

        double nominal = series[0];
        var (minV, maxV) = SimdWaveformOps.MinMax(SimdWaveformOps.AsReadOnlySpan(series));
        double peakDroop = Math.Max(0.0, nominal - minV);
        double peakOvershoot = Math.Max(0.0, maxV - nominal);

        hub.Emit(new CosimEvent(
            CosimTime.FromSeconds(stopS).Picoseconds,
            "SpiceCosimBridge",
            CosimEventCategory.PowerState,
            "pdn_droop_summary",
            $"Rail '{opts.SupplyNetName}': nominal={nominal:F4}V, min={minV:F4}V, droop={peakDroop * 1e3:F2}mV, peakI={peakCurrent * 1e3:F1}mA",
            CurrentAmps: peakCurrent,
            Fields: new Dictionary<string, string>(StringComparer.Ordinal)
            {
                ["supply_net"] = opts.SupplyNetName,
                ["nominal_v"] = nominal.ToString("G9", CultureInfo.InvariantCulture),
                ["min_v"] = minV.ToString("G9", CultureInfo.InvariantCulture),
                ["peak_droop_v"] = peakDroop.ToString("G9", CultureInfo.InvariantCulture)
            }));

        bool droopOk = !opts.MaxAllowedDroopVolts.HasValue || peakDroop <= opts.MaxAllowedDroopVolts.Value;
        if (!droopOk)
        {
            hub.Emit(new CosimEvent(
                CosimTime.FromSeconds(stopS).Picoseconds,
                "SpiceCosimBridge",
                CosimEventCategory.ProtocolViolation,
                "pdn_droop_exceeded",
                $"Rail '{opts.SupplyNetName}' droop {peakDroop * 1e3:F2}mV exceeded limit {opts.MaxAllowedDroopVolts!.Value * 1e3:F2}mV."));
        }

        return new SpicePdnCosimResult(
            Succeeded: droopOk,
            SupplyNetName: opts.SupplyNetName,
            NominalVolts: nominal,
            MinRailVolts: minV,
            MaxRailVolts: maxV,
            PeakDroopVolts: peakDroop,
            PeakOvershootVolts: peakOvershoot,
            PeakCurrentAmps: peakCurrent,
            CurrentProfile: pwl,
            EmittedSpiceDeck: injectedDeck,
            TransientResult: tranResult,
            ErrorMessage: droopOk ? null : $"Rail droop {peakDroop * 1e3:F2}mV exceeded limit {opts.MaxAllowedDroopVolts!.Value * 1e3:F2}mV.");
    }

    private static string InjectCosimCurrentLoad(
        string baseDeck,
        string supplyNetName,
        IReadOnlyList<(double TimeSeconds, double CurrentAmps)> pwl)
    {
        var sb = new StringBuilder();
        using (var reader = new StringReader(baseDeck))
        {
            string? line;
            while ((line = reader.ReadLine()) is not null)
            {
                var trimmed = line.Trim();
                if (trimmed.Equals(".END", StringComparison.OrdinalIgnoreCase) ||
                    trimmed.Equals(".OP", StringComparison.OrdinalIgnoreCase) ||
                    trimmed.StartsWith(".TRAN", StringComparison.OrdinalIgnoreCase))
                {
                    continue;
                }
                sb.AppendLine(line);
            }
        }

        sb.Append($"I_COSIM_PDN {supplyNetName} 0 PWL(");
        for (int i = 0; i < pwl.Count; i++)
        {
            if (i > 0) sb.Append(' ');
            sb.Append(pwl[i].TimeSeconds.ToString("G12", CultureInfo.InvariantCulture));
            sb.Append(' ');
            sb.Append(pwl[i].CurrentAmps.ToString("G12", CultureInfo.InvariantCulture));
        }
        sb.AppendLine(")");
        sb.AppendLine(".END");
        return sb.ToString();
    }

    private static bool TryFindRailSeries(RealSeriesIr data, string supplyNet, out IReadOnlyList<double> series)
    {
        string target1 = $"v({supplyNet})";
        foreach (var (k, v) in data.SignalValues)
        {
            if (string.Equals(k, target1, StringComparison.OrdinalIgnoreCase) ||
                string.Equals(k, supplyNet, StringComparison.OrdinalIgnoreCase))
            {
                series = v;
                return true;
            }
        }
        series = [];
        return false;
    }
}
