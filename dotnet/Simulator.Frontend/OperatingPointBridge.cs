using System.Collections.Immutable;
using Simulator.Client;
using Simulator.Syntax;
namespace Simulator.Frontend;
/// <summary>Expansion/output budgets, bounded by the existing Rust operating-point contract.</summary>
public sealed record BridgeLimits(int MaxDepth=32,int MaxInstances=128,int MaxElements=4096,int MaxNodes=1024)
{
    /// <summary>Selected frontend dialect policy. Strict Lower retains its legacy literal-node contract.</summary>
    public GroundAliasPolicy GroundAliases {get;init;}=GroundAliasPolicy.Automatic;
    internal double TemperatureCelsius { get; init; } = 27;
    // Device-junction conductance; deliberately separate from Newton node shunts.
    internal double? DeviceGminSiemens {get;init;}
}
/// <summary>Capability/validation failure; ranges refer to the supplied syntax text.</summary>
public sealed record BridgeDiagnostic(string Code,SourceRange? Range);
/// <summary>Physical syntax and instance path for one uniquely named wire element.</summary>
public sealed record ElementOrigin(string WireId,string LocalName,ImmutableArray<string> InstancePath,SourceRange Range)
{
    /// <summary>Original native branch identity, when a physical V/L/E/H or admitted voltage-output model has a directly comparable branch. Synthetic decomposition branches have no native identity.</summary>
    public string? NativeBranchName {get;init;}
    /// <summary>Explicit native diode-capacitance attribute, distinct from any terminal branch.</summary>
    public string? NativeCapacitanceName {get;init;}
    /// <summary>Queried native GP profile/aliases and selector provenance; absent for other model families.</summary>
    public GummelPoonPreparationInfo? GummelPoon {get;init;}
}
/// <summary>Atomic typed request preparation; this operation does not run a simulator.</summary>
public sealed record BridgeResult(SimulationRequest? Request,ImmutableDictionary<string,string> RootNodes,ImmutableArray<ElementOrigin> Origins,ImmutableArray<BridgeDiagnostic> Diagnostics)
{
    /// <summary>Native hierarchical names for original internal nodes, excluding decomposition nodes.</summary>
    public ImmutableDictionary<string,string> InternalNodes {get;init;}=ImmutableDictionary<string,string>.Empty;
    /// <summary>Resolved selected policy, or Disabled for strict literal-node lowering. Oracle adapters must use the same native mode.</summary>
    public GroundAliasPolicy GroundAliases {get;init;}=GroundAliasPolicy.Disabled;
    /// <summary>Explicit complex AC replacements for every active independent source, including zero for DC-only sources. DC bias remains in Request.Circuit.</summary>
    public ImmutableArray<AcSourcePhasor> AcSources { get; init; } = [];
    internal ImmutableArray<OperatingPointOmission> DevicePolicies {get;init;}=[];
    internal ImmutableDictionary<string,double> ModelScalars { get; init; } = ImmutableDictionary<string,double>.Empty;
    internal ImmutableArray<ForwardEarlyEffect> EarlyEffects { get; init; } = [];
    // Requested AC can replace resistance by wire ID after checking linearity.
    internal ImmutableDictionary<string,double> AcResistances {get;init;}=ImmutableDictionary<string,double>.Empty;
    /// <summary>Number of active source headers with an explicitly declared AC amplitude.</summary>
    /// <summary>Complete resistor noise descriptors keyed by flattened wire identity.</summary>
    public ImmutableArray<ResistorNoiseSpec> ResistorNoise {get;init;}=[];
    /// <summary>Count of active source headers declaring an AC amplitude.</summary>
    public int ExplicitAcSources { get; init; }
    /// <summary>Evaluated waveform fields, without an implicit transient analysis or guessed timing defaults.</summary>
    public ImmutableArray<PreparedSourceWaveform> SourceWaveforms {get;init;}=[];
    internal ImmutableArray<PreparedTimeSource> TimeSources {get;init;}=[];
    /// <summary>Evaluated winding initial currents by wire ID, used only for requested UIC startup.</summary>
    public ImmutableDictionary<string,double> InductorInitialCurrents {get;init;}=ImmutableDictionary<string,double>.Empty;
    /// <summary>All active cards fit the requested bounded operating-point preparation profile.</summary>
    public bool Success=>Request!=null&&Diagnostics.IsEmpty;
}
/// <summary>Generated frontend to existing typed Rust API adapter, independent of solver implementation.</summary>
public static class OperatingPointBridge
{
    /// <summary>Flattens active R/V/I subcircuits with evaluated parameters into an operating-point request.</summary>
    public static BridgeResult Lower(DeckSyntax syntax,BridgeLimits? limits=null,string backend="lu")
        =>LowerCore(syntax,limits,backend,false,null);

    // Only the explicit selection adapter supplies omissions. The legacy public
    // Lower contract remains strict R/V/I with no ignored input instructions.
    internal static BridgeResult LowerSelected(DeckSyntax syntax,BridgeLimits? limits,string backend,ImmutableHashSet<int> omittedStarts,bool requested)
        =>LowerCore(syntax,limits,backend,true,omittedStarts,requested);

