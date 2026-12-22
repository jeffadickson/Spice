using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using Spice.Ir;

namespace Spice.Sdk;

internal static partial class NativeCapi
{
    private const string LibraryName = "spice_capi";
    internal const uint AbiMajor = 2;
    internal const uint AbiMinor = 1;

    static NativeCapi()
    {
        NativeLibrary.SetDllImportResolver(typeof(NativeCapi).Assembly, ResolveNativeLibrary);
    }

    private static nint ResolveNativeLibrary(string libraryName, Assembly assembly, DllImportSearchPath? searchPath)
    {
        if (!string.Equals(libraryName, LibraryName, StringComparison.Ordinal))
        {
            return nint.Zero;
        }
        var explicitPath = Environment.GetEnvironmentVariable("SPICE_V2_CAPI_LIB");
        if (!string.IsNullOrWhiteSpace(explicitPath) && NativeLibrary.TryLoad(explicitPath, out var explicitHandle))
        {
            return explicitHandle;
        }
        if (NativeLibrary.TryLoad(libraryName, assembly, searchPath, out var defaultHandle))
        {
            return defaultHandle;
        }
        return nint.Zero;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct EngineOptions
    {
        public uint StructSize;
        public uint AbiMajor;
        public uint AbiMinor;
        public uint EnableAudits;
        public ulong MaxUnknowns;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct Capabilities
    {
        public uint StructSize;
        public uint AbiMajor;
        public uint AbiMinor;
        public uint KluAvailable;
        public uint OsdiAvailable;
        public uint AuditsAvailable;
        public ulong DefaultMaxUnknowns;
    }

    [LibraryImport(LibraryName, EntryPoint = "spice_engine_create")]
    internal static partial int EngineCreate(in EngineOptions options, out nint engine);

    [LibraryImport(LibraryName, EntryPoint = "spice_engine_destroy")]
    internal static partial void EngineDestroy(nint engine);

    [LibraryImport(LibraryName, EntryPoint = "spice_engine_capabilities")]
    internal static partial int EngineCapabilities(nint engine, ref Capabilities caps);

    [LibraryImport(LibraryName, EntryPoint = "spice_engine_last_error")]
    internal static unsafe partial int EngineLastError(nint engine, byte* buffer, nuint bufferBytes, out nuint requiredBytes);

    [LibraryImport(LibraryName, EntryPoint = "spice_circuit_create", StringMarshalling = StringMarshalling.Utf8)]
    internal static partial int CircuitCreate(string name, out nint circuit);

    [LibraryImport(LibraryName, EntryPoint = "spice_circuit_parse_spice", StringMarshalling = StringMarshalling.Utf8)]
    internal static partial int CircuitParseSpice(nint engine, string spiceNetlist, string? baseDir, out nint circuit);

    [LibraryImport(LibraryName, EntryPoint = "spice_circuit_destroy")]
    internal static partial void CircuitDestroy(nint circuit);

    [LibraryImport(LibraryName, EntryPoint = "spice_circuit_add_resistor", StringMarshalling = StringMarshalling.Utf8)]
    internal static partial int AddResistor(nint circuit, string id, string nodeP, string nodeN, double ohms);

    [LibraryImport(LibraryName, EntryPoint = "spice_circuit_add_capacitor", StringMarshalling = StringMarshalling.Utf8)]
    internal static partial int AddCapacitor(
        nint circuit, string id, string nodeP, string nodeN, double farads, int hasIc, double icVolts);

    [LibraryImport(LibraryName, EntryPoint = "spice_circuit_add_inductor", StringMarshalling = StringMarshalling.Utf8)]
    internal static partial int AddInductor(
        nint circuit, string id, string nodeP, string nodeN, double henries, int hasIc, double icAmps);

    [LibraryImport(LibraryName, EntryPoint = "spice_circuit_add_voltage_source", StringMarshalling = StringMarshalling.Utf8)]
    internal static partial int AddVoltageSource(
        nint circuit, string id, string nodeP, string nodeN, double dcVolts, double acReal, double acImag);

    [LibraryImport(LibraryName, EntryPoint = "spice_circuit_add_current_source", StringMarshalling = StringMarshalling.Utf8)]
    internal static partial int AddCurrentSource(
        nint circuit, string id, string nodeP, string nodeN, double dcAmps, double acReal, double acImag);

    [LibraryImport(LibraryName, EntryPoint = "spice_circuit_add_vccs", StringMarshalling = StringMarshalling.Utf8)]
    internal static partial int AddVccs(
        nint circuit, string id, string nodeP, string nodeN, string ctrlP, string ctrlN, double siemens);

    [LibraryImport(LibraryName, EntryPoint = "spice_circuit_add_vcvs", StringMarshalling = StringMarshalling.Utf8)]
    internal static partial int AddVcvs(
        nint circuit, string id, string nodeP, string nodeN, string ctrlP, string ctrlN, double gain);

    [LibraryImport(LibraryName, EntryPoint = "spice_circuit_add_diode", StringMarshalling = StringMarshalling.Utf8)]
    internal static partial int AddDiode(
        nint circuit, string id, string nodeP, string nodeN, double isAmps, double nEmission, double cjoFarads);

    [LibraryImport(LibraryName, EntryPoint = "spice_run_op")]
    internal static partial int RunOp(nint engine, nint circuit, int backend, out nint result);

    [LibraryImport(LibraryName, EntryPoint = "spice_run_dc_sweep", StringMarshalling = StringMarshalling.Utf8)]
    internal static partial int RunDcSweep(
        nint engine, nint circuit, int backend, string sourceId, double startVal, double stopVal, double stepVal, out nint result);

    [LibraryImport(LibraryName, EntryPoint = "spice_run_ac")]
    internal static unsafe partial int RunAc(
        nint engine, nint circuit, int backend, double* frequenciesHz, nuint frequencyCount, out nint result);

    [LibraryImport(LibraryName, EntryPoint = "spice_run_transient")]
    internal static partial int RunTransient(
        nint engine, nint circuit, int backend, double stepS, double stopS, int method, int startup, out nint result);

    [LibraryImport(LibraryName, EntryPoint = "spice_run_noise", StringMarshalling = StringMarshalling.Utf8)]
    internal static unsafe partial int RunNoise(
        nint engine, nint circuit, int backend,
        string outP, string outN, string inputSourceId,
        double* frequenciesHz, nuint frequencyCount, double temperatureK, out nint result);

    [LibraryImport(LibraryName, EntryPoint = "spice_run_hb")]
    internal static partial int RunHb(
        nint engine, nint circuit, int backend, double fundamentalHz, nuint harmonics, out nint result);

    [LibraryImport(LibraryName, EntryPoint = "spice_run_pss")]
    internal static partial int RunPss(
        nint engine, nint circuit, int backend, double fundamentalHz, nuint stepsPerPeriod, int method, out nint result);

    [LibraryImport(LibraryName, EntryPoint = "spice_run_sp")]
    internal static unsafe partial int RunSp(
        nint engine, nint circuit, int backend,
        nint* portPNodesUtf8, nint* portNNodesUtf8, nuint portCount,
        double z0Ohms, double* frequenciesHz, nuint frequencyCount, out nint result);

    [LibraryImport(LibraryName, EntryPoint = "spice_result_destroy")]
    internal static partial void ResultDestroy(nint result);

    [LibraryImport(LibraryName, EntryPoint = "spice_result_is_complex")]
    internal static partial int ResultIsComplex(nint result, out int isComplex);

    [LibraryImport(LibraryName, EntryPoint = "spice_result_signal_count")]
    internal static partial int ResultSignalCount(nint result, out nuint count);

    [LibraryImport(LibraryName, EntryPoint = "spice_result_signal_name")]
    internal static partial int ResultSignalName(nint result, nuint index, out nint utf8Name);

    [LibraryImport(LibraryName, EntryPoint = "spice_result_sample_count")]
    internal static partial int ResultSampleCount(nint result, out nuint count);

    [LibraryImport(LibraryName, EntryPoint = "spice_result_axis_data")]
    internal static unsafe partial int ResultAxisData(nint result, out double* axis);

    [LibraryImport(LibraryName, EntryPoint = "spice_result_real_data")]
    internal static unsafe partial int ResultRealData(nint result, out double* values);

    [LibraryImport(LibraryName, EntryPoint = "spice_result_complex_data")]
    internal static unsafe partial int ResultComplexData(nint result, out double* interleavedReIm);

    [LibraryImport(LibraryName, EntryPoint = "spice_result_audit_passed")]
    internal static partial int ResultAuditPassed(nint result, out int passed);

    [LibraryImport(LibraryName, EntryPoint = "spice_auto_timestep")]
    internal static unsafe partial int AutoTimestep(
        nint engine,
        nint circuit,
        out double stepS,
        out double stopS,
        out double fastestFeatureS,
        out int symmetricOscillatorHint,
        byte* reasonUtf8,
        nuint reasonCapacity);

    [LibraryImport(LibraryName, EntryPoint = "spice_live_create")]
    internal static partial int LiveCreate(
        nint engine,
        nint circuit,
        int backend,
        int method,
        int startup,
        out nint session);

    [LibraryImport(LibraryName, EntryPoint = "spice_live_destroy")]
    internal static partial void LiveDestroy(nint session);

    [LibraryImport(LibraryName, EntryPoint = "spice_live_update_circuit")]
    internal static partial int LiveUpdateCircuit(
        nint engine,
        nint session,
        nint newCircuit,
        out nuint preservedNodes,
        out nuint preservedBranches);

    [LibraryImport(LibraryName, EntryPoint = "spice_live_step")]
    internal static partial int LiveStep(
        nint engine,
        nint session,
        double dtS,
        nuint stepCount,
        out nint result);

    [LibraryImport(LibraryName, EntryPoint = "spice_live_reset")]
    internal static partial int LiveReset(nint engine, nint session);

    [LibraryImport(LibraryName, EntryPoint = "spice_live_power_ledger_json")]
    internal static unsafe partial int LivePowerLedgerJson(
        nint session,
        byte* outJsonUtf8,
        nuint outJsonCapacity);

    [LibraryImport(LibraryName, EntryPoint = "spice_live_save_checkpoint_json")]
    internal static unsafe partial int LiveSaveCheckpointJson(
        nint session,
        byte* outJsonUtf8,
        nuint outJsonCapacity);

    [LibraryImport(LibraryName, EntryPoint = "spice_live_load_checkpoint_json")]
    internal static unsafe partial int LiveLoadCheckpointJson(
        nint engine,
        nint session,
        byte* jsonUtf8);

    [LibraryImport(LibraryName, EntryPoint = "spice_run_pz_json", StringMarshalling = StringMarshalling.Utf8)]
    internal static unsafe partial int RunPzJson(
        nint engine,
        nint circuit,
        string? outPosNode,
        string? outNegNode,
        string? inputSourceId,
        byte* outJsonUtf8,
        nuint outJsonCapacity);

    [LibraryImport(LibraryName, EntryPoint = "spice_run_sp_json", StringMarshalling = StringMarshalling.Utf8)]
    internal static unsafe partial int RunSpJson(
        nint engine,
        nint circuit,
        string portNodesCsv,
        double fStartHz,
        double fStopHz,
        nuint numPoints,
        int logSweep,
        double z0Ohms,
        byte* outJsonUtf8,
        nuint outJsonCapacity);

    [LibraryImport(LibraryName, EntryPoint = "spice_run_hb_json", StringMarshalling = StringMarshalling.Utf8)]
    internal static unsafe partial int RunHbJson(
        nint engine,
        nint circuit,
        double fundamentalHz,
        nuint harmonics,
        string? outSignal,
        byte* outJsonUtf8,
        nuint outJsonCapacity);

    [LibraryImport(LibraryName, EntryPoint = "spice_verify_model_pack_json", StringMarshalling = StringMarshalling.Utf8)]
    internal static unsafe partial int VerifyModelPackJson(
        string packDir,
        string trustedPubkeyHex,
        byte* outJsonUtf8,
        nuint outJsonCapacity);
}

internal sealed class NativeEngineHandle : SafeHandle
{
    internal NativeEngineHandle(nint handle) : base(nint.Zero, ownsHandle: true) => SetHandle(handle);
    public override bool IsInvalid => handle == nint.Zero;
    protected override bool ReleaseHandle()
    {
        NativeCapi.EngineDestroy(handle);
        return true;
    }
}

/// <summary>
/// Options for running SPICE3f5 / BSIM3 / BSIM4 / BJT / JFET / OSDI decks in-process
/// via NativeCppBackend.RunSpiceDeckAsync.
/// </summary>
public sealed record SpiceDeckExecutionOptions(
    string? BaseDirectory = null,
    string? SweepSourceId = null,
    string? NoiseOutPositive = null,
    string? NoiseOutNegative = "0",
    string? NoiseInputSourceId = null,
    IReadOnlyList<(string NodeP, string NodeN)>? SParamPorts = null,
    IReadOnlyDictionary<string, double>? NumericOptions = null);

/// <summary>
/// In-process C++20 simulation backend using flat LibraryImport P/Invoke, SafeHandle
/// ownership, and contiguous native result buffers (ARCH-API-002, ARCH-API-003).
/// </summary>
public sealed class NativeCppBackend : ISimulationBackend
{
    private readonly NativeEngineHandle _engine;

    public NativeCppBackend(bool enableAudits = true, ulong maxUnknowns = 0)
    {
        var opts = new NativeCapi.EngineOptions
        {
            StructSize = (uint)Marshal.SizeOf<NativeCapi.EngineOptions>(),
            AbiMajor = NativeCapi.AbiMajor,
            AbiMinor = NativeCapi.AbiMinor,
            EnableAudits = enableAudits ? 1u : 0u,
            MaxUnknowns = maxUnknowns
        };
        var status = NativeCapi.EngineCreate(in opts, out var raw);
        if (status != 0 || raw == nint.Zero)
        {
            throw new InvalidOperationException($"spice_engine_create failed with status {status}.");
        }
        _engine = new NativeEngineHandle(raw);
    }

    public string BackendId => "native_cpp_v2";

    public (uint AbiMajor, uint AbiMinor, bool KluAvailable, bool OsdiAvailable, bool AuditsAvailable) QueryCapabilities()
    {
        var caps = new NativeCapi.Capabilities
        {
            StructSize = (uint)Marshal.SizeOf<NativeCapi.Capabilities>()
        };
        var status = NativeCapi.EngineCapabilities(_engine.DangerousGetHandle(), ref caps);
        if (status != 0)
        {
            throw new InvalidOperationException($"spice_engine_capabilities failed with status {status}.");
        }
        return (caps.AbiMajor, caps.AbiMinor, caps.KluAvailable != 0, caps.OsdiAvailable != 0, caps.AuditsAvailable != 0);
    }

    public string QueryLastError()
    {
        unsafe
        {
            _ = NativeCapi.EngineLastError(_engine.DangerousGetHandle(), null, 0, out var required);
            if (required <= 1) return string.Empty;
            var buf = new byte[(int)required];
            fixed (byte* ptr = buf)
            {
                _ = NativeCapi.EngineLastError(_engine.DangerousGetHandle(), ptr, required, out _);
            }
            return Encoding.UTF8.GetString(buf, 0, Math.Max(0, buf.Length - 1));
        }
    }

    /// <summary>
    /// Parse and execute any canonical SPICE3f5 / BSIM3 / BSIM4 / BJT / JFET / OSDI deck
    /// completely in-process through libspice_capi (zero external processes).
    /// </summary>
    public Task<ResultManifestIr> RunSpiceDeckAsync(
        string caseId,
        string spiceNetlist,
        AnalysisKind analysis,
        SpiceDeckExecutionOptions? deckOptions = null,
        CancellationToken cancellationToken = default)
    {
        cancellationToken.ThrowIfCancellationRequested();
        var parseStatus = NativeCapi.CircuitParseSpice(
            _engine.DangerousGetHandle(),
            spiceNetlist,
            deckOptions?.BaseDirectory,
            out var circuitHandle);

        if (parseStatus != 0 || circuitHandle == nint.Zero)
        {
            var err = QueryLastError();
            return Task.FromResult(new ResultManifestIr(
                caseId, BackendId, RunTerminalStatus.Failed, false, [],
                "parse_failed", string.IsNullOrEmpty(err) ? $"spice_circuit_parse_spice failed ({parseStatus})." : err));
        }

        try
        {
            var opts = deckOptions?.NumericOptions ?? new Dictionary<string, double>();
            return Task.FromResult(ExecuteCircuitHandle(
                caseId,
                circuitHandle,
                analysis,
                opts,
                deckOptions?.SweepSourceId,
                deckOptions?.NoiseOutPositive,
                deckOptions?.NoiseOutNegative ?? "0",
                deckOptions?.NoiseInputSourceId,
                deckOptions?.SParamPorts));
        }
        finally
        {
            NativeCapi.CircuitDestroy(circuitHandle);
        }
    }

    public Task<ResultManifestIr> RunAsync(
        SimulationRequestIr request,
        CancellationToken cancellationToken = default)
    {
        cancellationToken.ThrowIfCancellationRequested();
        var validationErrors = DeviceRegistry.Default.ValidateCircuit(request.Circuit);
        if (validationErrors.Count > 0)
        {
            return Task.FromResult(new ResultManifestIr(
                request.CaseId, BackendId, RunTerminalStatus.Failed, false, [],
                "invalid_circuit", string.Join("; ", validationErrors.Select(e => $"{e.Code}: {e.Message}"))));
        }

        var createStatus = NativeCapi.CircuitCreate(request.Circuit.Name, out var circuitHandle);
        if (createStatus != 0 || circuitHandle == nint.Zero)
        {
            return Task.FromResult(new ResultManifestIr(
                request.CaseId, BackendId, RunTerminalStatus.Failed, false, [],
                "create_failed", $"spice_circuit_create failed ({createStatus})."));
        }

        try
        {
            foreach (var dev in request.Circuit.Devices)
            {
                int addStatus = dev.KindId switch
                {
                    "spice.resistor" => NativeCapi.AddResistor(
                        circuitHandle, dev.Id, dev.PinConnections["p"], dev.PinConnections["n"], dev.Parameters["ohms"]),
                    "spice.capacitor" => NativeCapi.AddCapacitor(
                        circuitHandle, dev.Id, dev.PinConnections["p"], dev.PinConnections["n"], dev.Parameters["farads"],
                        dev.Parameters.ContainsKey("ic_volts") ? 1 : 0,
                        dev.Parameters.GetValueOrDefault("ic_volts", 0.0)),
                    "spice.inductor" => NativeCapi.AddInductor(
                        circuitHandle, dev.Id, dev.PinConnections["p"], dev.PinConnections["n"], dev.Parameters["henries"],
                        dev.Parameters.ContainsKey("ic_amps") ? 1 : 0,
                        dev.Parameters.GetValueOrDefault("ic_amps", 0.0)),
                    "spice.vsrc" => AddSource(circuitHandle, isVoltage: true, dev, dev.PinConnections["p"], dev.PinConnections["n"]),
                    "spice.isrc" => AddSource(circuitHandle, isVoltage: false, dev, dev.PinConnections["p"], dev.PinConnections["n"]),
                    "spice.vccs" => NativeCapi.AddVccs(
                        circuitHandle, dev.Id, dev.PinConnections["p"], dev.PinConnections["n"],
                        dev.PinConnections["cp"], dev.PinConnections["cn"], dev.Parameters["siemens"]),
                    "spice.vcvs" => NativeCapi.AddVcvs(
                        circuitHandle, dev.Id, dev.PinConnections["p"], dev.PinConnections["n"],
                        dev.PinConnections["cp"], dev.PinConnections["cn"], dev.Parameters["gain"]),
                    "spice.diode" => NativeCapi.AddDiode(
                        circuitHandle, dev.Id, dev.PinConnections["p"], dev.PinConnections["n"],
                        dev.Parameters.GetValueOrDefault("is_amps", 1e-14),
                        dev.Parameters.GetValueOrDefault("n_emission", 1.0),
                        dev.Parameters.GetValueOrDefault("cjo_farads", 0.0)),
                    _ => 4
                };
                if (addStatus != 0)
                {
                    return Task.FromResult(new ResultManifestIr(
                        request.CaseId, BackendId, RunTerminalStatus.Failed, false, [],
                        "device_add_failed", $"Failed adding {dev.Id} ({dev.KindId}), status {addStatus}."));
                }
            }

            var opts = request.Options ?? new Dictionary<string, double>();
            return Task.FromResult(ExecuteCircuitHandle(
                request.CaseId,
                circuitHandle,
                request.Analysis,
                opts,
                request.SweepSourceId,
                noiseOutP: null,
                noiseOutN: "0",
                noiseInSrc: request.SweepSourceId,
                spPorts: null));
        }
        finally
        {
            NativeCapi.CircuitDestroy(circuitHandle);
        }
    }

    private ResultManifestIr ExecuteCircuitHandle(
        string caseId,
        nint circuitHandle,
        AnalysisKind analysis,
        IReadOnlyDictionary<string, double> opts,
        string? sweepSourceId,
        string? noiseOutP,
        string noiseOutN,
        string? noiseInSrc,
        IReadOnlyList<(string NodeP, string NodeN)>? spPorts)
    {
        nint resultHandle;
        int runStatus;
        var eng = _engine.DangerousGetHandle();

        switch (analysis)
        {
            case AnalysisKind.OperatingPoint:
                runStatus = NativeCapi.RunOp(eng, circuitHandle, backend: 0, out resultHandle);
                break;

            case AnalysisKind.DcSweep:
            {
                var src = sweepSourceId ?? "V1";
                var start = opts.GetValueOrDefault("start", 0.0);
                var stop = opts.GetValueOrDefault("stop", 1.0);
                var step = opts.GetValueOrDefault("step", 0.1);
                runStatus = NativeCapi.RunDcSweep(eng, circuitHandle, backend: 0, src, start, stop, step, out resultHandle);
                break;
            }

            case AnalysisKind.Ac:
            {
                var freqs = BuildFrequencies(opts);
                unsafe
                {
                    fixed (double* fPtr = freqs)
                    {
                        runStatus = NativeCapi.RunAc(eng, circuitHandle, backend: 0, fPtr, (nuint)freqs.Length, out resultHandle);
                    }
                }
                break;
            }

            case AnalysisKind.Transient:
            {
                var step = opts.GetValueOrDefault("step_s", 1e-6);
                var stop = opts.GetValueOrDefault("stop_s", 1e-3);
                var methodVal = opts.GetValueOrDefault("method", 1.0);
                var method = methodVal < 0.5 ? 0 : (methodVal > 1.5 ? 2 : 1); // 0=BE, 1=Trap, 2=BDF2
                var startup = opts.GetValueOrDefault("uic", 0.0) > 0.5 ? 1 : 0;
                runStatus = NativeCapi.RunTransient(eng, circuitHandle, backend: 0, step, stop, method, startup, out resultHandle);
                break;
            }

            case AnalysisKind.Noise:
            {
                var freqs = BuildFrequencies(opts);
                var outP = noiseOutP ?? "out";
                var inSrc = noiseInSrc ?? sweepSourceId ?? "V1";
                var tempK = opts.GetValueOrDefault("temperature_k", 300.15);
                unsafe
                {
                    fixed (double* fPtr = freqs)
                    {
                        runStatus = NativeCapi.RunNoise(
                            eng, circuitHandle, backend: 0, outP, noiseOutN, inSrc,
                            fPtr, (nuint)freqs.Length, tempK, out resultHandle);
                    }
                }
                break;
            }

            case AnalysisKind.HarmonicBalance:
            {
                var f0 = opts.GetValueOrDefault("fundamental_hz", 1.0e6);
                var harmonics = (nuint)Math.Max(1, Math.Round(opts.GetValueOrDefault("harmonics", 7.0)));
                runStatus = NativeCapi.RunHb(eng, circuitHandle, backend: 0, f0, harmonics, out resultHandle);
                break;
            }

            case AnalysisKind.PeriodicSteadyState:
            {
                var f0 = opts.GetValueOrDefault("fundamental_hz", 1.0e6);
                var steps = (nuint)Math.Max(8, Math.Round(opts.GetValueOrDefault("steps_per_period", 64.0)));
                var method = opts.GetValueOrDefault("method", 0.0) < 0.5 ? 0 : 1;
                runStatus = NativeCapi.RunPss(eng, circuitHandle, backend: 0, f0, steps, method, out resultHandle);
                break;
            }

            case AnalysisKind.SParameters:
            {
                var ports = spPorts ?? [("p1", "0"), ("p2", "0")];
                var freqs = BuildFrequencies(opts);
                var z0 = opts.GetValueOrDefault("z0_ohms", 50.0);
                var pPtrs = new nint[ports.Count];
                var nPtrs = new nint[ports.Count];
                try
                {
                    for (int i = 0; i < ports.Count; ++i)
                    {
                        pPtrs[i] = Marshal.StringToCoTaskMemUTF8(ports[i].NodeP);
                        nPtrs[i] = Marshal.StringToCoTaskMemUTF8(ports[i].NodeN);
                    }
                    unsafe
                    {
                        fixed (nint* pp = pPtrs)
                        fixed (nint* pn = nPtrs)
                        fixed (double* fPtr = freqs)
                        {
                            runStatus = NativeCapi.RunSp(
                                eng, circuitHandle, backend: 0,
                                pp, pn, (nuint)ports.Count, z0,
                                fPtr, (nuint)freqs.Length, out resultHandle);
                        }
                    }
                }
                finally
                {
                    for (int i = 0; i < ports.Count; ++i)
                    {
                        if (pPtrs[i] != nint.Zero) Marshal.FreeCoTaskMem(pPtrs[i]);
                        if (nPtrs[i] != nint.Zero) Marshal.FreeCoTaskMem(nPtrs[i]);
                    }
                }
                break;
            }

            default:
                return new ResultManifestIr(
                    caseId, BackendId, RunTerminalStatus.Failed, false, [],
                    "unsupported", $"NativeCppBackend does not support {analysis}.");
        }

        if (runStatus != 0 || resultHandle == nint.Zero)
        {
            var err = QueryLastError();
            return new ResultManifestIr(
                caseId, BackendId, RunTerminalStatus.Failed, false, [],
                "solve_failed",
                string.IsNullOrEmpty(err) ? $"Native C++20 solve failed with status {runStatus}." : err);
        }

        try
        {
            return ReadResultManifest(caseId, analysis, resultHandle);
        }
        finally
        {
            NativeCapi.ResultDestroy(resultHandle);
        }
    }

    private static int AddSource(nint circuitHandle, bool isVoltage, DeviceInstanceIr dev, string p, string n)
    {
        var dcKey = isVoltage ? "dc_volts" : "dc_amps";
        var dc = dev.Parameters.GetValueOrDefault(dcKey, 0.0);
        var acMag = dev.Parameters.GetValueOrDefault("ac_mag", 0.0);
        var acPhaseRad = dev.Parameters.GetValueOrDefault("ac_phase_deg", 0.0) * Math.PI / 180.0;
        var acRe = acMag * Math.Cos(acPhaseRad);
        var acIm = acMag * Math.Sin(acPhaseRad);
        return isVoltage
            ? NativeCapi.AddVoltageSource(circuitHandle, dev.Id, p, n, dc, acRe, acIm)
            : NativeCapi.AddCurrentSource(circuitHandle, dev.Id, p, n, dc, acRe, acIm);
    }

    private static double[] BuildFrequencies(IReadOnlyDictionary<string, double> opts)
    {
        var fStart = opts.GetValueOrDefault("f_start_hz", 10.0);
        var fStop = opts.GetValueOrDefault("f_stop_hz", 1.0e6);
        var ptsPerDec = (int)Math.Max(1, Math.Round(opts.GetValueOrDefault("points_per_decade", 10.0)));
        if (fStop <= fStart) return [fStart];

        var decades = Math.Log10(fStop / fStart);
        var total = Math.Max(1, (int)Math.Ceiling(decades * ptsPerDec));
        var list = new List<double>(total + 1);
        for (int i = 0; i <= total; ++i)
        {
            var f = fStart * Math.Pow(10.0, (double)i / ptsPerDec);
            if (f > fStop * (1.0 + 1e-12)) break;
            list.Add(Math.Min(f, fStop));
        }
        return list.ToArray();
    }

    private ResultManifestIr ReadResultManifest(string caseId, AnalysisKind analysis, nint resultHandle)
    {
        _ = NativeCapi.ResultSignalCount(resultHandle, out var sigCountN);
        _ = NativeCapi.ResultSampleCount(resultHandle, out var sampleCountN);
        _ = NativeCapi.ResultIsComplex(resultHandle, out var isComplexInt);
        int sigCount = checked((int)sigCountN);
        int sampleCount = checked((int)sampleCountN);
        bool isComplex = isComplexInt != 0;

        var signals = new List<SignalDescriptor>(sigCount);
        for (int i = 0; i < sigCount; ++i)
        {
            _ = NativeCapi.ResultSignalName(resultHandle, (nuint)i, out var namePtr);
            var name = Marshal.PtrToStringUTF8(namePtr) ?? $"sig_{i}";
            var isCurrent = name.StartsWith("i(", StringComparison.OrdinalIgnoreCase);
            var isSParam = name.StartsWith("S", StringComparison.Ordinal) && name.Length >= 3 && char.IsDigit(name[1]);
            var quantity = isSParam ? "s_param" : (isCurrent ? "current" : "voltage");
            var unit = isSParam ? "" : (isCurrent ? "A" : "V");
            signals.Add(new SignalDescriptor(name, quantity, unit, isComplex));
        }

        double[] axis = new double[sampleCount];
        unsafe
        {
            if (NativeCapi.ResultAxisData(resultHandle, out var axisPtr) == 0 && axisPtr != null)
            {
                new ReadOnlySpan<double>(axisPtr, sampleCount).CopyTo(axis);
            }
        }

        if (isComplex)
        {
            var map = new Dictionary<string, IReadOnlyList<ComplexSample>>(StringComparer.OrdinalIgnoreCase);
            unsafe
            {
                if (NativeCapi.ResultComplexData(resultHandle, out var cPtr) == 0 && cPtr != null)
                {
                    var span = new ReadOnlySpan<double>(cPtr, 2 * sampleCount * sigCount);
                    for (int s = 0; s < sigCount; ++s)
                    {
                        var vals = new ComplexSample[sampleCount];
                        for (int k = 0; k < sampleCount; ++k)
                        {
                            int baseIdx = 2 * (k * sigCount + s);
                            vals[k] = new ComplexSample(span[baseIdx], span[baseIdx + 1]);
                        }
                        map[signals[s].Id] = vals;
                    }
                }
            }
            return new ResultManifestIr(
                caseId, BackendId, RunTerminalStatus.Succeeded, Complete: true, Signals: signals,
                ComplexData: new ComplexSeriesIr("frequency", "Hz", axis, map));
        }
        else
        {
            var map = new Dictionary<string, IReadOnlyList<double>>(StringComparer.OrdinalIgnoreCase);
            unsafe
            {
                if (NativeCapi.ResultRealData(resultHandle, out var rPtr) == 0 && rPtr != null)
                {
                    var span = new ReadOnlySpan<double>(rPtr, sampleCount * sigCount);
                    for (int s = 0; s < sigCount; ++s)
                    {
                        var vals = new double[sampleCount];
                        for (int k = 0; k < sampleCount; ++k)
                        {
                            vals[k] = span[k * sigCount + s];
                        }
                        map[signals[s].Id] = vals;
                    }
                }
            }
            var (axisName, axisUnit) = analysis switch
            {
                AnalysisKind.Transient or AnalysisKind.PeriodicSteadyState => ("time", "s"),
                AnalysisKind.DcSweep => ("sweep", "V"),
                AnalysisKind.Noise => ("frequency", "Hz"),
                _ => ("index", "")
            };
            return new ResultManifestIr(
                caseId, BackendId, RunTerminalStatus.Succeeded, Complete: true, Signals: signals,
                RealData: new RealSeriesIr(axisName, axisUnit, axis, map));
        }
    }

    /// <summary>
    /// Inspects a SPICE netlist via the native C++26 advisor to recommend an interactive
    /// transient timestep, stop window, fastest feature timescale, and symmetric-oscillator kick hint.
    /// </summary>
    public AutoTimestepAdvice RecommendAutoTimestep(string spiceNetlist, string? baseDir = null)
    {
        if (string.IsNullOrWhiteSpace(spiceNetlist))
            throw new ArgumentException("Netlist must not be empty.", nameof(spiceNetlist));

        int pStatus = NativeCapi.CircuitParseSpice(_engine.DangerousGetHandle(), spiceNetlist, baseDir, out var ckt);
        if (pStatus != 0 || ckt == nint.Zero)
        {
            throw new InvalidOperationException($"spice_circuit_parse_spice failed ({pStatus}): {QueryLastError()}");
        }
        try
        {
            unsafe
            {
                var buf = new byte[512];
                fixed (byte* ptr = buf)
                {
                    int st = NativeCapi.AutoTimestep(
                        _engine.DangerousGetHandle(), ckt,
                        out double stepS, out double stopS, out double fastestS, out int oscHint,
                        ptr, (nuint)buf.Length);
                    if (st != 0)
                    {
                        throw new InvalidOperationException($"spice_auto_timestep failed ({st}): {QueryLastError()}");
                    }
                    int len = Array.IndexOf(buf, (byte)0);
                    string reason = Encoding.UTF8.GetString(buf, 0, len < 0 ? buf.Length : len);
                    return new AutoTimestepAdvice(stepS, stopS, fastestS, oscHint != 0, reason);
                }
            }
        }
        finally
        {
            NativeCapi.CircuitDestroy(ckt);
        }
    }

    /// <summary>
    /// Creates a state-preserving C++26 interactive live simulation session for a SPICE netlist.
    /// </summary>
    public NativeLiveSession CreateLiveSession(
        string spiceNetlist,
        string? baseDir = null,
        int method = 1,
        int startup = 0)
    {
        if (string.IsNullOrWhiteSpace(spiceNetlist))
            throw new ArgumentException("Netlist must not be empty.", nameof(spiceNetlist));

        int pStatus = NativeCapi.CircuitParseSpice(_engine.DangerousGetHandle(), spiceNetlist, baseDir, out var ckt);
        if (pStatus != 0 || ckt == nint.Zero)
        {
            throw new InvalidOperationException($"spice_circuit_parse_spice failed ({pStatus}): {QueryLastError()}");
        }
        try
        {
            int status = NativeCapi.LiveCreate(_engine.DangerousGetHandle(), ckt, 0, method, startup, out var session);
            if (status != 0 || session == nint.Zero)
            {
                throw new InvalidOperationException($"spice_live_create failed ({status}): {QueryLastError()}");
            }
            return new NativeLiveSession(this, _engine, session);
        }
        finally
        {
            NativeCapi.CircuitDestroy(ckt);
        }
    }

    internal ResultManifestIr ReadResultHandleForLive(string caseId, nint resultHandle) =>
        ReadResultManifest(caseId, AnalysisKind.Transient, resultHandle);

    /// <summary>
    /// Runs native C++26 Shift-Invert + Francis Double-Shift QR Pole-Zero (<c>.PZ</c>) analysis
    /// in-process and returns JSON with <c>poles</c>, <c>zeros</c>, <c>out_node</c>, and <c>stable</c>.
    /// </summary>
    public string RunPoleZeroJson(
        string spiceNetlist,
        string? outPosNode = null,
        string? outNegNode = "0",
        string? inputSourceId = null,
        string? baseDir = null)
    {
        if (string.IsNullOrWhiteSpace(spiceNetlist))
            throw new ArgumentException("Netlist must not be empty.", nameof(spiceNetlist));

        int pStatus = NativeCapi.CircuitParseSpice(_engine.DangerousGetHandle(), spiceNetlist, baseDir, out var ckt);
        if (pStatus != 0 || ckt == nint.Zero)
        {
            throw new InvalidOperationException($"spice_circuit_parse_spice failed ({pStatus}): {QueryLastError()}");
        }
        try
        {
            int cap = 16384;
            for (int attempt = 0; attempt < 4; ++attempt)
            {
                var buf = new byte[cap];
                unsafe
                {
                    fixed (byte* ptr = buf)
                    {
                        int st = NativeCapi.RunPzJson(
                            _engine.DangerousGetHandle(),
                            ckt,
                            outPosNode,
                            outNegNode,
                            inputSourceId,
                            ptr,
                            (nuint)buf.Length);
                        if (st == 0)
                        {
                            int len = Array.IndexOf(buf, (byte)0);
                            return Encoding.UTF8.GetString(buf, 0, len < 0 ? buf.Length : len);
                        }
                        if (st == 3)
                        {
                            cap *= 4;
                            continue;
                        }
                        throw new InvalidOperationException($"spice_run_pz_json failed ({st}): {QueryLastError()}");
                    }
                }
            }
            throw new InvalidOperationException("Pole-Zero JSON exceeded maximum buffer size.");
        }
        finally
        {
            NativeCapi.CircuitDestroy(ckt);
        }
    }

    public string RunSpJson(
        string spiceNetlist,
        string portNodesCsv,
        double fStartHz,
        double fStopHz,
        int numPoints = 81,
        bool logSweep = true,
        double z0Ohms = 50.0,
        string? baseDir = null)
    {
        if (string.IsNullOrWhiteSpace(spiceNetlist))
            throw new ArgumentException("Netlist must not be empty.", nameof(spiceNetlist));
        if (string.IsNullOrWhiteSpace(portNodesCsv))
            throw new ArgumentException("Port list must not be empty.", nameof(portNodesCsv));

        int pStatus = NativeCapi.CircuitParseSpice(_engine.DangerousGetHandle(), spiceNetlist, baseDir, out var ckt);
        if (pStatus != 0 || ckt == nint.Zero)
        {
            throw new InvalidOperationException($"spice_circuit_parse_spice failed ({pStatus}): {QueryLastError()}");
        }
        try
        {
            int cap = 16384;
            for (int attempt = 0; attempt < 4; ++attempt)
            {
                var buf = new byte[cap];
                unsafe
                {
                    fixed (byte* ptr = buf)
                    {
                        int st = NativeCapi.RunSpJson(
                            _engine.DangerousGetHandle(),
                            ckt,
                            portNodesCsv,
                            fStartHz,
                            fStopHz,
                            (nuint)Math.Clamp(numPoints, 2, 512),
                            logSweep ? 1 : 0,
                            z0Ohms,
                            ptr,
                            (nuint)buf.Length);
                        if (st == 0)
                        {
                            int len = Array.IndexOf(buf, (byte)0);
                            return Encoding.UTF8.GetString(buf, 0, len < 0 ? buf.Length : len);
                        }
                        if (st == 5)
                        {
                            cap *= 4;
                            continue;
                        }
                        throw new InvalidOperationException($"spice_run_sp_json failed ({st}): {QueryLastError()}");
                    }
                }
            }
            throw new InvalidOperationException("S-parameter JSON exceeded maximum buffer size.");
        }
        finally
        {
            NativeCapi.CircuitDestroy(ckt);
        }
    }

    public string RunHbJson(
        string spiceNetlist,
        double fundamentalHz,
        int harmonics = 7,
        string? outSignal = null,
        string? baseDir = null)
    {
        if (string.IsNullOrWhiteSpace(spiceNetlist))
            throw new ArgumentException("Netlist must not be empty.", nameof(spiceNetlist));

        int pStatus = NativeCapi.CircuitParseSpice(_engine.DangerousGetHandle(), spiceNetlist, baseDir, out var ckt);
        if (pStatus != 0 || ckt == nint.Zero)
        {
            throw new InvalidOperationException($"spice_circuit_parse_spice failed ({pStatus}): {QueryLastError()}");
        }
        try
        {
            int cap = 16384;
            for (int attempt = 0; attempt < 4; ++attempt)
            {
                var buf = new byte[cap];
                unsafe
                {
                    fixed (byte* ptr = buf)
                    {
                        int st = NativeCapi.RunHbJson(
                            _engine.DangerousGetHandle(),
                            ckt,
                            fundamentalHz,
                            (nuint)Math.Clamp(harmonics, 1, 31),
                            outSignal,
                            ptr,
                            (nuint)buf.Length);
                        if (st == 0)
                        {
                            int len = Array.IndexOf(buf, (byte)0);
                            return Encoding.UTF8.GetString(buf, 0, len < 0 ? buf.Length : len);
                        }
                        if (st == 5)
                        {
                            cap *= 4;
                            continue;
                        }
                        throw new InvalidOperationException($"spice_run_hb_json failed ({st}): {QueryLastError()}");
                    }
                }
            }
            throw new InvalidOperationException("Harmonic Balance JSON exceeded maximum buffer size.");
        }
        finally
        {
            NativeCapi.CircuitDestroy(ckt);
        }
    }

    public (bool Valid, string Json) VerifyModelPackJson(string packDir, string trustedPubkeyHex)
    {
        if (string.IsNullOrWhiteSpace(packDir))
            throw new ArgumentException("Model pack directory must not be empty.", nameof(packDir));
        if (string.IsNullOrWhiteSpace(trustedPubkeyHex))
            throw new ArgumentException("Trusted public key hex must not be empty.", nameof(trustedPubkeyHex));

        int cap = 16384;
        for (int attempt = 0; attempt < 4; ++attempt)
        {
            var buf = new byte[cap];
            unsafe
            {
                fixed (byte* ptr = buf)
                {
                    int st = NativeCapi.VerifyModelPackJson(packDir, trustedPubkeyHex, ptr, (nuint)buf.Length);
                    if (st == 0 || st == 1)
                    {
                        int len = Array.IndexOf(buf, (byte)0);
                        string json = Encoding.UTF8.GetString(buf, 0, len < 0 ? buf.Length : len);
                        return (st == 0, json);
                    }
                    if (st == 5)
                    {
                        cap *= 4;
                        continue;
                    }
                    throw new InvalidOperationException($"spice_verify_model_pack_json failed ({st}).");
                }
            }
        }
        throw new InvalidOperationException("Model pack verification JSON exceeded maximum buffer size.");
    }

    public void Dispose() => _engine.Dispose();
}

/// <summary>
/// Auto-timestep recommendation returned by the C++26 source/time-constant analyzer.
/// </summary>
public sealed record AutoTimestepAdvice(
    double StepS,
    double StopS,
    double FastestFeatureS,
    bool SymmetricOscillatorHint,
    string Reason);

/// <summary>
/// Result of hot-swapping an edited circuit into a running <see cref="NativeLiveSession"/>.
/// </summary>
public sealed record LiveHotSwapInfo(
    int PreservedNodes,
    int PreservedBranches);

/// <summary>
/// Managed wrapper over a native C++26 state-preserving interactive live simulation session.
/// </summary>
public sealed class NativeLiveSession : IDisposable
{
    private readonly NativeCppBackend _owner;
    private readonly NativeEngineHandle _engine;
    private nint _session;
    private bool _disposed;

    internal NativeLiveSession(NativeCppBackend owner, NativeEngineHandle engine, nint session)
    {
        _owner = owner;
        _engine = engine;
        _session = session;
    }

    public ResultManifestIr Step(double dtS, int stepCount = 16, string caseId = "live_step")
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        int status = NativeCapi.LiveStep(_engine.DangerousGetHandle(), _session, dtS, (nuint)Math.Max(1, stepCount), out var res);
        if (status != 0 || res == nint.Zero)
        {
            throw new InvalidOperationException($"spice_live_step failed ({status}): {_owner.QueryLastError()}");
        }
        try
        {
            return _owner.ReadResultHandleForLive(caseId, res);
        }
        finally
        {
            NativeCapi.ResultDestroy(res);
        }
    }

    public LiveHotSwapInfo UpdateNetlist(string newSpiceNetlist, string? baseDir = null)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        int pStatus = NativeCapi.CircuitParseSpice(_engine.DangerousGetHandle(), newSpiceNetlist, baseDir, out var ckt);
        if (pStatus != 0 || ckt == nint.Zero)
        {
            throw new InvalidOperationException($"spice_circuit_parse_spice failed ({pStatus}): {_owner.QueryLastError()}");
        }
        try
        {
            int status = NativeCapi.LiveUpdateCircuit(
                _engine.DangerousGetHandle(), _session, ckt, out var nodes, out var branches);
            if (status != 0)
            {
                throw new InvalidOperationException($"spice_live_update_circuit failed ({status}): {_owner.QueryLastError()}");
            }
            return new LiveHotSwapInfo((int)nodes, (int)branches);
        }
        finally
        {
            NativeCapi.CircuitDestroy(ckt);
        }
    }

