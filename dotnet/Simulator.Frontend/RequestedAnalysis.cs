using System.Collections.Immutable;
using Simulator.Client;
using Simulator.Syntax;
namespace Simulator.Frontend;
/// <summary>One original directive, with source identity, ordered requests and SI coordinate values (DC source units, Hz, or seconds).</summary>
public sealed record RequestedOperation(string Id,string Kind,SourceRange Range,ImmutableArray<SimulationRequest> Requests,ImmutableArray<double> Coordinates)
{
 /// <summary>Validated bounded PZ dispatch; its result is computed at execution and is not a Rust transport request.</summary>
 public PreparedPoleZeroAnalysis? PoleZero { get; init; }
 /// <summary>Bounded original voltage-port transfer about the actual prepared DC circuit.</summary>
 public VoltageTransfer? TransferFunction { get; init; }
 /// <summary>Selected complete default-linear sensitivity population; distinct from native point transport.</summary>
 public LinearSensitivityPlan? Sensitivity {get;init;}
 /// <summary>SI coordinate unit: V/A for DC source sweeps, Hz for AC, s for transient, absent for OP.</summary>
 public string? CoordinateUnit { get; init; }
 /// <summary>Outer DC coordinates in request order, independently identified by the source terminal voltage difference.</summary>
 public NestedDcSweep? NestedDc { get; init; }
 /// <summary>Evaluated original directive scalar arguments, in grammar order; retained for audit including transient TSTEP/TSTOP/TSTART/TMAX.</summary>
 public ImmutableArray<double> Arguments { get; init; } = [];
 /// <summary>Requested transient reporting start in seconds; the engine still integrates from zero.</summary>
 public double OutputStartS { get; init; }
 /// <summary>Exact authored reporting subset, solved as accepted integration endpoints; raw responses remain complete.</summary>
 public ImmutableArray<double> OutputTimePointsS {get;init;}=[];
 /// <summary>Retained root voltage initial conditions handled through a separate temporary public-client bias solve.</summary>
 public ImmutableArray<PreparedNodeInitialCondition> InitialConditions { get; init; } = [];
 /// <summary>Optional startup consistency solve. Temporary constraints are never part of the original transient circuit.</summary>
 public SimulationRequest? InitializationRequest { get; init; }
 /// <summary>True for a requested UIC startup with storage constraints and no physical DC bias solve.</summary>
 public bool UsesUic { get; init; }
 /// <summary>Explicit winding current hints retained from original device cards; applied only under UIC.</summary>
 public ImmutableDictionary<string,double> InductorInitialCurrents {get;init;}=ImmutableDictionary<string,double>.Empty;
 /// <summary>Optional original root control command or finite run invocation.</summary>
 public RequestedControlOrigin? ControlOrigin { get; init; }
}
/// <summary>Secondary voltage axis for a two-source DC sweep. A null terminal signal denotes ground.</summary>
public sealed record NestedDcSweep(string? NativeVoltageSignal,ImmutableArray<double> Coordinates)
{
 /// <summary>Native voltage signal at the negative terminal, subtracted from the positive terminal voltage.</summary>
 public string? NativeNegativeVoltageSignal { get; init; }
}

/// <summary>Atomic preparation: unsupported original execution semantics publish diagnostics and no partial operation plan.</summary>
public sealed record RequestedAnalysisPlan(ImmutableArray<RequestedOperation> Operations,ImmutableArray<BridgeDiagnostic> Diagnostics)
{
 /// <summary>Explicit source interpretation used in preparation, independent of native reference and integration method.</summary>
 public SourceWaveformDialect SourceWaveformDialect {get;init;}=SourceWaveformDialect.NgspiceDefault;
 /// <summary>All requested supported directives were prepared; numerical success remains separate.</summary>
 public bool Success=>!Operations.IsEmpty&&Diagnostics.IsEmpty;
 /// <summary>Explicit unexecuted output/reporting instructions; analyses and controls are never silently omitted.</summary>
 public ImmutableArray<OperatingPointOmission> Observations { get; init; } = [];
 /// <summary>Original physical circuit and observable mapping, before temporary initialization clamps.</summary>
 public BridgeResult? CircuitPreparation { get; init; }
 /// <summary>Qualified dispatch profile: deck cards, batch-selected root transient, direct control commands or finite retained-deck run.</summary>
 public string ControlProfile { get; init; } = "deck";
 /// <summary>Base operating temperature in Celsius; an explicit DC temperature sweep publishes its own per-point coordinates.</summary>
 public double OperatingTemperatureCelsius { get; init; } = 27;
 /// <summary>Bounded root scalar exports, available before any control analysis.</summary>
 public ImmutableDictionary<string,double> ControlConstants { get; init; } = ImmutableDictionary<string,double>.Empty;
 /// <summary>Explicit unexecuted control reporting, deferred suffix declarations, exit and uninvoked deck instructions.</summary>
 public ImmutableArray<OperatingPointOmission> ProgramOmissions { get; init; } = [];
}
/// <summary>Result of one independently initialized request. Transport errors remain distinct from engine response errors.</summary>
public sealed record RequestedPointResult(int Index,SimulationResponse? Response,string? TransportError)
{
 /// <summary>Separate optional initial-bias response; it is not a requested transient result.</summary>
 public SimulationResponse? InitializationResponse { get; init; }
 /// <summary>Explicit reported-window view. Response retains the full raw engine history.</summary>
 public ResultManifest? ReportedManifest { get; init; }
}
/// <summary>All points of one original directive; a failed operation publishes no partial successful responses.</summary>
public sealed record RequestedOperationResult(string Id,bool Success,ImmutableArray<RequestedPointResult> Points)
{
 /// <summary>Finite analytical root result for a requested PZ operation, absent for ordinary transport analyses.</summary>
 public PoleZeroResult? PoleZero { get; init; }
 /// <summary>Explicit voltage gain and port impedances; absent outside a requested TF operation.</summary>
 public TransferFunctionResult? TransferFunction { get; init; }
 /// <summary>Complete selected sensitivity derivative population, absent for other result kinds.</summary>
 public LinearSensitivityResult? Sensitivity {get;init;}
 /// <summary>Operation-level preparation/execution contract failure, without fabricating a native point.</summary>
 public BridgeDiagnostic? Diagnostic { get; init; }
}