    private static BridgeResult LowerCore(DeckSyntax syntax,BridgeLimits? limits,string backend,bool selected,ImmutableHashSet<int>? omittedStarts,bool requested=false)
    {
        ArgumentNullException.ThrowIfNull(syntax);limits??=new();
        if(limits.MaxDepth<0||limits.MaxDepth>128||limits.MaxInstances<1||limits.MaxElements<1||limits.MaxElements>4096||limits.MaxNodes<1||limits.MaxNodes>1024)throw new ArgumentOutOfRangeException(nameof(limits));
        if(!Enum.IsDefined(limits.GroundAliases))throw new ArgumentOutOfRangeException(nameof(limits));
        BridgeResult Failure(string code,SourceRange? range)=>new(null,ImmutableDictionary.Create<string,string>(StringComparer.OrdinalIgnoreCase),[],[new(code,range)]);
        if(syntax.Status!="accepted_structure"||syntax.Declarations is not {} catalog)return Failure("syntax_not_accepted",null);
        if(backend is not ("lu" or "qr" or "faer" or "intel"))return Failure("unsupported_backend",null);
        // Extensions may have globally physical effects even when spelled in
        // an unused body. Only the explicit selection's named observations and
        // analyses may be omitted; all other extensions remain conservative.
        var fdOptions = selected && requested
            ? catalog.Cards.Where(c => c.BsimSoiFdStaticOptions).ToArray()
            : [];
        if (fdOptions.Length > 1) return Failure("ambiguous_bsim_soi_fd_options",fdOptions[1].Range);
        if(fdOptions.Length==1) omittedStarts=(omittedStarts??[]).Add(fdOptions[0].Range.Start);
        if(selected && catalog.Cards.FirstOrDefault(c=>c.Kind=="extension"&&omittedStarts?.Contains(c.Range.Start)!=true&&!c.Name.Equals(".global",StringComparison.OrdinalIgnoreCase)) is {} unsupportedDirective)
            return Failure("unsupported_physical_directive",unsupportedDirective.Range);
        var rootEnd=catalog.Cards.FirstOrDefault(c=>c.ScopeId==0&&c.Kind=="endCard");
        if(rootEnd!=null&&catalog.Cards.Any(c=>c.ScopeId==0&&c.Range.Start>rootEnd.Range.Start))return Failure("unprocessed_end_tail",rootEnd.Range);
        var nodes=new List<string>{"0"};var elements=new List<Element>();var origins=new List<ElementOrigin>();
        var acResistances=ImmutableDictionary.CreateBuilder<string,double>();
        var resistorNoise=new List<ResistorNoiseSpec>();
        var acSources=new List<AcSourcePhasor>();var explicitAcSources=0;var sourceWaveforms=new List<PreparedSourceWaveform>();
        var timeSources=new List<PreparedTimeSource>();
        var roots=ImmutableDictionary.CreateBuilder<string,string>(StringComparer.OrdinalIgnoreCase);
        var internalNodes=ImmutableDictionary.CreateBuilder<string,string>(StringComparer.OrdinalIgnoreCase);
        var bound=InstanceBinder.Bind(catalog).Instances.ToLookup(i=>i.Header.ScopeId);
        var modelScalars=ImmutableDictionary.CreateBuilder<string,double>(StringComparer.OrdinalIgnoreCase);
        var initialCurrents=ImmutableDictionary.CreateBuilder<string,double>(StringComparer.Ordinal);
        var hasJfet = false;
        var pendingCoupling=new List<(ScopedCard Card,ParameterEvaluation Environment,ImmutableArray<string> Path)>();
        var earlyEffects=ImmutableArray.CreateBuilder<ForwardEarlyEffect>();
        var devicePolicies=ImmutableArray.CreateBuilder<OperatingPointOmission>();var modelObservables=new List<Observable>();
        GroundBinding? groundBinding=null;
        var primitives=catalog.Primitives.ToLookup(p=>p.ScopeId);var cards=catalog.Cards.ToLookup(c=>c.ScopeId);
        var globalNames=new HashSet<string>(StringComparer.OrdinalIgnoreCase);var globalNodes=new Dictionary<string,int>(StringComparer.OrdinalIgnoreCase);
        var localNodes=new Dictionary<int,Dictionary<string,int>>();var active=new HashSet<int>();var frames=0;
        var rootParameters=selected?ParameterEvaluator.EvaluateAtTemperature(catalog,limits.TemperatureCelsius):ParameterEvaluator.Evaluate(catalog);
        if(!rootParameters.Success)return Failure(rootParameters.Diagnostics[0].Code,rootParameters.Diagnostics[0].Range);
        try
        {
            if(selected){
                var reachable=new HashSet<int>();CollectGlobals(0,reachable,0);
                var requiresPspice=reachable.Any(scope=>bound[scope].Any(c=>c.Status==BindingStatus.Bound&&c.Target?.ModelFamily=="vswitch"));
                groundBinding=GroundBinding.Prepare(catalog,reachable,requiresPspice,limits.GroundAliases,out var groundFailure);
                if(groundFailure!=null)throw new BridgeFailure(groundFailure.Code,groundFailure.Range);
                if(groundBinding!.Policy!=GroundAliasPolicy.Disabled)globalNames.Remove("gnd");
            }
            Expand(0,rootParameters,new(StringComparer.OrdinalIgnoreCase),[],0);
            foreach(var pending in pendingCoupling) {
                var card=pending.Card;var coupling=card.Coupling!;
                var k=ParameterEvaluator.EvaluateValue(catalog,pending.Environment,coupling.Coefficient);
                if(k.Value is not {} coefficient||Math.Abs(coefficient)>1)throw new BridgeFailure("invalid_mutual_coupling",card.Range);
                var windings=coupling.Windings.Select(w=> {
                    var names=pending.Path.Concat(w.Text.Split(':')).ToArray();
                    var origin=origins.SingleOrDefault(o=>o.InstancePath.Concat(new[]{o.LocalName}).SequenceEqual(names,StringComparer.OrdinalIgnoreCase));
                    if(origin==null||elements.First(e=>e.Id==origin.WireId) is not Inductor)throw new BridgeFailure("missing_coupled_inductor",w.Range);
                    return origin.WireId;
                }).ToArray();
                if(windings.Length>16||windings.Distinct().Count()!=windings.Length)throw new BridgeFailure("invalid_coupled_windings",card.Range);
                for(var i=0;i<windings.Length;i++)for(var j=i+1;j<windings.Length;j++){
                    if(elements.Count>=limits.MaxElements)throw new BridgeFailure("element_budget",card.Range);
                    var id="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                    elements.Add(new MutualInductance(id,windings[i],windings[j],coefficient));
                    origins.Add(new(id,card.Name+"$"+i+"_"+j,pending.Path,card.Range));
                }
            }
            if(elements.Count==0)throw new BridgeFailure("empty_circuit",null);
            var hasFd=elements.Any(e=>e is BsimSoiFdReference);
            if(fdOptions.Length==1 && (!hasFd || elements.Any(e=>e is not (BsimSoiFdReference or Voltage or Current or Resistor))))
                throw new BridgeFailure("unsupported_bsim_soi_fd_option_context",fdOptions[0].Range);
            if(nodes.Count-1+elements.Count(e=>e is Voltage or Inductor or Vcvs or Ccvs or BehavioralVoltage)>1535)
                throw new BridgeFailure("matrix_budget",catalog.Scopes[0].Range);
            Analysis analysis=hasFd
                ? new OperatingPointNewton(new NewtonOptions(MaxIterations:500,Continuation:new(InitialStep:1)))
                : hasJfet ? new OperatingPointNewton(new NewtonOptions(MaxIterations:200,Continuation:new(InitialStep:1)))
                : new OperatingPoint();
            return new(new("frontend_op",new(nodes.ToArray(),elements.ToArray()),analysis,backend,modelObservables.Count==0?null:new Experiment([],[]){Observables=modelObservables.ToArray()}),roots.ToImmutable(),origins.ToImmutableArray(),[])
            {ResistorNoise=resistorNoise.ToImmutableArray(),InductorInitialCurrents=initialCurrents.ToImmutable(),ModelScalars=modelScalars.ToImmutable(),DevicePolicies=devicePolicies.ToImmutable(),EarlyEffects=earlyEffects.ToImmutable(),InternalNodes=internalNodes.ToImmutable(),AcSources=acSources.ToImmutableArray(),AcResistances=acResistances.ToImmutable(),ExplicitAcSources=explicitAcSources,SourceWaveforms=sourceWaveforms.ToImmutableArray(),TimeSources=timeSources.ToImmutableArray(),GroundAliases=selected?groundBinding!.Policy:GroundAliasPolicy.Disabled};
        }
        catch(BridgeFailure e){return Failure(e.Code,e.Range);}
        void CollectGlobals(int scope,HashSet<int> seen,int depth)
        {
            // ngspice promotes .global only from instantiated bodies. Discover
            // all reachable declarations before allocating any instance nodes;
            // declaration order must not change aliases or formal precedence.
            if(depth>limits.MaxDepth)throw new BridgeFailure("expansion_depth",catalog.Scopes[scope].Range);
            if(seen.Contains(scope))return;
            if(seen.Count>=limits.MaxInstances)throw new BridgeFailure("instance_budget",catalog.Scopes[scope].Range);
            seen.Add(scope);
            foreach(var card in cards[scope].Where(c=>c.Name.Equals(".global",StringComparison.OrdinalIgnoreCase))){
                if(card.GlobalNodes is not {} globals)throw new BridgeFailure("unsupported_global_declaration",card.Range);
                foreach(var node in globals)globalNames.Add(node.Text);
            }
            foreach(var call in bound[scope].Where(c=>c.Header.Family=="X"&&c.Status==BindingStatus.Bound&&c.Target?.BodyScopeId!=null))CollectGlobals(call.Target!.BodyScopeId!.Value,seen,depth+1);
        }
        void Expand(int scope,ParameterEvaluation environment,Dictionary<string,int> ports,ImmutableArray<string> path,int depth)
        {
            if(depth>limits.MaxDepth)throw new BridgeFailure("expansion_depth",catalog.Scopes[scope].Range);
            if(!active.Add(scope))throw new BridgeFailure("recursive_reference",catalog.Scopes[scope].Range);
            if(++frames>limits.MaxInstances)throw new BridgeFailure("instance_budget",catalog.Scopes[scope].Range);
            var scopeFailure=selected?groundBinding!.CheckScope(scope):null;
            if(scopeFailure!=null)throw new BridgeFailure(scopeFailure.Code,scopeFailure.Range);
            var frame=frames-1;var names=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            try
            {
                // A multiplied frame is qualified only as a passive network.
                // Reject before publication; unsupported devices must never
                // retain their unscaled law inside an otherwise scaled frame.
                var parallel=environment.ParallelMultiplicity;
                if(parallel!=1&&(primitives[scope].Any(p=>p.Family is not ("R" or "C" or "L" or "V")||p.BehavioralResistance!=null||
                        (p.ResistorModel?.Parameters??[]).Concat(p.StorageParameters).Any(a=>string.Equals(a.Name,"m",StringComparison.OrdinalIgnoreCase)))||
                    bound[scope].Any(c=>c.Header.Family!="X")||catalog.BehavioralSources.Any(b=>b.ScopeId==scope)||
                    catalog.XspiceInstances.Any(x=>x.ScopeId==scope)||cards[scope].Any(c=>c.Coupling!=null)))
                    throw new BridgeFailure("unsupported_multiplied_subcircuit",catalog.Scopes[scope].Range);
                // Reject every instruction not supported or explicitly recorded
                // by the selection adapter; physical aliases/devices stay strict.
                foreach(var card in cards[scope])
                {
                    if(omittedStarts?.Contains(card.Range.Start)==true)continue;
                    if(selected&&card.GlobalNodes!=null)continue;
                    if(selected&&card.Coupling!=null){if(!names.Add(card.Name))throw new BridgeFailure("duplicate_element",card.Range);pendingCoupling.Add((card,environment,path));continue;}
                    if(selected&&card.Kind=="function"&&catalog.Functions.Any(f=>f.Range.Start==card.Range.Start))continue;
                    if(card.Kind=="endCard"&&scope!=0||card.Kind is not ("passive" or "source" or "subcall" or "paramCard" or "subcircuit" or "model" or "endCard" or "op")&&!(selected&&card.Kind is ("vcontrol" or "icontrol" or "switchCard" or "xspice" or "diode" or "behavior" or "bjt" or "mos" or "jfet" or "lineCard")&&(card.Kind!="lineCard"||bound[scope].Any(i=>i.Header.Range==card.Range&&i.Header.Family=="O"))))
                        throw new BridgeFailure("unsupported_active_card",card.Range);
                }
                var frameIds=new Dictionary<string,(string Id,string Family)>(StringComparer.OrdinalIgnoreCase);
                foreach(var primitive in primitives[scope]){
                    var id="e"+(elements.Count+frameIds.Count).ToString(System.Globalization.CultureInfo.InvariantCulture);
                    if(!frameIds.TryAdd(primitive.Name,(id,primitive.Family)))throw new BridgeFailure("duplicate_element",primitive.Range);
                }
                foreach(var primitive in primitives[scope])
                {
                    if(selected&&primitive.RequiresExcitationProfile&&primitive.Excitation==null)throw new BridgeFailure("unsupported_source_profile",primitive.Range);
                    if(primitive.Family is not ("R" or "V" or "I") && !(selected && primitive.Family is ("C" or "L" or "E" or "G" or "F" or "H")))throw new BridgeFailure("unsupported_active_card",primitive.Range);
                    if(!names.Add(primitive.Name))throw new BridgeFailure("duplicate_element",primitive.Range);
                    if(requested&&primitive.BehavioralResistance!=null)
                    {
                        var lowered=BehavioralResistanceLowering.Prepare(catalog,primitive,environment,limits.TemperatureCelsius);
                        if(lowered.Resistance is not {} resistance)throw new BridgeFailure(lowered.Diagnostics[0].Code,lowered.Diagnostics[0].Range);
                        var rp=Node(primitive.P.Text);var rn=Node(primitive.N.Text);
                        if(rp==rn)throw new BridgeFailure("shorted_primitive",primitive.Range);
                        if(elements.Count>=limits.MaxElements)throw new BridgeFailure("element_budget",primitive.Range);
                        var wire="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                        elements.Add(new BehavioralResistor(wire,rp,rn,Node(resistance.Cp.Text),Node(resistance.Cn.Text),resistance.Expression));
                        origins.Add(new(wire,primitive.Name,path,primitive.Range));continue;
                    }
                    ResistorNoiseSpec? noiseSpec=null;double value;double? acOhms=null,inductorInitial=null;var dcOpen=false;double magnitude=0,phase=0;SourceWaveformSyntax? waveformSyntax=null;ImmutableArray<double> waveformValues=[];
                    if(selected&&primitive.Family is ("V" or "I")&&primitive.Excitation is {} excitation)
                    {
                        double initial=0;
                        if(excitation.Waveform is {} wave){
                            waveformSyntax=wave;waveformValues=wave.Values.Select(Evaluate).ToImmutableArray();
                            if(!SourceWaveformPreparation.TryInitial(wave.Kind,waveformValues,out initial))throw new BridgeFailure("unsupported_source_waveform",primitive.Range);
                        }
                        value=excitation.Dc==null?initial:Evaluate(excitation.Dc);
                        // Validate explicitly supplied AC fields even though this
                        // selected operating point does not use their excitation.
                        if(excitation.AcMagnitude!=null){magnitude=Evaluate(excitation.AcMagnitude);explicitAcSources++;}
                        if(excitation.AcPhase!=null)phase=Evaluate(excitation.AcPhase);
                    }

                    else if(requested&&primitive.Family=="C"&&!primitive.StorageParameters.IsEmpty)
                    {
                        var storage=CapacitorModelLowering.Prepare(catalog,primitive,environment,limits.TemperatureCelsius);
                        if(storage.Error is {} error)throw new BridgeFailure(error.Code,error.Range);
                        value=storage.Farads!.Value;
                    }
                    else if(requested&&primitive.Family=="L"&&!primitive.StorageParameters.IsEmpty)
                    {
                        var storage=InductorModelLowering.Prepare(catalog,primitive,environment,limits.TemperatureCelsius);
                        if(storage.Error is {} error)throw new BridgeFailure(error.Code,error.Range);
                        value=storage.Henries!.Value;inductorInitial=storage.InitialAmps;
                    }
                    else if(selected&&primitive.Family=="R")
                    {
                        // A plain negative scalar is an active conductance, not
                        // a passive resistor model. Keep model/geometry/AC-only
                        // variants under their separately qualified adapter.
                        double? scalar=requested&&primitive.Supported&&primitive.Value is {} raw&&primitive.ResistorModel==null
                            ?Evaluate(raw):null;
                        if(scalar is <0)value=scalar.Value;
                        else
                        {
                            var preparedResistor=requested?ResistorModelLowering.PrepareRequested(catalog,primitive,environment,limits.TemperatureCelsius):ResistorModelLowering.Prepare(catalog,primitive,environment);
                            if(!preparedResistor.Success)throw new BridgeFailure(preparedResistor.Diagnostics[0].Code,preparedResistor.Diagnostics[0].Range);
                            noiseSpec=preparedResistor.Resistor!.Noise;
                            value=preparedResistor.Resistor!.Ohms;acOhms=preparedResistor.Resistor.AcOhms;dcOpen=preparedResistor.Resistor.DcOpen;
                        }
                    }
                    else
                    {
                        if(!primitive.Supported||primitive.Value==null)throw new BridgeFailure("unsupported_primitive_header",primitive.Range);
                        value=Evaluate(primitive.Value);
                    }
                    if(primitive.CurrentMultiplier is {} multiplier)
                    {
                        var factor=Evaluate(multiplier);
                        if(!double.IsFinite(factor)||factor<=0)throw new BridgeFailure("invalid_source_multiplier",multiplier.Range);
                        value*=factor;
                        if(!double.IsFinite(value))throw new BridgeFailure("invalid_source_multiplier",multiplier.Range);
                    }
                    // R and L divide by M, while C multiplies. An authored
                    // inductor IC remains the total branch-current hint under
                    // the existing native device contract, rather than being
                    // interpreted again as a per-copy current. V is unchanged.
                    if(primitive.Family is "R" or "L")value/=parallel;
                    else if(primitive.Family=="C")value*=parallel;
                    if(acOhms is {} parallelAcResistance)acOhms=parallelAcResistance/parallel;
                    if(parallel!=1&&(!dcOpen&&(!double.IsFinite(value)||primitive.Family=="R"&&!double.IsFinite(1/value))||
                        acOhms is {} ac&&(!double.IsFinite(ac)||ac<=0||!double.IsFinite(1/ac))))throw new BridgeFailure("invalid_subcircuit_scaled_law",primitive.Range);
                    if(primitive.Family=="R"&&(value==0||value<0&&(!requested||!double.IsFinite(1/value))))throw new BridgeFailure("invalid_resistance",primitive.Range);
                    if(primitive.Family=="C"&&value<=0)throw new BridgeFailure("invalid_capacitance",primitive.Range);
                    if(primitive.Family=="L"&&value<=0)throw new BridgeFailure("invalid_inductance",primitive.Range);
                    var p=Node(primitive.P.Text);var n=Node(primitive.N.Text);
                    if(p==n)throw new BridgeFailure("shorted_primitive",primitive.Range);
                    if(elements.Count>=limits.MaxElements)throw new BridgeFailure("element_budget",primitive.Range);
                    // Compact wire identifiers are collision-free and stay within
                    // Rust's byte limits; original spellings remain in provenance.
                    var id="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                    if(primitive.InitialCurrent is {} initialCurrent) {
                        var initial=ParameterEvaluator.EvaluateValue(catalog,environment,initialCurrent);
                        if(initial.Value is not {} amps)throw new BridgeFailure(initial.Diagnostics[0].Code,initialCurrent.Range);
                        initialCurrents.Add(id,amps);
                    }
                    else if(inductorInitial is {} amps)initialCurrents.Add(id,amps);
                    if(noiseSpec is {} noise)resistorNoise.Add(noise with{Id=id,Multiplicity=noise.Multiplicity*parallel});
                    if(acOhms is {} acValue)acResistances.Add(id,acValue);
                    if(primitive.Family is "F" or "H")
                    {
                        if(primitive.CurrentReference is not {} reference||!frameIds.TryGetValue(reference.Text,out var controller))throw new BridgeFailure("missing_current_control",primitive.Range);
                        // Native ngspice admits voltage-defined V/E/H branches;
                        // direct inductor control is not this qualified profile.
                        if(controller.Family is not ("V" or "E" or "H"))throw new BridgeFailure("current_control_not_voltage_branch",reference.Range);
                        elements.Add(primitive.Family=="F"?new Cccs(id,p,n,controller.Id,value):new Ccvs(id,p,n,controller.Id,value));
                    }
                    else if(primitive.Family is "E" or "G")
                    {
                        if(primitive.Control==null)throw new BridgeFailure("unsupported_control_profile",primitive.Range);
                        var cp=Node(primitive.Control.P.Text);var cn=Node(primitive.Control.N.Text);
                        elements.Add(Controlled(id,p,n,cp,cn,value,primitive.Family=="E"));
                    }
                    else if(dcOpen)elements.Add(new Vccs(id,p,n,p,n,0)); // Exact open with stable terminals and wire ID.
                    // I(p->n) = (V(p)-V(n))/R, including its negative slope.
                    // Reuse the native active-source law; do not weaken the
                    // native passive resistor's positive-resistance invariant.
                    else if(primitive.Family=="R"&&value<0)elements.Add(new Vccs(id,p,n,p,n,1/value));
                    else elements.Add(primitive.Family switch{"R"=>new Resistor(id,p,n,value),"C"=>new Capacitor(id,p,n,value),"L"=>new Inductor(id,p,n,value),"V"=>new Voltage(id,p,n,value),_=>new Current(id,p,n,value)});
                    if(selected&&primitive.Family is ("V" or "I"))
                    {
                        // Degree-to-radian multiplication avoids an overflowing
                        // intermediate phase*pi for otherwise finite angles.
                        var radians=phase*(Math.PI/180.0);
                        acSources.Add(new(id,magnitude*Math.Cos(radians),magnitude*Math.Sin(radians)));
                    }
                    if(waveformSyntax!=null)sourceWaveforms.Add(new(id,waveformSyntax.Kind,waveformValues,primitive.Range));
                    origins.Add(new(id,primitive.Name,path,primitive.Range){NativeBranchName=primitive.Family is "V" or "L" or "E" or "H"?primitive.Name:null});
                }
                foreach(var instance in catalog.XspiceInstances.Where(i=>i.ScopeId==scope))
                {
                    if(!selected)throw new BridgeFailure("unsupported_active_card",instance.Range);
                    foreach(var port in instance.Ports.Where(p=>p.IsVector)){
                        var vectorFailure=groundBinding!.CheckVector(port,scope);
                        if(vectorFailure!=null)throw new BridgeFailure(vectorFailure.Code,vectorFailure.Range);
                    }
                    if(!names.Add(instance.Name))throw new BridgeFailure("duplicate_element",instance.Range);
                    var modelLookup=catalog.Lookup(DeclarationKind.Model,instance.Model.Text,scope);
                    if(modelLookup is {Status:NameLookupStatus.Found,Provisional:false}&&modelLookup.Candidates.Single().ModelFamily?.Equals("summer",StringComparison.OrdinalIgnoreCase)==true)
                    {
                        var result=XspiceSummerLowering.Prepare(catalog,instance,environment);
                        if(!result.Success)throw new BridgeFailure(result.Diagnostics[0].Code,result.Diagnostics[0].Range);
                        var sum=result.Summer!;var output=Node(sum.OutputP.Text);var ground=Node(sum.OutputN.Text);
                        if(output==ground)throw new BridgeFailure("shorted_xspice_output",sum.Range);
                        if(elements.Count+sum.Inputs.Length+1>limits.MaxElements)throw new BridgeFailure("element_budget",sum.Range);
                        var previous=output;var index=0;
                        foreach(var input in sum.Inputs)
                        {
                            var controlP=Node(input.P.Text);var controlN=Node(input.N.Text);
                            if(nodes.Count>=limits.MaxNodes)throw new BridgeFailure("node_budget",sum.Range);
                            var next=nodes.Count;nodes.Add("n"+next.ToString(System.Globalization.CultureInfo.InvariantCulture));
                            var summerId="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                            elements.Add(Controlled(summerId,previous,next,controlP,controlN,input.Gain,true));
                            origins.Add(new(summerId,index==0?sum.Name:sum.Name+"$term"+index,path,sum.Range){NativeBranchName=index==0?sum.Name:null});
                            previous=next;index++;
                        }
                        var offsetId="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                        elements.Add(new Voltage(offsetId,previous,ground,sum.Offset));
                        origins.Add(new(offsetId,sum.Name+"$offset",path,sum.Range));acSources.Add(new(offsetId,0,0));
                        continue;
                    }
                    var lowered=XspiceGainLowering.Prepare(catalog,instance,environment);
                    if(!lowered.Success)throw new BridgeFailure(lowered.Diagnostics[0].Code,lowered.Diagnostics[0].Range);
                    var gain=lowered.Gain!;var p=Node(gain.OutputP.Text);var n=Node(gain.OutputN.Text);var cp=Node(gain.InputP.Text);var cn=Node(gain.InputN.Text);
                    if(p==n)throw new BridgeFailure("shorted_xspice_output",gain.Range);
                    if(gain.CurrentInput||gain.CurrentOutput)
                    {
                        if(elements.Count+(gain.CurrentInput?2:1)>limits.MaxElements)throw new BridgeFailure("element_budget",gain.Range);
                        var wire="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                        var sensor=wire+"_sense";
                        // The zero-volt branch draws the native input current.
                        // Output current flows from P to N, including single-ended outputs.
                        if(gain.CurrentInput)
                        {
                            if(cp==cn)throw new BridgeFailure("shorted_xspice_current_input",gain.Range);
                            elements.Add(new Voltage(sensor,cp,cn,0));acSources.Add(new(sensor,0,0));
                            origins.Add(new(sensor,gain.Name+"$sense",path,gain.Range));
                        }
                        elements.Add(gain.CurrentInput
                            ?gain.CurrentOutput?new Cccs(wire,p,n,sensor,gain.Gain):new Ccvs(wire,p,n,sensor,gain.Gain)
                            :Controlled(wire,p,n,cp,cn,gain.Gain,false));
                        origins.Add(new(wire,gain.Name,path,gain.Range){NativeBranchName=gain.CurrentOutput?null:gain.Name});
                        continue;
                    }
                    if(elements.Count+(gain.Offset==0?1:2)>limits.MaxElements)throw new BridgeFailure("element_budget",gain.Range);
                    var id="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);var mid=n;
                    if(gain.Offset!=0){if(nodes.Count>=limits.MaxNodes)throw new BridgeFailure("node_budget",gain.Range);mid=nodes.Count;nodes.Add("n"+mid.ToString(System.Globalization.CultureInfo.InvariantCulture));}
                    elements.Add(Controlled(id,p,mid,cp,cn,gain.Gain,true));origins.Add(new(id,gain.Name,path,gain.Range){NativeBranchName=gain.Name});
                    if(gain.Offset!=0){
                        var offsetId="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                        elements.Add(new Voltage(offsetId,mid,n,gain.Offset));origins.Add(new(offsetId,gain.Name+"$offset",path,gain.Range));
                        acSources.Add(new(offsetId,0,0));
                    }
                }
                var resistorCurrentSensors=new Dictionary<string,string>(StringComparer.Ordinal);
                string CurrentController(SourceSyntax reference)
                {
                    if(!frameIds.TryGetValue(reference.Text,out var controller))throw new BridgeFailure("missing_current_control",reference.Range);
                    if(controller.Family is "V" or "E" or "H")return controller.Id;
                    if(controller.Family!="R")throw new BridgeFailure("current_control_not_voltage_branch",reference.Range);
                    if(resistorCurrentSensors.TryGetValue(controller.Id,out var existing))return existing;
                    var index=elements.FindIndex(e=>e.Id==controller.Id);
                    if(index<0||elements[index] is not Resistor resistor)throw new BridgeFailure("unsupported_resistor_current_probe",reference.Range);
                    if(elements.Count>=limits.MaxElements)throw new BridgeFailure("element_budget",reference.Range);
                    // A zero-volt series branch reads the physical P-to-N current
                    // without inferring it from a possibly AC-dependent R value.
                    // Keep the original resistor ID for AC replacement and source
                    // provenance, and never expose the synthetic branch as native.
                    var inner=PrivateNode();var sensor="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                    var rewrite=RewriteResistorCurrent(resistor,sensor,inner);
                    elements[index]=rewrite.Physical;elements.Add(rewrite.Sensor);
                    acSources.Add(rewrite.Ac);origins.Add(new(sensor,reference.Text+"$sense",path,reference.Range));
                    resistorCurrentSensors.Add(controller.Id,sensor);return sensor;
                }
                foreach(var instance in catalog.BehavioralSources.Where(i=>i.ScopeId==scope))
                {
                    if(!selected)throw new BridgeFailure("unsupported_active_card",instance.Range);
                    if(!names.Add(instance.Name))throw new BridgeFailure("duplicate_element",instance.Range);
                    var lowered=requested?BehavioralSourceLowering.PrepareRequested(catalog,instance,environment,limits.TemperatureCelsius):BehavioralSourceLowering.Prepare(catalog,instance,environment);
                    if(!lowered.Success)throw new BridgeFailure(lowered.Diagnostics[0].Code,lowered.Diagnostics[0].Range);
                    var source=lowered.Source!;var p=Node(source.P.Text);var n=Node(source.N.Text);
                    if(p==n)throw new BridgeFailure("shorted_behavior_output",source.Range);
                    var currentForm=source.BranchCurrentForm??(source.BranchCurrentReference is {} singleCurrent
                        ?new AffineBranchCurrentForm(0,[new(singleCurrent,1)]):null);
                    if(currentForm is not null)
                    {
                        var currentPrevious=p;var index=0;
                        foreach(var term in currentForm.Terms)
                        {
                            var reference=term.Branch;
                            // Resolve even zero coefficients: cancelled or
                            // unsupported references must not become implicit zero.
                            var controller=CurrentController(reference);
                            if(elements.Count>=limits.MaxElements)throw new BridgeFailure("element_budget",source.Range);
                            var id="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                            var last=index==currentForm.Terms.Length-1&&currentForm.Offset==0;
                            var next=source.Quantity==BehavioralQuantity.Voltage&&!last?PrivateNode():n;
                            elements.Add(source.Quantity==BehavioralQuantity.Current
                                ?new Cccs(id,p,n,controller,term.Coefficient):new Ccvs(id,currentPrevious,next,controller,term.Coefficient));
                            origins.Add(new(id,index==0?source.Name:source.Name+"$term"+index,path,source.Range){NativeBranchName=index==0&&source.Quantity==BehavioralQuantity.Voltage?source.Name:null});
                            currentPrevious=next;index++;
                        }
                        if(currentForm.Offset!=0)
                        {
                            if(elements.Count>=limits.MaxElements)throw new BridgeFailure("element_budget",source.Range);
                            var id="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                            elements.Add(source.Quantity==BehavioralQuantity.Current?new Current(id,p,n,currentForm.Offset):new Voltage(id,currentPrevious,n,currentForm.Offset));
                            origins.Add(new(id,source.Name+"$offset",path,source.Range));acSources.Add(new(id,0,0));
                        }
                        continue;
                    }
                    if(source.TimeExpression is {} timeExpression)
                    {
                        if(elements.Count>=limits.MaxElements)throw new BridgeFailure("element_budget",source.Range);
                        var id="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                        elements.Add(source.Quantity==BehavioralQuantity.Voltage
                            ?new Voltage(id,p,n,source.Offset):new Current(id,p,n,source.Offset));
                        origins.Add(new(id,source.Name,path,source.Range){NativeBranchName=source.Quantity==BehavioralQuantity.Voltage?source.Name:null});
                        timeSources.Add(new(id,timeExpression));acSources.Add(new(id,0,0));
                        continue;
                    }
                    if(source.Runtime is {} runtime)
                    {
                        if(elements.Count>=limits.MaxElements)throw new BridgeFailure("element_budget",source.Range);
                        var id="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                        elements.Add(new BehavioralVoltage(id,p,n,Node(runtime.Cp.Text),Node(runtime.Cn.Text),runtime.Expression));
                        origins.Add(new(id,source.Name,path,source.Range){NativeBranchName=source.Name});
                        continue;
                    }
                    if(source.VoltageDerivative is {} derivative)
                    {
                        // The constrained auxiliary has I(E)=-C*dVaff/dt.
                        // A signed CCCS transfers the original current law
                        // without adding a negative passive storage element.
                        var auxiliary=PrivateNode();var sensor=EmitFactor(derivative.Control,auxiliary);
                        AddInternal(new Capacitor(NextId(),auxiliary,0,Math.Abs(derivative.Farads)));
                        if(elements.Count>=limits.MaxElements)throw new BridgeFailure("element_budget",source.Range);
                        var id=NextId();elements.Add(new Cccs(id,p,n,sensor,-Math.Sign(derivative.Farads)));
                        origins.Add(new(id,source.Name,path,source.Range));continue;
                    }
                    // Ground substitution can make a named voltage term
                    // identically zero. Remove it before allocating auxiliaries
                    // or checking element budgets; retain the offset source.
                    var terms=source.Terms.Select(t=>(Control:Node(t.Node.Text),t.Coefficient)).Where(t=>t.Control!=0).ToList();
                    foreach(var product in source.Products)
                    {
                        // One-ohm sensing converts the left numeric voltage to a
                        // signed branch current. A zero-offset native multiplier
                        // injects -coefficient*left*right amperes into a one-ohm
                        // output, reproducing the numeric voltage law directly.
                        var left=PrivateNode();var control=EmitFactor(product.Left,left);
                        var right=PrivateNode();EmitFactor(product.Right,right);
                        AddInternal(new Resistor(NextId(),left,0,1));
                        var output=PrivateNode();
                        AddInternal(new VoltageScaledCccs(NextId(),output,0,right,0,control,product.Coefficient,1){FactorOffset=0});
                        AddInternal(new Resistor(NextId(),output,0,1));
                        terms.Add((output,1));
                    }
                    string NextId()=>"e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                    void AddInternal(Element element)
                    {
                        if(elements.Count>=limits.MaxElements)throw new BridgeFailure("element_budget",source.Range);
                        elements.Add(element);
                        origins.Add(new(element.Id,"$internal:"+source.Name+":"+element.Id,path,source.Range));
                    }
                    string EmitFactor(AffineVoltageForm factor,int output)
                    {
                        var effective=factor.Terms.Select(t=>(Control:Node(t.Node.Text),t.Coefficient)).Where(t=>t.Control!=0).ToArray();
                        if(effective.Length==1&&factor.Offset==0)
                        {
                            // A VCVS already provides the sensed branch. Avoid a
                            // redundant zero-source equality chain in the MNA.
                            var direct=NextId();AddInternal(new Vcvs(direct,output,0,effective[0].Control,0,effective[0].Coefficient));return direct;
                        }
                        var previous=output;
                        foreach(var term in factor.Terms)
                        {
                            var controlNode=Node(term.Node.Text);if(controlNode==0)continue;
                            var next=PrivateNode();AddInternal(new Vcvs(NextId(),previous,next,controlNode,0,term.Coefficient));previous=next;
                        }
                        var id=NextId();AddInternal(new Voltage(id,previous,0,factor.Offset));
                        acSources.Add(new(id,0,0));return id;
                    }
                    if(source.Quantity==BehavioralQuantity.Current&&source.Products.IsEmpty&&terms.Count>1)
                    {
                        // Evaluate the affine law in voltage-constraint rows,
                        // then convert its numeric value through one siemens.
                        // Splitting g*(Vp-Vn) into opposing g*Vp and g*Vn
                        // current injections loses small KCL terms at large
                        // common-mode bias. The auxiliary is internal and the
                        // original root observables and law are unchanged.
                        var control=PrivateNode();
                        EmitFactor(new AffineVoltageForm(0,source.Terms),control);
                        terms.Clear();terms.Add((control,1));
                    }
                    if(elements.Count+terms.Count+1>limits.MaxElements)throw new BridgeFailure("element_budget",source.Range);
                    var previous=p;var termIndex=0;
                    foreach(var term in terms)
                    {
                        var control=term.Control;var id="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                        var next=n;
                        if(source.Quantity==BehavioralQuantity.Voltage)
                        {
                            if(nodes.Count>=limits.MaxNodes)throw new BridgeFailure("node_budget",source.Range);
                            next=nodes.Count;nodes.Add("n"+next.ToString(System.Globalization.CultureInfo.InvariantCulture));
                            elements.Add(new Vcvs(id,previous,next,control,0,term.Coefficient));previous=next;
                        }
                        else elements.Add(new Vccs(id,p,n,control,0,term.Coefficient));
                        var original=termIndex++==0;
                        origins.Add(new(id,original?source.Name:source.Name+"$term"+termIndex,path,source.Range){NativeBranchName=original&&source.Quantity==BehavioralQuantity.Voltage?source.Name:null});
                    }
                    // A constant contributes DC bias only. Explicit zero AC
                    // prevents the independent-source default from exciting it.
                    var offsetId="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                    elements.Add(source.Quantity==BehavioralQuantity.Voltage?new Voltage(offsetId,previous,n,source.Offset):new Current(offsetId,p,n,source.Offset));
                    origins.Add(new(offsetId,termIndex==0?source.Name:source.Name+"$offset",path,source.Range){NativeBranchName=termIndex==0&&source.Quantity==BehavioralQuantity.Voltage?source.Name:null});acSources.Add(new(offsetId,0,0));
                }
                double Evaluate(SourceSyntax valueSyntax)
                {
                    var scalar=ParameterEvaluator.EvaluateValue(catalog,environment,valueSyntax);
                    if(scalar.Value is not {} result)throw new BridgeFailure(scalar.Diagnostics[0].Code,scalar.Diagnostics[0].Range);
                    return result;
                }
                foreach(var observedCall in bound[scope])
                {
                    var call=selected&&observedCall.Header.Family=="M"?InstanceBinder.ResolveGeometry(catalog,observedCall,environment):observedCall;
                    if(observedCall.Code=="model_geometry_required"&&call.Status!=BindingStatus.Bound)throw new BridgeFailure(call.Code,call.Header.Range);
                    if(!names.Add(call.Header.Name))throw new BridgeFailure("duplicate_element",call.Header.Range);
                    if(selected&&call.Header.Family=="O")
                    {
                        if(!LtraPreparation.TryBind(catalog,environment,call,out var lineModel,out var historyControls))throw new BridgeFailure("unsupported_ltra_profile",call.Header.Range);
                        if(elements.Count>=limits.MaxElements)throw new BridgeFailure("element_budget",call.Header.Range);
                        var lineId="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                        var p=Node(call.Ports[0].Actual.Text);var n=Node(call.Ports[1].Actual.Text);var p2=Node(call.Ports[2].Actual.Text);var n2=Node(call.Ports[3].Actual.Text);
                        if(p==n||p2==n2)throw new BridgeFailure("shorted_ltra_port",call.Header.Range);
                        elements.Add(new Ltra(lineId,p,n,p2,n2,lineModel!){HistoryControls=historyControls});
                        origins.Add(new(lineId,call.Header.Name,path,call.Header.Range));continue;
                    }
                    if(selected&&call.Header.Family=="M")
                    {
                        if(BsimSoiFdPreparation.IsFdSelector(call))
                        {
                            if(!requested || fdOptions.Length!=1 || !BsimSoiFdPreparation.IsReference(catalog,environment,call))
                                throw new BridgeFailure("unsupported_bsim_soi_fd_profile",call.Header.Range);
                            if(elements.Count>=limits.MaxElements)throw new BridgeFailure("element_budget",call.Header.Range);
                            var fdId="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                            elements.Add(new BsimSoiFdReference(fdId,Node(call.Ports[0].Actual.Text),
                                Node(call.Ports[2].Actual.Text),Node(call.Ports[1].Actual.Text),Node(call.Ports[3].Actual.Text)));
                            origins.Add(new(fdId,call.Header.Name,path,call.Header.Range));
                            continue;
                        }
                        if(Bsim1Preparation.IsSelector(call))
                        {
                            if(!Bsim1Preparation.TryBind(catalog,environment,call,limits.TemperatureCelsius,out var model))throw new BridgeFailure("unsupported_bsim1_profile",call.Header.Range);
                            if(limits.DeviceGminSiemens is {} gmin)model=model! with{GminSiemens=gmin};
                            var bsimId="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                            var drain=Node(call.Ports[0].Actual.Text);var gate=Node(call.Ports[1].Actual.Text);var bsimSource=Node(call.Ports[2].Actual.Text);var bulk=Node(call.Ports[3].Actual.Text);
                            var inner=PrivateNode();var internals=model!.InternalNodeNames.Select(_=>PrivateNode()).ToArray();
                            if(elements.Count+2>limits.MaxElements)throw new BridgeFailure("element_budget",call.Header.Range);
                            elements.Add(new Voltage(bsimId,drain,inner,0));elements.Add(new Bsim1(bsimId+"_native",inner,bsimSource,gate,bulk,internals,model));origins.Add(new(bsimId,call.Header.Name,path,call.Header.Range));continue;
                        }
                        if(Bsim482Preparation.IsSelector(call))
                        {
                            if(!Bsim482Preparation.TryBind(catalog,environment,call,limits.TemperatureCelsius,out var model))throw new BridgeFailure("unsupported_bsim482_profile",call.Header.Range);
                            if(limits.DeviceGminSiemens is {} gmin)model=model! with{GminSiemens=gmin};
                            var bsimId="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                            var drain=Node(call.Ports[0].Actual.Text);var gate=Node(call.Ports[1].Actual.Text);var bsimSource=Node(call.Ports[2].Actual.Text);var bulk=Node(call.Ports[3].Actual.Text);
                            var inner=PrivateNode();var internals=model!.InternalNodeNames.Select(_=>PrivateNode()).ToArray();
                            if(elements.Count+2>limits.MaxElements)throw new BridgeFailure("element_budget",call.Header.Range);
                            elements.Add(new Voltage(bsimId,drain,inner,0));elements.Add(new Bsim482(bsimId+"_native",inner,bsimSource,gate,bulk,internals,model));origins.Add(new(bsimId,call.Header.Name,path,call.Header.Range));continue;
                        }
                        if(Mos1Preparation.Bsim3Diagnostic(call)=="bsim3_kernel_unavailable")
                        {
                            if(!Bsim330Preparation.TryBind(catalog,environment,call,out var nativeModel))
                                throw new BridgeFailure("unsupported_bsim330_parameters",call.Header.Range);
                            var drain=Node(call.Ports[0].Actual.Text);
                            var gate=Node(call.Ports[1].Actual.Text);
                            var sourceNode=Node(call.Ports[2].Actual.Text);
                            var bulk=Node(call.Ports[3].Actual.Text);
                            var nativeId="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                            var inner=PrivateNode();
                            if(elements.Count+2>limits.MaxElements)throw new BridgeFailure("element_budget",call.Header.Range);
                            elements.Add(new Voltage(nativeId,drain,inner,0));
                            elements.Add(new Bsim330(nativeId+"_native",inner,sourceNode,gate,bulk,nativeModel!));
                            origins.Add(new(nativeId,call.Header.Name,path,call.Header.Range));
                            continue;
                        }
                        if(!Mos1Preparation.TryPrepare(catalog,environment,call,out var mos,out var error))throw new BridgeFailure(error!.Code,error.Range);
                        var d=Node(call.Ports[0].Actual.Text);var g=Node(call.Ports[1].Actual.Text);var source=Node(call.Ports[2].Actual.Text);var b=Node(call.Ports[3].Actual.Text);
                        var id="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                        mos!.Append(id,d,g,source,b,PrivateNode,element=>{if(elements.Count>=limits.MaxElements)throw new BridgeFailure("element_budget",call.Header.Range);elements.Add(element);});
                        origins.Add(new(id,call.Header.Name,path,call.Header.Range));continue;
                    }
                    if(selected&&call.Header.Family=="J")
                    {
                        if(!JfetPreparation.TryPrepare(catalog,environment,call,out var jfet,out var error))
                            throw new BridgeFailure(error.Code,error.Range);
                        var d=Node(call.Ports[0].Actual.Text);var g=Node(call.Ports[1].Actual.Text);var source=Node(call.Ports[2].Actual.Text);
                        var id="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                        hasJfet = true;
                        jfet!.Append(id,d,g,source,g,PrivateNode,element=>{if(elements.Count>=limits.MaxElements)throw new BridgeFailure("element_budget",call.Header.Range);elements.Add(element);});
                        origins.Add(new(id,call.Header.Name,path,call.Header.Range));continue;
                    }
                    if(selected&&call.Header.Family=="Q")
                    {
                        if(VbicPreparation.IsSelector(call)){
                            if(!VbicPreparation.TryBind(catalog,environment,call,limits.TemperatureCelsius,out var model))throw new BridgeFailure("unsupported_vbic_profile",call.Header.Range);
                            if(limits.DeviceGminSiemens is {} gmin)model=model! with{GminSiemens=gmin};
                            var qid="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                            var collector=Node(call.Ports[0].Actual.Text);var qb=Node(call.Ports[1].Actual.Text);var emitter=Node(call.Ports[2].Actual.Text);var substrate=call.Ports.Length==4?Node(call.Ports[3].Actual.Text):0;
                            var inner=PrivateNode();var internals=model!.InternalNodeNames.Select(_=>PrivateNode()).ToArray();
                            if(elements.Count+2>limits.MaxElements)throw new BridgeFailure("element_budget",call.Header.Range);
                            elements.Add(new Voltage(qid,collector,inner,0));elements.Add(new Vbic(qid+"_native",inner,emitter,qb,substrate,internals,model));origins.Add(new(qid,call.Header.Name,path,call.Header.Range));continue;
                        }
                        if(GpPreparation.IsSelector(call)){
                            if(!path.IsEmpty)throw new BridgeFailure("unsupported_gummel_poon_hierarchy",call.Header.Range);
                            GummelPoonModel model;GummelPoonPreparationInfo metadata;
                            try{model=GpPreparation.Bind(catalog,environment,call,limits.TemperatureCelsius,limits.DeviceGminSiemens??1e-12,out metadata);}
                            catch(InvalidDataException failure){throw new BridgeFailure(failure.Message,call.Header.Range);}
                            var gpId="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                            var collector=Node(call.Ports[0].Actual.Text);var qb=Node(call.Ports[1].Actual.Text);var emitter=Node(call.Ports[2].Actual.Text);var substrate=call.Ports.Length==4?Node(call.Ports[3].Actual.Text):0;
                            var inner=PrivateNode();var internals=model.InternalNodeNames.Select(_=>PrivateNode()).ToArray();
                            if(elements.Count+2>limits.MaxElements)throw new BridgeFailure("element_budget",call.Header.Range);
                            // This real zero-volt sensor measures total external collector
                            // current. Native @q[ic] is not universally the same quantity.
                            elements.Add(new Voltage(gpId,collector,inner,0));elements.Add(new GummelPoon(gpId+"_native",inner,emitter,qb,substrate,internals,model));
                            origins.Add(new(gpId,call.Header.Name,path,call.Header.Range){GummelPoon=metadata});continue;
                        }
                        if(!BjtPreparation.TryPrepare(catalog,environment,call,out var bjt,out var error))throw new BridgeFailure(error!.Code,error.Range);
                        var c=Node(call.Ports[0].Actual.Text);var b=Node(call.Ports[1].Actual.Text);var e=Node(call.Ports[2].Actual.Text);
                        var id="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                        bjt!.Append(id,c,b,e,call.Ports.Length==4?Node(call.Ports[3].Actual.Text):null,PrivateNode,element=>{if(elements.Count>=limits.MaxElements)throw new BridgeFailure("element_budget",call.Header.Range);elements.Add(element);});
                        origins.Add(new(id,call.Header.Name,path,call.Header.Range));continue;
                    }
                    if(selected&&call.Header.Family=="D")
                    {
                        if(!SemiconductorPreparation.TryDiode(catalog,environment,call,out var diode,out var seriesOhms,out var sidewall,out var error,limits.TemperatureCelsius))
                            throw new BridgeFailure(error!.Code,error.Range);
                        var p=Node(call.Ports[0].Actual.Text);var n=Node(call.Ports[1].Actual.Text);
                        // Keep the validated junction/observations; ground has no matrix unknown.
                        // Nonground self-stamp cancellation requires separate qualification.
                        if(p==n&&p!=0)throw new BridgeFailure("shorted_primitive",call.Header.Range);
                        if(elements.Count>=limits.MaxElements)throw new BridgeFailure("element_budget",call.Header.Range);
                        var id="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                        var junctionId=id;
                        if(sidewall!=null){
                            if(!path.IsEmpty||!call.Header.Name.All(c=>char.IsAsciiLetterOrDigit(c)||c=='_'))throw new BridgeFailure("unsupported_sidewall_probe_scope",call.Header.Range);
                            var sensed=PrivateNode();elements.Add(new Voltage(id,p,sensed,0));p=sensed;junctionId=id+"_bottom";
                        }
                        if(seriesOhms>0){
                            if(elements.Count>=limits.MaxElements-1)throw new BridgeFailure("element_budget",call.Header.Range);
                            // The series branch and charged intrinsic junction carry
                            // the same total terminal current; sidewalls use the outer sensor.
                            var intrinsic=PrivateNode();
                            elements.Add(new Resistor(id+"_rs",p,intrinsic,seriesOhms));
                            p=intrinsic;
                        }
                        if(limits.TemperatureCelsius==27&&call.Target is {ScopeId:0} model)
                            modelScalars.TryAdd("@"+model.Name+"[is]",diode!.SaturationAmps);
                        elements.Add(new SpiceDiode(junctionId,p,n,diode!));
                        if(sidewall!=null){
                            var terms=new List<string>{junctionId};
                            if(sidewall.Conduction is {} conduction)elements.Add(new SpiceDiode(id+"_side_current",p,n,conduction));
                            if(sidewall.Storage is {} storage){elements.Add(new JunctionStorage(id+"_side_charge",p,n,storage));terms.Add(id+"_side_charge");}
                            if(elements.Count>limits.MaxElements)throw new BridgeFailure("element_budget",call.Header.Range);
                            modelObservables.Add(new JunctionCapacitanceObservable(id,terms.ToArray()));
                            if(sidewall.InactiveNbv is {} range)devicePolicies.Add(new(call.Target!.ScopeId,"diode_parameter","NBV","diode_nbv_inactive_without_bv",range));
                        }
                        origins.Add(new(id,call.Header.Name,path,call.Header.Range){NativeCapacitanceName=sidewall==null?null:"@"+call.Header.Name.ToLowerInvariant()+"[cd]"});
                        continue;
                    }
                    if(selected&&call.Header.Family=="S")
                    {
                        if(call.Status!=BindingStatus.Bound)throw new BridgeFailure(call.Code,call.Header.Range);
                        var model=call.Target!;
                        if(model.ModelFamily!="vswitch"||model.HasOpaqueModelTerms||!call.Header.Parameters.IsEmpty)throw new BridgeFailure("unsupported_switch_profile",call.Header.Range);
                        var values=new Dictionary<string,double>(StringComparer.OrdinalIgnoreCase);
                        foreach(var parameter in model.Parameters)
                        {
                            if(parameter.Name is not {} name||!new[]{"ron","roff","von","voff"}.Contains(name,StringComparer.OrdinalIgnoreCase)||values.ContainsKey(name))throw new BridgeFailure("unsupported_switch_parameter",parameter.Range);
                            var value=ParameterEvaluator.EvaluateValue(catalog,environment,parameter.Value,model.ScopeId);
                            if(value.Value is not {} scalar)throw new BridgeFailure(value.Diagnostics[0].Code,value.Diagnostics[0].Range);
                            values.Add(name,scalar);
                        }
                        if(values.Count!=4)throw new BridgeFailure("missing_switch_parameter",model.Range);
                        var ron=values["ron"];var roff=values["roff"];var von=values["von"];var voff=values["voff"];var span=von-voff;
                        if(ron<1e-3||roff<ron||roff>1e12||!double.IsFinite(span)||Math.Abs(span)<1e-12)throw new BridgeFailure("invalid_switch_parameter",model.Range);
                        var p=Node(call.Ports[0].Actual.Text);var n=Node(call.Ports[1].Actual.Text);var cp=Node(call.Ports[2].Actual.Text);var cn=Node(call.Ports[3].Actual.Text);
                        if(p==n)throw new BridgeFailure("shorted_primitive",call.Header.Range);
                        if(elements.Count>=limits.MaxElements)throw new BridgeFailure("element_budget",call.Header.Range);
                        var id="e"+elements.Count.ToString(System.Globalization.CultureInfo.InvariantCulture);
                        elements.Add(new PspiceSwitch(id,p,n,cp,cn,ron,roff,von,voff));origins.Add(new(id,call.Header.Name,path,call.Header.Range));
                        continue;
                    }
                    if(call.Header.Family!="X")throw new BridgeFailure("unsupported_active_card",call.Header.Range);
                    if(call.Status!=BindingStatus.Bound)throw new BridgeFailure(call.Code,call.Header.Range);
                    var childPorts=new Dictionary<string,int>(StringComparer.OrdinalIgnoreCase);
                    foreach(var port in call.Ports)
                    {
                        if(port.Formal!.Text=="0"&&!selected)throw new BridgeFailure("reserved_formal_ground",port.Formal.Range);
                        // Native automatic normalization precedes elaboration.
                        // A grounded formal ignores its actual, which must not
                        // allocate an unconnected matrix node or observable.
                        if(selected&&groundBinding!.IsGround(port.Formal.Text,call.Target!.BodyScopeId!.Value)){
                            childPorts.Add(port.Formal.Text,0);continue;
                        }
                        // A global formal is replaced before ordinary port
                        // substitution. Its unused actual must not create a
                        // floating matrix unknown or a fictitious observable.
                        childPorts.Add(port.Formal.Text,Node(selected&&globalNames.Contains(port.Formal.Text)?port.Formal.Text:port.Actual.Text));
                    }
                    var child=ParameterEvaluator.ForInstance(catalog,call,environment);
                    if(!child.Success)throw new BridgeFailure(child.Diagnostics[0].Code,child.Diagnostics[0].Range);
                    Expand(call.Target!.BodyScopeId!.Value,child,childPorts,path.Add(call.Header.Name),depth+1);
                }
            }
            finally{active.Remove(scope);}
            int Node(string name)
            {
                if(name=="0"||selected&&groundBinding!.IsGround(name,scope))return 0;
                if(selected&&globalNames.Contains(name)){
                    if(globalNodes.TryGetValue(name,out var global))return global;
                    if(nodes.Count>=limits.MaxNodes)throw new BridgeFailure("node_budget",catalog.Scopes[scope].Range);
                    global=nodes.Count;var globalWire="n"+global.ToString(System.Globalization.CultureInfo.InvariantCulture);nodes.Add(globalWire);globalNodes.Add(name,global);roots[name]=globalWire;return global;
                }
                if(ports.TryGetValue(name,out var index))return index;
                if(!localNodes.TryGetValue(frame,out var table)){table=new(StringComparer.OrdinalIgnoreCase);localNodes.Add(frame,table);}
                if(table.TryGetValue(name,out index))return index;
                if(nodes.Count>=limits.MaxNodes)throw new BridgeFailure("node_budget",catalog.Scopes[scope].Range);
                index=nodes.Count;var wire="n"+index.ToString(System.Globalization.CultureInfo.InvariantCulture);nodes.Add(wire);table.Add(name,index);
                if(scope==0)roots[name]=wire;
                else {
                    var nativeName=string.Join('.',path)+"."+name;
                    if(internalNodes.TryGetValue(nativeName,out var existing)&&existing!=wire)
                        throw new BridgeFailure("ambiguous_native_internal_node",catalog.Scopes[scope].Range);
                    internalNodes[nativeName]=wire;
                }
                return index;
            }
            int PrivateNode()
            {
                if(nodes.Count>=limits.MaxNodes)throw new BridgeFailure("node_budget",catalog.Scopes[scope].Range);
                var index=nodes.Count;nodes.Add("n"+index.ToString(System.Globalization.CultureInfo.InvariantCulture));return index;
            }
        }
        Element Controlled(string id,int p,int n,int cp,int cn,double coefficient,bool voltage)
        {
            if(cp!=cn)return voltage?new Vcvs(id,p,n,cp,cn,coefficient):new Vccs(id,p,n,cp,cn,coefficient);
            // The exact difference of identical controls is zero. Preserve a
            // voltage-output branch/current identity while avoiding invalid
            // controls, and explicitly suppress independent-source AC defaults.
            acSources.Add(new(id,0,0));
            return voltage?new Voltage(id,p,n,0):new Current(id,p,n,0);
        }
    }
    // Pure preparation rewrite: the original P-to-N current traverses a zero-V
    // branch first. Explicit zero AC keeps the synthetic measurement inert.
    private static (Resistor Physical,Voltage Sensor,AcSourcePhasor Ac) RewriteResistorCurrent(Resistor original,string id,int inner)=>
        (original with{P=inner},new Voltage(id,original.P,inner,0),new AcSourcePhasor(id,0,0));
    private sealed class BridgeFailure(string code,SourceRange? range):Exception(code)
    {internal string Code{get;}=code;internal SourceRange? Range{get;}=range;}
}