    public void Reset()
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        int status = NativeCapi.LiveReset(_engine.DangerousGetHandle(), _session);
        if (status != 0)
        {
            throw new InvalidOperationException($"spice_live_reset failed ({status}): {_owner.QueryLastError()}");
        }
    }

    public string GetPowerLedgerJson()
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        int cap = 16384;
        for (int attempt = 0; attempt < 4; ++attempt)
        {
            var buf = new byte[cap];
            unsafe
            {
                fixed (byte* ptr = buf)
                {
                    int st = NativeCapi.LivePowerLedgerJson(_session, ptr, (nuint)buf.Length);
                    if (st == 0)
                    {
                        int len = Array.IndexOf(buf, (byte)0);
                        return Encoding.UTF8.GetString(buf, 0, len < 0 ? buf.Length : len);
                    }
                    if (st == 3)
                    {
                        cap *= 4;
                        continue;
                    }
                    throw new InvalidOperationException($"spice_live_power_ledger_json failed ({st}).");
                }
            }
        }
        throw new InvalidOperationException("Power ledger JSON exceeded maximum buffer size.");
    }

    /// <summary>
    /// Serializes the exact solver state (time, history vectors x_prev/x_prev2/f_prev/q_prev/q_prev2,
    /// step counters, and signal mapping) to a deterministic <c>spice-v2.checkpoint.v1</c> JSON document.
    /// </summary>
    public string SaveCheckpointJson()
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        int cap = 32768;
        for (int attempt = 0; attempt < 6; ++attempt)
        {
            var buf = new byte[cap];
            unsafe
            {
                fixed (byte* ptr = buf)
                {
                    int st = NativeCapi.LiveSaveCheckpointJson(
                        _session,
                        ptr,
                        (nuint)buf.Length);
                    if (st == 0)
                    {
                        int len = Array.IndexOf(buf, (byte)0);
                        return Encoding.UTF8.GetString(buf, 0, len < 0 ? buf.Length : len);
                    }
                    if (st == 3)
                    {
                        cap *= 4;
                        continue;
                    }
                    throw new InvalidOperationException(
                        $"spice_live_save_checkpoint_json failed ({st}): {_owner.QueryLastError()}");
                }
            }
        }
        throw new InvalidOperationException("Checkpoint JSON exceeded maximum buffer size.");
    }

    /// <summary>
    /// Restores solver state from a <c>spice-v2.checkpoint.v1</c> JSON checkpoint produced by
    /// <see cref="SaveCheckpointJson"/> or <c>spice_v2_cli run --checkpoint</c>.
    /// </summary>
    public void LoadCheckpointJson(string checkpointJson)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        ArgumentException.ThrowIfNullOrWhiteSpace(checkpointJson);
        byte[] utf8 = Encoding.UTF8.GetBytes(checkpointJson + "\0");
        unsafe
        {
            fixed (byte* ptr = utf8)
            {
                int st = NativeCapi.LiveLoadCheckpointJson(_engine.DangerousGetHandle(), _session, ptr);
                if (st != 0)
                {
                    throw new InvalidOperationException(
                        $"spice_live_load_checkpoint_json failed ({st}): {_owner.QueryLastError()}");
                }
            }
        }
    }

    public void Dispose()
    {
        if (!_disposed && _session != nint.Zero)
        {
            NativeCapi.LiveDestroy(_session);
            _session = nint.Zero;
            _disposed = true;
        }
    }
}