/// <summary>Immutable, source-identified bounded PZ request sharing the root analysis implementation.</summary>
public sealed record PreparedPoleZeroAnalysis(BridgeResult Circuit,AnalysisSyntax Directive)
{
 /// <summary>Evaluates every requested root or returns one explicit unsupported outcome.</summary>
 public PoleZeroResult Execute()=>PoleZeroSelection.AnalyzeRequested(Circuit,Directive);
}
/// <summary>Prepares ordinary root .op/.dc/.ac/.tran cards using generated syntax and the public client contract.</summary>
public static partial class RequestedAnalysis
{
 /// <summary>Prepares bounded grids. DC uses fresh OP per point, without continuation/hysteresis guarantees; unmodeled controls and nested analyses refuse explicitly. Bounded bias IC, UIC and reporting starts are retained.</summary>
 public static RequestedAnalysisPlan Prepare(DeckSyntax syntax,int maxPoints=10000,BridgeLimits? limits=null,string backend="lu")
  =>Prepare(syntax,new RequestedPreparationOptions(),maxPoints,limits,backend);
 /// <summary>Prepares requested analyses with an explicit source convention; existing default calls remain unchanged.</summary>
 public static RequestedAnalysisPlan Prepare(DeckSyntax syntax,RequestedPreparationOptions preparation,int maxPoints=10000,BridgeLimits? limits=null,string backend="lu")
 {
  ArgumentNullException.ThrowIfNull(syntax);
  if(maxPoints is <1 or >100000)throw new ArgumentOutOfRangeException(nameof(maxPoints));
  RequestedAnalysisPlan Fail(string code,SourceRange? range)=>new([],[new(code,range)]){SourceWaveformDialect=preparation?.SourceWaveformDialect??SourceWaveformDialect.NgspiceDefault};
  if(preparation is null||!Enum.IsDefined(preparation.SourceWaveformDialect))return Fail("unsupported_source_waveform_dialect",null);
  var branches=NetlistConditionalSelection.Select(syntax);
  if(branches.Diagnostic is {} branchFailure)return Fail(branchFailure.Code,branchFailure.Range);
  syntax=branches.Syntax;
  if(syntax.Status!="accepted_structure"||syntax.Declarations is not {} catalog)return Fail("syntax_not_accepted",null);
  var forbidden=catalog.Cards.FirstOrDefault(c=>c.Kind=="extension"&&!c.Name.Equals(".tf",StringComparison.OrdinalIgnoreCase)&&OperatingPointSelection.OmissionReason(c)=="analysis_not_selected"||c.ScopeId!=0&&c.Kind is "op" or "dc" or "ac" or "tran");
  if(forbidden!=null)return Fail("unsupported_requested_program",forbidden.Range);
  var temperature=RequestedTemperaturePreparation.Prepare(catalog,limits);
  if(temperature.Diagnostic is {} temperatureError)return Fail(temperatureError.Code,temperatureError.Range);
  limits=temperature.Limits;
  var constants=BindControlConstants(catalog,out var constantError);
  if(constantError!=null)return Fail(constantError.Code,constantError.Range);
  var control=RequestedControlPreparation.Compile(catalog,constants);if(control.Diagnostic is {} controlFailure)return Fail(controlFailure.Code,controlFailure.Range);
  if(control.Directives.IsEmpty)return Fail("no_requested_analysis",null);
  if(catalog.InitialConditions.Any(ic=>ic.ScopeId!=0||!ic.Supported))return Fail("unsupported_initial_condition_profile",catalog.InitialConditions.First(ic=>ic.ScopeId!=0||!ic.Supported).Range);
  // Node .IC constrains only the non-UIC transient bias, never a DC or AC operation.
  var hasTransient=control.Directives.Any(a=>a.Analysis.Kind=="tran");
  var methodCards=catalog.Cards.Where(c=>hasTransient&&c.ScopeId==0&&c.TransientMethodOption!=null).ToArray();
  if(methodCards.Length>1)return Fail("ambiguous_transient_method",methodCards[1].Range);
  var requestedMethod=methodCards.SingleOrDefault()?.TransientMethodOption;
  var abstolCards=catalog.Cards.Where(c=>hasTransient&&c.ScopeId==0&&c.TransientAbstolOption!=null).ToArray();
  if(abstolCards.Length>1)return Fail("ambiguous_transient_abstol",abstolCards[1].Range);
  if(abstolCards.Length!=0&&control.Directives.Any(d=>d.Analysis.Kind!="tran"))
   return Fail("unsupported_mixed_abstol_analyses",abstolCards[0].Range);
  var voltageTolerance=RequestedVoltageTolerance.Prepare(catalog,hasTransient,
      control.Directives.All(d=>d.Analysis.Kind=="tran"),limits.TemperatureCelsius);
  if(voltageTolerance.Error is {} voltageError)return Fail(voltageError.Code,voltageError.Range);
  var timeint=RequestedTimeintPreparation.Prepare(catalog,hasTransient&&control.Directives.All(d=>d.Analysis.Kind=="tran"),abstolCards.Length!=0,limits.TemperatureCelsius,hasTransient);
  if(timeint.Error is {} timeintError)return Fail(timeintError.Code,timeintError.Range);
  var outputPoints=RequestedOutputPoints.Prepare(catalog,hasTransient&&control.Directives.All(d=>d.Analysis.Kind=="tran"),limits.TemperatureCelsius);
  if(outputPoints.Error is {} outputError)return Fail(outputError.Code,outputError.Range);
  var nonlinTransient=RequestedNonlinTransientPreparation.Prepare(catalog,hasTransient,limits.TemperatureCelsius);
  if(nonlinTransient.Error is {} nonlinError)return Fail(nonlinError.Code,nonlinError.Range);
  if(timeint.Method is {} namespacedMethod){
   if(requestedMethod!=null)return Fail("ambiguous_transient_method",methodCards[0].Range);
   requestedMethod=namespacedMethod;
  }
  // Solver choice is already a public request argument. Retain the deck's
  // recognized preference as an explicit override observation, never a claim
  // that LU/Faer/Intel invokes KLU or has KLU's numerical behavior.
  var backendCards=catalog.Cards.Where(c=>c.LinearSolverPreference!=null).ToArray();
  if(backendCards.Length>1||backendCards.Any(c=>c.ScopeId!=0))
   return Fail("ambiguous_or_unscoped_linear_solver_preference",backendCards[^1].Range);
  var excessPhase=RequestedExcessPhasePreparation.Prepare(catalog);
  if(excessPhase.Error is {} phaseError)return Fail(phaseError.Code,phaseError.Range);
  var permissionCards=catalog.Cards.Where(c=>c.SimplifiedMosPermission!=null).ToArray();
  if(permissionCards.Length>1||permissionCards.Any(c=>c.ScopeId!=0))return Fail("ambiguous_or_unscoped_model_permission",permissionCards[^1].Range);
  var permissionEnvironment=ParameterEvaluator.EvaluateAtTemperature(catalog,limits.TemperatureCelsius);
  if(permissionCards.Any(c=>ParameterEvaluator.EvaluateValue(catalog,permissionEnvironment,c.SimplifiedMosPermission!).Value is not (0 or 1)))return Fail("invalid_model_permission",permissionCards[0].Range);
  var handledPhysicalStarts=
      permissionCards.Select(c=>c.Range.Start).ToImmutableHashSet().Union(temperature.Handled).Union(timeint.Handled).Union(outputPoints.Handled).Union(nonlinTransient.Handled).Union(excessPhase.Handled).Union(voltageTolerance.Handled).Union(catalog.InitialConditions.Select(ic=>ic.Range.Start)).Concat(methodCards.Concat(abstolCards).Concat(backendCards).Concat(catalog.Cards.Where(c=>!c.ControlConstants.IsEmpty)).Select(c=>c.Range.Start)).ToImmutableHashSet();
  var selected=OperatingPointSelection.SelectRequested(syntax,limits,backend,handledPhysicalStarts);
  if(!selected.Success)return new([],selected.Prepared.Diagnostics);
  var prepared=selected.Prepared;var baseRequest=prepared.Request!;
  var transfers=catalog.Cards.Any(c=>c.Name.Equals(".tf",StringComparison.OrdinalIgnoreCase))?TransferFunctionSelection.Bind(syntax,prepared):null;
  if(transfers is {Success:false})return Fail(transfers.Diagnostic!.Code,transfers.Diagnostic.Range);
  var sourceAlterations=catalog.ControlBlocks.SelectMany(b=>b.Commands).Where(c=>c.SourceParameterAlteration!=null).Select(c=>c.SourceParameterAlteration!).ToArray();
  if(sourceAlterations.Length!=0){
   var parameters=RequestedSourceParameterBinding.Bind(prepared,sourceAlterations);
   if(sourceAlterations.Any(a=>!parameters.ContainsKey(a.Target)))return Fail("unsupported_source_parameter_alter_target",sourceAlterations.First(a=>!parameters.ContainsKey(a.Target)).Range);
  }
  if(limits.DeviceGminSiemens!=null&&!RequestedTemperaturePreparation.Supports(prepared))return Fail("unsupported_device_gmin_profile",catalog.Cards.FirstOrDefault(c=>!c.DevicePhysicalOptions.IsEmpty)?.Range);
  if(limits.TemperatureCelsius!=27&&!RequestedTemperaturePreparation.Supports(prepared))
    return Fail("unsupported_operating_temperature_profile",catalog.Cards.FirstOrDefault(c=>c.OperatingTemperature!=null)?.Range);
  if(baseRequest.Circuit.Elements.Any(e=>e is GummelPoon)&&control.Directives.FirstOrDefault(d=>d.Analysis.Kind is not ("op" or "dc")) is {} unsupportedGp)
    return Fail("unsupported_gummel_poon_analysis",unsupportedGp.Analysis.Range);
  if(baseRequest.Circuit.Elements.Any(e=>e is Bsim1) && control.Directives.FirstOrDefault(d=>d.Analysis.Kind is not ("op" or "dc")) is {} dynamicBsim1)
    return Fail("unsupported_bsim1_dynamic",dynamicBsim1.Analysis.Range);
  if(baseRequest.Circuit.Elements.Any(e=>e is BsimSoiFdReference) &&
      control.Directives.FirstOrDefault(d=>d.Analysis.Kind is not ("op" or "dc")) is {} dynamicFd)
    return Fail("unsupported_bsim_soi_fd_dynamic",dynamicFd.Analysis.Range);
  if(baseRequest.Circuit.Elements.OfType<Ltra>().Any(e=>e.Model.Inductance<=0) && control.Directives.FirstOrDefault(d=>d.Analysis.Kind=="tran") is {} lineTransient)
    return Fail("unsupported_ltra_transient_history",lineTransient.Analysis.Range);
  if(hasTransient&&baseRequest.Circuit.Elements.Any(e=>e is Ltra)){
   // Native LTRA uses fixed CKT tolerance defaults in this bounded profile.
   // A global tolerance card cannot be represented solely by changing local
   // Newton/LTE settings while silently retaining different kernel event guards.
   var nativeTolerance=catalog.Cards.FirstOrDefault(c=>c.TransientAbstolOption!=null||c.TransientVntolOption!=null||
       c.TimeintOptions.Any(o=>o.Name?.ToLowerInvariant() is "abstol" or "reltol"));
   if(nativeTolerance!=null)return Fail("unsupported_ltra_native_numerical_controls",nativeTolerance.Range);
  }
  // Native let may overwrite an existing root result vector by its bare node
  // name. Do not hide observable replacement as a local reporting declaration.
  var rootNames=prepared.RootNodes.Keys.ToHashSet(StringComparer.OrdinalIgnoreCase);
  var clobber=catalog.ControlBlocks.SelectMany(b=>b.Commands).FirstOrDefault(c=>
      c.Postprocessing is {Kind:ControlPostprocessingKind.Let} local&&rootNames.Contains(local.Names[0]));
  if(clobber!=null)return Fail("unsupported_control_observable_assignment",clobber.Range);
  var environment=ParameterEvaluator.EvaluateAtTemperature(catalog,limits.TemperatureCelsius);
  double? abstol=timeint.Amps;
  double? vntol=voltageTolerance.Volts;
  if(abstolCards.SingleOrDefault()?.TransientAbstolOption is {} tolerance)
  {
   var value=ParameterEvaluator.EvaluateValue(catalog,environment,tolerance);
   if(value.Value is not >0)return Fail("invalid_transient_abstol",tolerance.Range);
   abstol=value.Value;
  }
  var operations=ImmutableArray.CreateBuilder<RequestedOperation>();
  try{
   var biasedConditions=control.Directives.Any(a=>a.Analysis.Kind=="tran"&&a.Analysis.Names.IsEmpty)
       ? BindInitialConditions(catalog,environment,prepared) : [];
   foreach(var directive in control.Directives){
    var card=directive.Analysis;
    if(card.Kind is not ("op" or "dc")&&baseRequest.Circuit.Elements.Any(e=>e is VoltageScaledCccs{FactorOffset:0}))
     throw new PreparationFailure("unsupported_bilinear_analysis",card.Range);
    if(card.Kind is not ("op" or "dc" or "tran")&&baseRequest.Circuit.Elements.Any(e=>e is BehavioralVoltage))
     throw new PreparationFailure("unsupported_behavioral_analysis",card.Range);
    if(card.Kind is not ("op" or "dc" or "ac")&&baseRequest.Circuit.Elements.Any(e=>e is BehavioralResistor))
     throw new PreparationFailure("unsupported_behavioral_resistance_analysis",card.Range);
    var id="requested_"+operations.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
    var usesUic=card.Kind=="tran"&&card.Names.Length==1
        &&card.Names[0].Equals("uic",StringComparison.OrdinalIgnoreCase);
    var initialConditions=card.Kind=="tran"?biasedConditions:[];
    var values=card.Values.Select(v=>{
     var result=ParameterEvaluator.EvaluateValue(catalog,environment,v);
     if(result.Value is not {} value)throw new PreparationFailure(result.Diagnostics[0].Code,v.Range);
     return value;
    }).ToArray();
    var requests=ImmutableArray.CreateBuilder<SimulationRequest>();ImmutableArray<double> coordinates=[];string? unit=null;var outputStart=0d;SimulationRequest? initialization=null;NestedDcSweep? nestedDc=null;PreparedPoleZeroAnalysis? poleZero=null;VoltageTransfer? transfer=null;LinearSensitivityPlan? sensitivity=null;
    switch(card.Kind){
     case "op":requests.Add(baseRequest with{CaseId=id});break;
     case "sens":
      double? sensitivityHz=null;
      if(card.Names.Length==3&&card.Names[2].Equals("dc",StringComparison.OrdinalIgnoreCase)&&values.Length==0){}
      else if(card.Names.Length==4&&card.Names[2].Equals("ac",StringComparison.OrdinalIgnoreCase)&&card.Names[3].Equals("lin",StringComparison.OrdinalIgnoreCase)&&values.Length==3&&values[0]==1&&values[1]>0&&values[2]>=values[1])
       {sensitivityHz=values[1];coordinates=[values[1]];unit="Hz";}
      else throw new PreparationFailure("unsupported_requested_sensitivity",card.Range);
      sensitivity=LinearSensitivitySelection.Prepare(syntax,card.Names[0],card.Names[1],sensitivityHz,backend);
      if(!sensitivity.Success)throw new PreparationFailure(sensitivity.Diagnostic!.Code,card.Range);
      break;
     case "tf":
      transfer=transfers?.Operations.SingleOrDefault(t=>t.Range==card.Range)
          ??throw new PreparationFailure("unbound_requested_tf",card.Range);
      break;
     case "pz":
      poleZero=new(prepared,card);
      var checkedRoots=poleZero.Execute();
      if(!checkedRoots.Success)throw new PreparationFailure(checkedRoots.Diagnostic!.Code,card.Range);
      unit="1/s";break;
     case "dc":
      if(card.Names.Length is <1 or >2)throw new PreparationFailure("unsupported_nested_dc_sweep",card.Range);
      if(card.Names.Any(name=>name.Equals("temp",StringComparison.OrdinalIgnoreCase)))
      {
       if(card.Names.Length!=1||baseRequest.Circuit.Elements.Any(e=>e is not (Resistor or Voltage or Current or Capacitor or Inductor or MutualInductance or Vcvs or Vccs or Cccs or Ccvs or SpiceDiode {Model.JunctionFarads:0,Model.TransitSeconds:0})))
        throw new PreparationFailure("unsupported_temperature_sweep_profile",card.Range);
       unit="degC";
       coordinates=Linear(values[0],values[1],values[2],Math.Min(maxPoints,128),card.Range);
       foreach(var celsius in coordinates)
       {
        if(celsius<=-273.15)throw new PreparationFailure("invalid_sweep_temperature",card.Range);
        var atTemperature=(limits??new BridgeLimits()) with{TemperatureCelsius=celsius};
        var point=OperatingPointSelection.SelectRequested(syntax,atTemperature,backend,handledPhysicalStarts).Prepared;
        if(!point.Success)throw new PreparationFailure(point.Diagnostics[0].Code,point.Diagnostics[0].Range);
        requests.Add(point.Request! with{CaseId=id+"_"+requests.Count.ToString(System.Globalization.CultureInfo.InvariantCulture),Analysis=DcSweepAnalysis(point.Request!)});
       }
       break;
      }
      var resolvedSource=RequestedDcSourceBinding.Resolve(catalog,prepared,card.Names[0]);
      if(resolvedSource.Source is not {} source)throw new PreparationFailure(resolvedSource.Error!,card.Range);
      unit=source is Voltage?"V":"A";
      var primary=Linear(values[0],values[1],values[2],maxPoints,card.Range);
      Voltage? outerSource=null;
      ImmutableArray<double> outer=[0];
      if(card.Names.Length==2){
       var secondary=RequestedDcSourceBinding.Resolve(catalog,prepared,card.Names[1]);
       if(secondary.Source is not Voltage v||v.P==v.N||v.Id==source.Id)
        throw new PreparationFailure("unsupported_nested_dc_secondary_source",card.Range);
       outerSource=v;
       outer=Linear(values[3],values[4],values[5],maxPoints/primary.Length,card.Range);
       // Native RAW repeats the primary axis. Reconstruct the independent
       // outer voltage from the original terminal columns and known ground.
       var terminals=catalog.Primitives.Single(p=>p.ScopeId==0&&p.Name.Equals(card.Names[1],StringComparison.OrdinalIgnoreCase)&&p.Family=="V");
       nestedDc=new(v.P==0?null:"v("+terminals.P.Text+")",outer.SelectMany(value=>Enumerable.Repeat(value,primary.Length)).ToImmutableArray())
        {NativeNegativeVoltageSignal=v.N==0?null:"v("+terminals.N.Text+")"};
      }
      coordinates=outer.SelectMany(_=>primary).ToImmutableArray();
      var dcAnalysis=DcSweepAnalysis(baseRequest);
      foreach(var outerValue in outer)foreach(var value in primary){
       // Each request owns its element array, preventing mutation/state carryover between points.
       var elements=baseRequest.Circuit.Elements.Select(e=>e.Id==source.Id
          ?e is Voltage v?v with{Volts=value}:(Element)((Current)e with{Amps=value})
          :outerSource!=null&&e.Id==outerSource.Id?outerSource with{Volts=outerValue}:e).ToArray();
       requests.Add(baseRequest with{CaseId=id+"_"+requests.Count.ToString(System.Globalization.CultureInfo.InvariantCulture),Circuit=baseRequest.Circuit with{Elements=elements},Analysis=dcAnalysis});
      }
      break;
     case "noise":
     case "ac":
      unit="Hz";
      var count=values[0];
      var mode=card.Names[card.Kind=="noise"?3:0].ToLowerInvariant();
      if(count<1||count!=Math.Truncate(count)||count>maxPoints||values[1]<0||mode!="lin"&&values[1]==0||values[2]<values[1])throw new PreparationFailure("invalid_requested_ac",card.Range);
      if(mode=="lin")coordinates=count==1?[values[1]]:Enumerable.Range(0,(int)count).Select(i=>values[1]+(values[2]-values[1])*i/(count-1)).ToImmutableArray();
      else if(mode is "dec" or "oct"){
       var ratio=mode=="dec"?10d:2d;
       var span=(mode=="dec"?Math.Log10(values[2]/values[1]):Math.Log(values[2]/values[1],ratio))*count;
       if(!double.IsFinite(span)||span>=maxPoints)throw new PreparationFailure("requested_point_budget",card.Range);
       // ngspice's DECADE profile normalizes the ratio to the authored stop
       // when the span is at least one decade (acan.c). Shorter DEC spans
       // and all OCT sweeps keep their ordinary constant-ratio construction.
       var normalized=mode=="dec"&&values[2]/10>=values[1];
       var points=(int)Math.Floor(span+(normalized?0:1e-10))+1;
       if(points>maxPoints)throw new PreparationFailure("requested_point_budget",card.Range);
       coordinates=normalized
        ?Enumerable.Range(0,points).Select(i=>i==points-1?values[2]:values[1]*Math.Exp(Math.Log(values[2]/values[1])*i/(points-1))).ToImmutableArray()
        :Enumerable.Range(0,points).Select(i=>values[1]*Math.Pow(ratio,i/count)).ToImmutableArray();
      }else throw new PreparationFailure("unsupported_ac_grid",card.Range);
      if(card.Kind=="noise")
      {
       if(card.Names.Length!=4||coordinates.Any(f=>!double.IsFinite(f)||f<=0)||
          baseRequest.Circuit.Elements.Any(e=>e is not (Resistor or Voltage or Current))||
          !prepared.AcResistances.IsEmpty||prepared.ResistorNoise.Length!=baseRequest.Circuit.Elements.OfType<Resistor>().Count())
        throw new PreparationFailure("unsupported_resistor_noise_profile",card.Range);
       int NoiseNode(string name)
       {
        if(name=="0")return 0;
        if(!prepared.RootNodes.TryGetValue(name,out var wire))throw new PreparationFailure("unknown_noise_output",card.Range);
        var node=Array.IndexOf(baseRequest.Circuit.Nodes,wire);
        if(node<0)throw new PreparationFailure("unknown_noise_output",card.Range);return node;
       }
       var input=prepared.Origins.SingleOrDefault(o=>o.InstancePath.IsEmpty&&o.LocalName.Equals(card.Names[2],StringComparison.OrdinalIgnoreCase));
       if(input==null||!baseRequest.Circuit.Elements.Any(e=>e.Id==input.WireId&&e is Voltage or Current))
        throw new PreparationFailure("unknown_noise_input",card.Range);
       requests.Add(baseRequest with{CaseId=id,Analysis=new Noise(coordinates.ToArray(),NoiseNode(card.Names[0]),NoiseNode(card.Names[1]),input.WireId,prepared.ResistorNoise.ToArray())});
       break;
      }
      var acCircuit=baseRequest.Circuit;
      if(!prepared.AcResistances.IsEmpty){
       // The engine biases and linearizes nonlinear elements from the same
       // circuit. Substitution is exact only when AC stamps are bias independent.
       if(acCircuit.Elements.Any(e=>e is not (Resistor or Capacitor or Inductor or MutualInductance or Voltage or Current or Vcvs or Vccs or Cccs or Ccvs or Ltra)))
        throw new PreparationFailure("unsupported_nonlinear_ac_resistance",card.Range);
       acCircuit=acCircuit with{Elements=acCircuit.Elements.Select(e=>
           prepared.AcResistances.TryGetValue(e.Id,out var ohms)?new Resistor(e.Id,e.P,e.N,ohms):e).ToArray()};
      }
      requests.Add(baseRequest with{CaseId=id,Circuit=acCircuit,Analysis=new Ac(coordinates.ToArray(),prepared.AcSources.ToArray())});break;
     case "tran":
      unit="s";
      // Distributed initial state is only defined by the actual DC operating point.
      if(baseRequest.Circuit.Elements.Any(e=>e is Ltra)&&(usesUic||!catalog.InitialConditions.IsEmpty))
       throw new PreparationFailure("unsupported_ltra_initial_state",card.Range);
      if(!card.Names.IsEmpty&&!usesUic)throw new PreparationFailure("unsupported_transient_uic",card.Range);
      outputStart=values.Length>2?values[2]:0;
      if(outputStart<0||outputStart>values[1])throw new PreparationFailure("invalid_transient_start",card.Range);
      if(outputPoints.Times.Any(t=>t<outputStart||t>values[1]))throw new PreparationFailure("output_timepoint_outside_window",card.Range);
      var maximumStep=values.Length>3?values[3]:Math.Min(values[0],(values[1]-outputStart)/50);
      if(timeint.MaxStep is {} ceiling)maximumStep=Math.Min(maximumStep,ceiling);
      var transient=TransientSelection.PrepareRequested(syntax,values[1],values[0],maximumStep,maxPoints,limits,backend,selected,preparation);
      if(!transient.Success)throw new PreparationFailure(transient.Prepared.Diagnostics[0].Code,card.Range);
      var transientRequest=transient.Prepared.Request! with{CaseId=id};
      var options=((TransientConfigured)transientRequest.Analysis).Options;
      if(transientRequest.Circuit.Elements.Any(e=>e is BehavioralVoltage)){
       var driven=new HashSet<int>{0};
       foreach(var element in transientRequest.Circuit.Elements)
        if(element is Voltage or BehavioralVoltage && (element.P==0||element.N==0)){
         driven.Add(element.P);driven.Add(element.N);
        }
       if(transientRequest.Circuit.Elements.Any(e=>e is not (Resistor or Voltage or Current or BehavioralVoltage))
          || transientRequest.Circuit.Elements.OfType<BehavioralVoltage>().Any(b=>b.P!=0&&b.N!=0||!driven.Contains(b.Cp)||!driven.Contains(b.Cn))
          ||requestedMethod is not (null or "backward_euler")||usesUic)
        throw new PreparationFailure("unsupported_behavioral_transient_profile",card.Range);
      }
      if(requestedMethod!=null){
       if(requestedMethod=="trapezoidal"&&options.InitialNewton!=null&&
           transientRequest.Circuit.Elements.Any(e=>e is Bsim330))
        throw new PreparationFailure("unsupported_trapezoidal_device",
            methodCards.FirstOrDefault()?.Range??catalog.Cards.First(c=>!c.TimeintOptions.IsEmpty).Range);
       options=options with{Method=requestedMethod};
      }
      if(usesUic){
       var hints=BindInitialConditions(catalog,environment,prepared,uic:true);
       (initialization,initialConditions)=UicStartup(baseRequest,id,hints,options,card.Range,prepared.InductorInitialCurrents);
       // M=TT=0 reduces the junction to Q=C*V and the same Shockley
       // conduction law. Use the existing explicit-state wire profile.
       var elements=transientRequest.Circuit.Elements.Select(e=>e is SpiceDiode diode
           ? new DiodeWithCapacitance(diode.Id,diode.P,diode.N,diode.Model.SaturationAmps,
               diode.Model.ThermalVolts,diode.Model.JunctionFarads)
           : e).ToArray();
       transientRequest=transientRequest with{Circuit=transientRequest.Circuit with{Elements=elements}};
       // Match native's default method for the bounded linear UIC profile.
       // For constant-charge diodes use local step doubling with a fixed
       // accuracy policy and preserve the requested step and work ceilings.
       var hasDiode=elements.Any(e=>e is DiodeWithCapacitance);
       options=options with{
        InitialNewton=null,
        Method=requestedMethod??(hasDiode?"backward_euler":"trapezoidal"),
        Adaptive=hasDiode?new AdaptiveOptions(1e-7,1e-9,1e-12,
            Math.Max(double.Epsilon,options.MaxStepS/1024),4*options.MaxSteps):null
       };
      }else if(!initialConditions.IsEmpty)initialization=ClampRequest(baseRequest,id,initialConditions);
      else if(options.InitialNewton==null&&(requestedMethod is null or "trapezoidal")&&
              options.Sources is {Length:>0}&&transientRequest.Circuit.Elements.Any(e=>e is Capacitor or Inductor)){
       // A coarse step across a driven storage ramp can give a large charge error.
       // Retain the deck's step ceiling and bound rejected work independently.
       // BE history establishment can need more than six decades below that
       // ceiling (e.g. mH coils behind kOhm loads). This is our numerical retry
       // floor, not an authored minimum step; do not forbid an accurate startup.
       options=options with{
        Method="trapezoidal",
        Adaptive=new AdaptiveOptions(1e-7,1e-9,1e-9,
            Math.Max(double.Epsilon,options.MaxStepS/1e9),4*options.MaxSteps)
       };
      }
      options=options with{CurrentAbsoluteTolerance=abstol,VoltageAbsoluteTolerance=vntol};
      options=options with{RelativeTolerance=timeint.Relative};
      options=options with{RawResidualInfTolerance=nonlinTransient.Bound};
      // Complete-node QC devices need integration-error control even when no
      // separate capacitor card exists. Preserve authored BE/TR overrides;
      // the SPICE default is TR, not the low-level API's historical BE default.
      if(!usesUic && transientRequest.Circuit.Elements.Any(e=>e is Vbic)) {
       if(requestedMethod is null)options=options with{Method="trapezoidal"};
       options=options with{Adaptive=options.Adaptive??new AdaptiveOptions(1e-7,1e-9,1e-9,
           Math.Max(double.Epsilon,options.MaxStepS/1e6),4*options.MaxSteps,CurrentRelative:1e-4)};
      }
      // Composed BJT/depletion/diffusion storage needs the same bounded LTE
      // control as other nonlinear charge families. A small fixed output step
      // is not evidence that displacement currents are resolved. Exclude the
      // separately qualified MOS/native/line paths via the named PN policy.
      if(!usesUic && options.InitialNewton?.RecoveryProfile==NewtonRecoveryProfile.PnCriticalToleranceBand
          && transientRequest.Circuit.Elements.Any(e=>e switch {
              DiodeWithCapacitance=>true,
              SpiceDiode d=>d.Model.JunctionFarads>0||d.Model.TransitSeconds>0,
              JunctionStorage q=>q.Model.JunctionFarads>0||q.Model.TransitSeconds>0,
              _=>false
          }))
       options=options with{Adaptive=options.Adaptive??new AdaptiveOptions(1e-7,1e-9,1e-9,
           Math.Max(double.Epsilon,options.MaxStepS/1e6),4*options.MaxSteps,CurrentRelative:1e-4)};
      // Native MOS decks default to trapezoidal. The runtime records source-
      // corner BE restarts and reconstructs junction current with that method.
      if(!usesUic && requestedMethod is null && transientRequest.Circuit.Elements.Any(e=>e is Mos1Channel) &&
          !transientRequest.Circuit.Elements.Any(e=>e is Bsim330))
       options=options with{Method="trapezoidal"};
      if(!usesUic && options.Method=="trapezoidal" && transientRequest.Circuit.Elements.Any(e=>e is Mos1Channel) &&
          !transientRequest.Circuit.Elements.Any(e=>e is Bsim330))
       options=options with{Adaptive=new AdaptiveOptions(1e-7,1e-9,1e-9,
           Math.Max(double.Epsilon,options.MaxStepS/1e6),4*options.MaxSteps,CurrentRelative:1e-4)};
      if(abstol is {} amps&&!usesUic&&initialization!=null&&options.InitialNewton!=null)
       initialization=initialization with{Analysis=new OperatingPointNewton(new NewtonOptions(CurrentAbsoluteTolerance:amps))};
      if(vntol is {} volts&&!usesUic&&initialization!=null&&options.InitialNewton!=null){
       var biasPolicy=initialization.Analysis is OperatingPointNewton biased ? biased.Options : new NewtonOptions();
       initialization=initialization with{Analysis=new OperatingPointNewton(biasPolicy with{VoltageAbsoluteTolerance=volts})};
      }
      // Sharp switch transitions need rejected Newton trials to shrink within
      // an explicit policy. Reuse native rollback and step-doubling history;
      // this changes neither equations nor the authored maximum step.
      if(!usesUic&&options.Adaptive==null&&options.Sources is {Length:>0}
          &&transientRequest.Circuit.Elements.Any(e=>e is PspiceSwitch))
       options=options with{Adaptive=new AdaptiveOptions(1e-7,1e-9,1e-9,
           Math.Max(double.Epsilon,options.MaxStepS/1e6),4*options.MaxSteps)};
      if(!timeint.Fixed)options=RequestedSourceResolution.Prepare(options,transientRequest.Circuit);
      if(timeint.Fixed)options=options with{Adaptive=null};
      if(!outputPoints.Times.IsEmpty)options=options with{BreakpointsS=outputPoints.Times.ToArray()};
      if(timeint.Breakpoints.Any(t=>t>options.StopS))throw new PreparationFailure("timeint_breakpoint_after_stop",card.Range);
      if(!timeint.Breakpoints.IsEmpty)options=options with{BreakpointsS=(options.BreakpointsS??[]).Concat(timeint.Breakpoints).Distinct().Order().ToArray()};
      if(timeint.ErrorOption==1)
      {
       if(usesUic||options.InitialState!=null||options.InitialNewton!=null||transientRequest.Circuit.Elements.Any(e=>e is not (Resistor or Capacitor or Voltage or Current))
          ||(options.Sources??[]).Any(s=>s.Waveform is not Constant && s.Waveform is not Exponential{RiseDelayS:>0,FallDelayS:>0}))
        throw new PreparationFailure("unsupported_timeint_iteration_profile",card.Range);
       options=options with{Adaptive=null,IterationControl=Simulator.Client.IterationControl.Xyce710Linear,LinearTrapezoidalRestarts=true};
      }
      requests.Add(transientRequest with{Analysis=new TransientConfigured(options)});break;
     default:throw new PreparationFailure("unsupported_requested_analysis:"+card.Kind,card.Range);
    }
    operations.Add(new(id,card.Kind,card.Range,requests.ToImmutable(),coordinates) { Sensitivity=sensitivity,PoleZero=poleZero,TransferFunction=transfer,CoordinateUnit=unit,NestedDc=nestedDc,Arguments=values.ToImmutableArray(),OutputStartS=outputStart,OutputTimePointsS=card.Kind=="tran"?outputPoints.Times:[],InitializationRequest=initialization,InitialConditions=initialConditions,UsesUic=usesUic,InductorInitialCurrents=prepared.InductorInitialCurrents,ControlOrigin=directive.Origin });
   }
  }catch(PreparationFailure e){return Fail(e.Code,e.Range);}
  var observations=selected.Omissions.Where(o=>o.Kind=="extension"&&!control.Directives.Any(d=>d.Analysis.Range==o.Range)||o.Reason=="diode_nbv_inactive_without_bv").ToImmutableArray();
  observations=observations.AddRange(permissionCards.Select(c=>new OperatingPointOmission(c.ScopeId,"extension",c.Name,"native_model_selected_without_simplification",c.Range)));
  if(nonlinTransient.Bound!=null)observations=observations.AddRange(catalog.Cards.Where(c=>!c.NonlinTransientOptions.IsEmpty).Select(c=>
      new OperatingPointOmission(c.ScopeId,"extension",c.Name,"raw_transient_infinity_residual_cap_with_physical_floors",c.Range)));
  if(timeint.InactiveMethod)observations=observations.AddRange(catalog.Cards.Where(c=>!c.TimeintOptions.IsEmpty).Select(c=>
      new OperatingPointOmission(c.ScopeId,"extension",c.Name,"transient_method_inactive_without_transient_analysis",c.Range)));
  observations=observations.AddRange(backendCards.Select(c=>new OperatingPointOmission(c.ScopeId,"extension",c.Name,
      "deck_klu_preference_overridden_by_selected_"+backend,c.Range)));
  if(!hasTransient)observations=observations.AddRange(catalog.InitialConditions.Select(ic=>
      new OperatingPointOmission(ic.ScopeId,"extension",".ic","initial_conditions_not_used_by_requested_analyses",ic.Range)));
  return new(operations.ToImmutable(),[]) { SourceWaveformDialect=preparation.SourceWaveformDialect,Observations=observations.AddRange(excessPhase.Observations).AddRange(temperature.Observations),CircuitPreparation=prepared,OperatingTemperatureCelsius=temperature.Limits.TemperatureCelsius,ControlProfile=control.Profile,ControlConstants=constants,ProgramOmissions=control.Omissions };
 }
 private static ImmutableArray<double> Linear(double start,double stop,double step,int maximum,SourceRange range)
 {
  if(!double.IsFinite(start)||!double.IsFinite(stop)||!double.IsFinite(step)||step==0||(stop-start)/step<0)throw new PreparationFailure("invalid_requested_dc",range);
  var span=(stop-start)/step;
  if(!double.IsFinite(span)||span>=maximum)throw new PreparationFailure("requested_point_budget",range);
  // Endpoint is included only when on the requested grid; tolerance absorbs decimal representation error.
  var points=(int)Math.Floor(span+1e-10)+1;
  if(points>maximum)throw new PreparationFailure("requested_point_budget",range);
  return Enumerable.Range(0,points).Select(i=>start+i*step).ToImmutableArray();
 }
 /// <summary>Runs every operation in order, starting a fresh public-client process for every request. Cancellation propagates; operation failures are atomic and later operations still run.</summary>
 public static async Task<ImmutableArray<RequestedOperationResult>> ExecuteAsync(RequestedAnalysisPlan plan,SimulationClient client,CancellationToken cancellation=default)
 {
  ArgumentNullException.ThrowIfNull(plan);ArgumentNullException.ThrowIfNull(client);
  if(!plan.Success)throw new ArgumentException("A complete prepared plan is required.",nameof(plan));
  var results=ImmutableArray.CreateBuilder<RequestedOperationResult>();
  foreach(var operation in plan.Operations){
   cancellation.ThrowIfCancellationRequested();
   if(operation.Sensitivity is not null||operation.Kind=="sens"){
    if(operation.Sensitivity is not {} sensitivity||operation.Kind!="sens"||!operation.Requests.IsEmpty||operation.PoleZero!=null||operation.TransferFunction!=null){
     results.Add(new(operation.Id,false,[]){Diagnostic=new("invalid_sensitivity_operation_contract",operation.Range)});continue;
    }
    var derivatives=await LinearSensitivitySelection.ExecuteAsync(sensitivity,client,cancellation);
    results.Add(new(operation.Id,derivatives.Success,[]){Sensitivity=derivatives,Diagnostic=derivatives.Diagnostic});continue;
   }
   if(operation.TransferFunction is not null||operation.Kind=="tf"){
    if(operation.TransferFunction is not {} transfer||operation.Kind!="tf"||!operation.Requests.IsEmpty||operation.PoleZero is not null){
     results.Add(new(operation.Id,false,[]){Diagnostic=new("invalid_tf_operation_contract",operation.Range)});continue;
    }
    TransferFunctionResult value;
    try{value=await TransferFunctionSelection.ExecuteAsync(transfer,client,cancellation);}
    catch(Exception error)when(error is IOException or InvalidOperationException or System.ComponentModel.Win32Exception){
     value=new(null,null,null,new("tf_transport_failed:"+error.GetType().Name,operation.Range));
    }
    results.Add(new(operation.Id,value.Success,[]){TransferFunction=value,Diagnostic=value.Diagnostic});continue;
   }
   if(operation.PoleZero is {} requestedRoots){
    var roots=requestedRoots.Execute();
    results.Add(new(operation.Id,roots.Success,[]){PoleZero=roots,Diagnostic=roots.Diagnostic});continue;
   }
   // Public callers can construct record-based plans directly. An unbound
   // empty operation is not a completed simulation or an analytic result.
   if(operation.Requests.IsEmpty){
    results.Add(new(operation.Id,false,[]){Diagnostic=new("unbound_analytic_operation",operation.Range)});continue;
   }
   var points=ImmutableArray.CreateBuilder<RequestedPointResult>();var success=true;
   foreach(var request in operation.Requests){
    cancellation.ThrowIfCancellationRequested();
    try{

     var execution=await PrepareExecutionAsync(operation,points.Count,client,cancellation);
     if(!execution.Success){points.Add(new(points.Count,null,execution.Failure){InitializationResponse=execution.InitializationResponse});success=false;continue;}
     var response=await client.RunAsync(execution.Request!,cancellation);
     points.Add(new(points.Count,response,null){InitializationResponse=execution.InitializationResponse,ReportedManifest=response.Succeeded?ReportedManifest(operation,response):null});success&=response.Succeeded;
    }
    catch(Exception e) when(e is IOException or InvalidOperationException or System.ComponentModel.Win32Exception or System.Text.Json.JsonException){points.Add(new(points.Count,null,e.GetType().Name));success=false;}
   }
   // Preserve one outcome per requested point, but withhold successful partial payloads on failed operations.
   results.Add(new(operation.Id,success,success?points.ToImmutable():points.Select(p=>p.Response?.Succeeded==true?p with{Response=null,ReportedManifest=null,TransportError="operation_failed_atomically"}:p).ToImmutableArray()));
  }
  return results.ToImmutable();
 }
 // A fresh nonlinear point can take more work around device transitions.
 // InitialStep=1 tries the physical sources first and reduces only on failure.
 // Switches can be hysteretic, so keep their existing initial-state policy.
 private static Analysis DcSweepAnalysis(SimulationRequest request)
 {
     var elements=request.Circuit.Elements;
     return elements.Any(e=>e is Diode or DiodeWithCapacitance or SpiceDiode or Mos1Channel or Bsim330 or Bsim482 or Bsim1 or Vbic or GummelPoon or BehavioralVoltage or VoltageScaledCccs)
         &&!elements.Any(e=>e is PspiceSwitch)
         ? new OperatingPointNewton(new NewtonOptions(MaxIterations:200,Continuation:new(InitialStep:1)))
         : request.Analysis;
 }
 private sealed class PreparationFailure(string code,SourceRange? range):Exception
 {internal string Code{get;}=code;internal SourceRange? Range{get;}=range;}
}
