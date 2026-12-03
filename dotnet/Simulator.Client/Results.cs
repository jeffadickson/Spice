namespace Simulator.Client;
/// <summary>Stable machine error class and human-readable native diagnostic; neither implies a successful result.</summary>
public sealed record SimulationError(string Code,string Message);
/// <summary>Host-owned materialized result; no borrowed native pointers or hidden waveform interpolation.</summary>
public sealed record ResultManifest(string SchemaVersion, string CaseId, string Status, bool Complete,
    SignalInfo[] Signals, RealSample[] Samples, AcSample[] AcSamples, MeasurementValue[] Measurements,
    AssertionValue[] Assertions, IntegrationInfo? Integration, BackendInfo Backend, string RequestSha256, PowerInfo? DcPower=null,
    NewtonInfo? Newton=null, ConsistencyInfo? Consistency=null, DiagnosticInfo[]? Diagnostics=null)
{
    /// <summary>Optional resistor noise spectrum and RMS totals; absent for other analyses and older engines.</summary>
    public NoiseInfo? Noise {get;init;}
    /// <summary>Optional output-only query states and algebraic accounting, separate from accepted integration samples.</summary>
    public OutputObservations? Observations {get;init;}
}
/// <summary>Accepted nonlinear convergence evidence; absent for linear analyses.
/// Iterations and DampedSteps describe the final stage. LinearSolves includes
/// all real correction calls across accepted/rejected recovery stages.</summary>
public sealed record NewtonInfo(int Iterations, double ResidualInf, int DampedSteps, double UpdateInf = 0,
    int LinearSolves = 0, ContinuationInfo? Continuation = null, double? GminSiemens = null,
    GminContinuationInfo? GminContinuation = null);
/// <summary>Ordered regularized warm starts and explicit evidence that the returned state removed Gmin.</summary>
public sealed record GminContinuationInfo(GminContinuationStageInfo[] Stages, bool FinalUnregularized);
/// <summary>One accepted shunt conductance in siemens, with its iteration count and residual infinity norm.</summary>
public sealed record GminContinuationStageInfo(double GminSiemens, int Iterations, double ResidualInf);
/// <summary>Aggregate evidence for an opt-in bounded DC source-stepping solve.</summary>
public sealed record ContinuationInfo(int AcceptedStages, int RejectedStages, ContinuationStageInfo[] Stages);
/// <summary>One accepted independent-source scale in a continuation solve.</summary>
public sealed record ContinuationStageInfo(double SourceScale, int Iterations, double ResidualInf,
    double UpdateInf, int DampedSteps);
/// <summary>Signed absorbed device power and independent balance/absolute-scale sums, all in watts.</summary>
public sealed record PowerInfo(DevicePower[] Devices,double SumAbsorbedW,double SumAbsoluteW);
/// <summary>Device identity and absorbed watts; a source delivering energy has negative absorbed power.</summary>
public sealed record DevicePower(string Id,double AbsorbedW);
/// <summary>Column identity, physical quantity and SI unit shared by all ordered sample vectors.</summary>
public sealed record SignalInfo(string Id, string Quantity, string Unit);
/// <summary>Recorded time in seconds and a value for each signal descriptor, without hidden interpolation.</summary>
public sealed record RealSample(double TimeS, double[] Values);
/// <summary>Real and imaginary parts of one complex phasor in its signal's declared unit.</summary>
public sealed record ComplexValue(double Real, double Imag);
/// <summary>Frequency in hertz and ordered complex signal values around the declared bias.</summary>
public sealed record AcSample(double FrequencyHz, ComplexValue[] Values);
/// <summary>Scalar measurement outcome; unavailable values retain a reason and are never silently zero.</summary>
public sealed record MeasurementValue(string Id, string Signal, string Unit, string Status, double? Value, string? Reason);
/// <summary>Bound-check outcome linked to a measurement, with an explicit failure/unavailable reason.</summary>
public sealed record AssertionValue(string Id, string Measurement, string Outcome, string? Reason);
/// <summary>Accepted/rejected integration work and factor reuse; MaxAcceptedError is the controller's scaled error only when LTE was evaluated; IterationPolicy.LteEvaluated=false means its zero value is not an LTE measurement. Legacy omitted policy metadata leaves LTE validity unknown. Optional InitialNewton retains actual nonlinear time-zero recovery evidence separately from transient step work.</summary>
/// <remarks>BackwardEulerRestarts records accepted subinterval endpoints for nonlinear startup/corners and opted-in linear storage restarts. Consumers must use those actual methods when reconstructing currents or auditing histories.</remarks>
public sealed record IntegrationInfo(string Method, string Initialization, int AcceptedSteps, int RejectedSteps,
    int Attempts, double MaxAcceptedError, int LinearSolves, int PreparedFactors, int PreparedReuses, NewtonInfo? InitialNewton = null,
    double[]? BackwardEulerRestarts = null, double? EffectiveCurrentAbsoluteTolerance = null,
    int? RetainedMidpoints = null, int? FailedNonlinearTrials = null)
{
    /// <summary>Effective controller identity; absent in older payloads, never inferred from the method.</summary>
    public string? TimeControl {get;init;}
    /// <summary>Applied constants for an explicitly qualified LTE-disabled linear iteration profile.</summary>
    public IterationPolicyInfo? IterationPolicy {get;init;}

    /// <summary>Bounded line-profile absolute-equation recoveries using the selected provider; absent when none occurred or in older engine payloads.</summary>
    public int? LineAbsoluteRecoveries {get;init;}
    /// <summary>Effective step-Newton voltage bound in volts; absent in older engine payloads.</summary>
    public double? EffectiveVoltageAbsoluteTolerance {get;init;}
    /// <summary>Whether the qualified memoryless midpoint interpolation estimate was active.</summary>
    public bool? MemorylessInterpolationControl {get;init;}
    /// <summary>Whether the bounded OP-initialized, resistively grounded RC solved-midpoint output estimate was active; absent on older engines.</summary>
    public bool? LinearRcInterpolationControl {get;init;}
    /// <summary>Extra same-provider original-equation RC solve attempts, including rejected trials; omitted/older evidence stays unknown.</summary>
    public int? LinearRcAbsoluteRecoveries {get;init;}
    /// <summary>Effective relative step-Newton bound, independently of integration-error control.</summary>
    public double? EffectiveRelativeTolerance {get;init;}
    /// <summary>Effective strict raw infinity-residual bound, absent when not requested or from older engines.</summary>
    public double? EffectiveRawResidualInfTolerance {get;init;}
}
/// <summary>Selected provider capabilities and version, without implying full numerical qualification.</summary>
public sealed record BackendInfo(string Id, string Placement, int MaxUnknowns, bool Sparse, bool Gpu,
    bool Complex, bool PreparedReal, string ProviderVersion)
{
    /// <summary>Matches stable provider identity, placement and GPU use to the explicit request selector. This identity check does not establish numerical accuracy.</summary>
    public bool MatchesRequested(string requested)=>requested switch
    {
        "lu"=>Id=="nalgebra_dense_lu_reference"&&!Gpu&&Placement=="cpu",
        "faer"=>Id=="faer_sparse_lu"&&!Gpu&&Placement=="cpu",
        "qr"=>Id=="nalgebra_dense_qr_reference"&&!Gpu&&Placement=="cpu",
        "intel"=>Id=="intel_opencl_viennacl_gmres_experimental"&&Gpu&&Placement=="gpu",
        _=>false
    };
}


/// <summary>Independent physical checks with explicit unavailable evidence and SI bounds.</summary>
public sealed record ConsistencyInfo(ConsistencyCheck[] Checks);
/// <summary>One dimensional physical discrepancy and bound; absent values preserve a not-checked reason.</summary>
public sealed record ConsistencyCheck(string Id, string Status, double? Discrepancy, double? Tolerance, string Unit, string? Reason);
/// <summary>Bounded preflight findings; warnings do not imply full topology classification.</summary>
public sealed record DiagnosticInfo(string Code, string Severity, string Subject, string Message);

/// <summary>Independent output and input-referred amplitude density, in V/sqrt(Hz) and input-unit/sqrt(Hz), respectively.</summary>
public sealed record NoiseSample(double FrequencyHz,double OutputDensity,double InputDensity);
/// <summary>Noise amplitude densities and integrated RMS totals. OutputUnit/InputUnit are the base RMS units (V and A/V); each spectrum sample uses the corresponding base unit per sqrt(Hz). Bias is the unchanged operating-point state.</summary>
public sealed record NoiseInfo(NoiseSample[] Samples,double OutputTotal,double InputTotal,string OutputUnit,string InputUnit,
    string Representation,double[] Bias,int ComplexSolves);

/// <summary>Applied linear-controller proposal constants. Counts are dimensionless; factors multiply existing step or event-span seconds. MinimumStepPolicy describes explicit precision refusal rather than a hidden physical step floor.</summary>
public sealed record IterationPolicyInfo(IterationControl Policy,int NonlinearIterationsPerStep,double GrowthFactor,
    int MinimumStepsBetweenBreakpoints,double InitialSpanFactor,double RestartSavedStepFactor,string MinimumStepPolicy)
{
    /// <summary>False explicitly denotes an unevaluated LTE estimate; omission in older records remains unknown.</summary>
    public bool? LteEvaluated {get;init;}
    /// <summary>Applied clipped-step/saved-proposal/event-span restart rule; absent in older records.</summary>
    public string? RestartRule {get;init;}
}
/// <summary>Output query rows use the unchanged Signals columns. Temporary storage injections are not public signals.</summary>
public sealed record OutputObservations(RealSample[] Samples,OutputObservationInfo Info,ConsistencyInfo Consistency);
/// <summary>Versioned storage-only interpolation provenance and separate public provider-call counts. Full-trajectory hash may include private accepted midpoints; its public counterpart is independently reproducible from Samples.</summary>
public sealed record OutputObservationInfo(string Profile,string AuditScope,string StorageInterpolation,string BackendId,
    string[] StorageNodes,int QueryCount,int EndpointReuses,int ReconstructedSamples,int LinearSolves,
    string PhysicalRequestSha256,string QueryTimesSha256,string AcceptedPublicTrajectorySha256,string AcceptedFullTrajectorySha256);