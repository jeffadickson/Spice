using System.Collections.Immutable;
using System.Numerics;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Simulator.Client;
using Simulator.Syntax;
namespace Simulator.Frontend;

/// <summary>Physical field differentiated by a symmetric two-scale stencil.</summary>
public enum LinearSensitivityBasis
{
    /// <summary>Resistance in ohms.</summary>
    Resistance,
    /// <summary>Capacitance in farads.</summary>
    Capacitance,
    /// <summary>Inductance in henries.</summary>
    Inductance,
    /// <summary>Independent DC voltage in volts.</summary>
    DcVoltage,
    /// <summary>Independent DC current in amperes.</summary>
    DcCurrent,
    /// <summary>AC magnitude in source volts or amperes.</summary>
    AcMagnitude,
    /// <summary>AC source phase in degrees.</summary>
    AcPhase
}
/// <summary>One declared derivative, with its chain rule and explicit inactive model-law reason.</summary>
public sealed record LinearSensitivityParameter(string Name,string? Unit,string WireId,LinearSensitivityBasis Basis,double ChainFactor,string? InactiveReason);
/// <summary>One finite selected-output derivative. Value is dV/d(parameter), not normalized.</summary>
public sealed record LinearSensitivityVector(string Name,string? Unit,Complex Value,string? InactiveReason);
/// <summary>Actual coarse and fine stencil derivatives before secondary-parameter chain rules.</summary>
public sealed record LinearSensitivityMeasurement(string WireId,LinearSensitivityBasis Basis,double Nominal,double Step,Complex Coarse,Complex Fine);
/// <summary>Atomic selected-profile result; no derivative values are published on failure.</summary>
public sealed record LinearSensitivityResult(ImmutableArray<LinearSensitivityVector> Vectors,BridgeDiagnostic? Diagnostic)
{
    /// <summary>Managed typed-plan content identity, distinct from the native per-request digest.</summary>
    public string? PlanFingerprint {get;init;}
    /// <summary>Executed numerical witnesses for every active basis; empty on atomic failure.</summary>
    public ImmutableArray<LinearSensitivityMeasurement> Measurements {get;init;}=[];
    /// <summary>Every declared field was evaluated or has a qualified inactive-law reason.</summary>
    public bool Success=>Diagnostic is null;
}
/// <summary>Selected explicit-root linear circuit. This alone does not execute the input's control program.</summary>
public sealed class LinearSensitivityPlan
{
    internal LinearSensitivityPlan(SimulationRequest? request,string? positive,string? negative,double? frequency,
        ImmutableArray<LinearSensitivityParameter> parameters,ImmutableDictionary<string,double> phases,BridgeDiagnostic? diagnostic)
    {
        Request=request;Positive=positive;Negative=negative;FrequencyHz=frequency;Parameters=parameters;Phases=phases;Diagnostic=diagnostic;
        if(request!=null)Fingerprint=Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(JsonSerializer.Serialize(
            new LinearSensitivityFingerprint("linear-sensitivity-plan-v1",JsonSerializer.Serialize(request,WireFormat.Options),positive,negative,frequency,parameters,phases.OrderBy(p=>p.Key,StringComparer.Ordinal).ToArray()),LinearSensitivityJsonContext.Default.LinearSensitivityFingerprint)))).ToLowerInvariant();
    }
    internal SimulationRequest? Request {get;}
    internal string? Positive {get;}
    internal string? Negative {get;}
    internal ImmutableDictionary<string,double> Phases {get;}
    /// <summary>Unperturbed public native request, retained for reproducible archives.</summary>
    public SimulationRequest? BaseRequest=>Request is {} request?request with{
        Circuit=request.Circuit with{Nodes=request.Circuit.Nodes.ToArray(),Elements=request.Circuit.Elements.ToArray()},
        Analysis=request.Analysis is Ac ac?ac with{FrequenciesHz=ac.FrequenciesHz.ToArray(),SourcePhasors=ac.SourcePhasors?.ToArray()}:request.Analysis}:null;
    /// <summary>Content identity for this selected circuit/output/population; not a cross-version semantic cache key.</summary>
    public string? Fingerprint {get;}
    /// <summary>Positive native node identity; null denotes ground.</summary>
    public string? PositiveNativeNode=>Positive;
    /// <summary>Negative native node identity; null denotes ground.</summary>
    public string? NegativeNativeNode=>Negative;
    /// <summary>Original source phase in degrees, including zero-magnitude sources.</summary>
    public ImmutableDictionary<string,double> SourcePhases=>Phases;
    /// <summary>Hz for AC; absent for DC.</summary>
    public double? FrequencyHz {get;}
    /// <summary>Complete derivative population for this explicitly bounded device profile.</summary>
    public ImmutableArray<LinearSensitivityParameter> Parameters {get;}
    /// <summary>Source admission failure, absent when ready for numerical execution.</summary>
    public BridgeDiagnostic? Diagnostic {get;}
    /// <summary>Preparation only, not numerical convergence or original-program success.</summary>
    public bool Success=>Request is not null&&Diagnostic is null;
}

/// <summary>Two-scale finite perturbation driver for bare root RLC/V/I at nominal temperature.</summary>
/// <remarks>Reuses the public native solver. Explicit value precedence, nominal-temperature
/// coefficients, noise-only fields and RF-only fields explain inactive columns; unsupported
/// model/geometry/temperature profiles refuse rather than being assigned zero.</remarks>
public static class LinearSensitivitySelection
{
    /// <summary>Binds a voltage output and the full default-device parameter inventory, without running controls.</summary>
    public static LinearSensitivityPlan Prepare(DeckSyntax syntax,string positive,string negative="0",double? frequencyHz=null,string backend="lu")
    {
        LinearSensitivityPlan Fail(string code)=>new(null,null,null,frequencyHz,[],ImmutableDictionary<string,double>.Empty,new(code,null));
        if(syntax.Status!="accepted_structure"||syntax.Declarations is not {} catalog)return Fail("syntax_not_accepted");
        if(frequencyHz is {} hz&&(!double.IsFinite(hz)||hz<=0))return Fail("invalid_sensitivity_frequency");
        var ac=frequencyHz.HasValue;
        if(!catalog.Symbols.IsEmpty||!catalog.Parameters.IsEmpty||!catalog.Instances.IsEmpty||catalog.Primitives.Length is <1 or >16||
            catalog.Primitives.Any(p=>p.ScopeId!=0||p.Family is not ("R" or "C" or "L" or "V" or "I")||
                !ac&&p.Family is "C" or "L"||p.ResistorModel?.Parameters.Length>0||p.StorageParameters.Any(t=>t.Name!=null)||
                p.AcResistance!=null||p.Excitation?.Waveform!=null))return Fail("unsupported_linear_sensitivity_profile");
        var selected=OperatingPointSelection.Select(syntax,backend:backend);
        if(!selected.Success)return Fail(selected.Prepared.Diagnostics[0].Code);
        var prepared=selected.Prepared;var request=prepared.Request!;
        if(request.Circuit.Elements.Length!=catalog.Primitives.Length||request.Circuit.Elements.Any(e=>e is not (Resistor or Capacitor or Inductor or Voltage or Current)))
            return Fail("unsupported_linear_sensitivity_profile");
        string? Node(string name)=>name=="0"?null:prepared.RootNodes.GetValueOrDefault(name);
        var pnode=Node(positive);var nnode=Node(negative);
        if(positive!="0"&&pnode==null||negative!="0"&&nnode==null||pnode==nnode)return Fail("unsupported_sensitivity_output");
        var parameters=ImmutableArray.CreateBuilder<LinearSensitivityParameter>();
        var phases=ImmutableDictionary.CreateBuilder<string,double>();var environment=ParameterEvaluator.Evaluate(catalog);
        foreach(var origin in prepared.Origins)
        {
            var element=request.Circuit.Elements.Single(e=>e.Id==origin.WireId);
            var primitive=catalog.Primitives.Single(p=>p.Range==origin.Range);
            var name=origin.LocalName.ToLowerInvariant();
            void Add(string suffix,LinearSensitivityBasis basis,double factor,string denominator,string? reason=null)
                =>parameters.Add(new(name+suffix,"V/"+denominator,element.Id,basis,factor,reason));
            void Inactive(IEnumerable<string> suffixes,string reason)
            {foreach(var suffix in suffixes)parameters.Add(new(name+suffix,null,element.Id,LinearSensitivityBasis.Resistance,0,reason));}
            switch(element)
            {
                case Resistor r:
                    Add("",LinearSensitivityBasis.Resistance,1,"ohm");
                    if(ac)Add("_ac",LinearSensitivityBasis.Resistance,1,"ohm");
                    Add("_m",LinearSensitivityBasis.Resistance,-r.Ohms,"1");Add("_scale",LinearSensitivityBasis.Resistance,r.Ohms,"1");
                    Inactive([":r",":rsh",":narrow",":short","_l","_w"],"explicit_instance_resistance_overrides_model_and_geometry");
                    Inactive([":tc1",":tc2",":tce","_tc","_tc2","_tce","_temp","_dtemp"],"nominal_temperature_and_zero_default_temperature_coefficients");
                    Inactive([":af",":ef",":kf",":lf",":wf"],"noise_parameters_do_not_enter_DC_or_linear_AC_stamps");
                    Inactive([":bv_max","_bv_max"],"voltage_rating_is_not_a_constitutive_coefficient");break;
                case Capacitor c:
                    Add("",LinearSensitivityBasis.Capacitance,1,"F");Add("_m",LinearSensitivityBasis.Capacitance,c.Farads,"1");Add("_scale",LinearSensitivityBasis.Capacitance,c.Farads,"1");
                    Inactive([":cap",":cj",":cjsw",":del",":di",":narrow",":short",":thick","_l","_w"],"explicit_instance_capacitance_overrides_model_and_geometry");
                    Inactive([":tc1",":tc2","_tc1","_tc2","_temp","_dtemp"],"nominal_temperature_and_zero_default_temperature_coefficients");
                    Inactive(["_ic"],"initial_charge_does_not_enter_steady_linear_AC");
                    Inactive([":bv_max","_bv_max"],"voltage_rating_is_not_a_constitutive_coefficient");break;
                case Inductor l:
                    Add("",LinearSensitivityBasis.Inductance,1,"H");Add("_m",LinearSensitivityBasis.Inductance,-l.Henries,"1");Add("_scale",LinearSensitivityBasis.Inductance,l.Henries,"1");
                    Inactive([":csect",":dia",":ind",":length",":mu",":nt","_nt"],"explicit_instance_inductance_overrides_model_and_turns");
                    Inactive([":tc1",":tc2","_tc1","_tc2","_temp","_dtemp"],"nominal_temperature_and_zero_default_temperature_coefficients");
                    Inactive(["_ic"],"initial_flux_does_not_enter_steady_linear_AC");break;
                case Voltage or Current:
                    var current=element is Current;var dc=element is Current i?i.Amps:((Voltage)element).Volts;var unit=current?"A":"V";
                    if(ac)
                    {
                        if(primitive.Excitation?.AcMagnitude is {} amplitude&&ParameterEvaluator.EvaluateValue(catalog,environment,amplitude).Value is not >=0)
                            return Fail("unsupported_signed_sensitivity_ac_magnitude");
                        Inactive([""],"DC_bias_does_not_change_a_linear_AC_matrix");
                        Add("_acmag",LinearSensitivityBasis.AcMagnitude,1,unit);Add("_acphase",LinearSensitivityBasis.AcPhase,1,"degree");
                        var phase=primitive.Excitation?.AcPhase is {} source?ParameterEvaluator.EvaluateValue(catalog,environment,source).Value:0;
                        if(phase is not {} finite||!double.IsFinite(finite))return Fail("invalid_sensitivity_source_phase");
                        phases.Add(element.Id,finite);
                        if(current){var phasor=prepared.AcSources.SingleOrDefault(s=>s.Id==element.Id);var mag=phasor==null?0:double.Hypot(phasor.Real,phasor.Imag);Add("_m",LinearSensitivityBasis.AcMagnitude,mag,"1");}
                    }
                    else{Add("",current?LinearSensitivityBasis.DcCurrent:LinearSensitivityBasis.DcVoltage,1,unit);if(current)Add("_m",LinearSensitivityBasis.DcCurrent,dc,"1");}
                    if(!current)Inactive(["_freq","_phase","_pwr","_z0"],"RF_port_fields_are_unused_without_RF_port_excitation");break;
            }
        }
        if(parameters.Select(p=>p.Name).Distinct(StringComparer.OrdinalIgnoreCase).Count()!=parameters.Count)return Fail("ambiguous_sensitivity_identity");
        if(ac)request=request with{Analysis=new Ac([frequencyHz!.Value],prepared.AcSources.ToArray())};
        return new(request,pnode,nnode,frequencyHz,parameters.ToImmutable(),phases.ToImmutable(),null);
    }

    /// <summary>Runs converged coarse/fine central stencils; cancellation propagates and any failed field withholds every vector.</summary>
    public static async Task<LinearSensitivityResult> ExecuteAsync(LinearSensitivityPlan plan,SimulationClient client,CancellationToken cancellationToken=default)
    {
        ArgumentNullException.ThrowIfNull(plan);ArgumentNullException.ThrowIfNull(client);
        LinearSensitivityResult Fail(string code)=>new([],new(code,null));
        if(!plan.Success)return new([],plan.Diagnostic??new("invalid_sensitivity_plan",null));
        var request=plan.Request!;var elements=request.Circuit.Elements;
        var cache=new Dictionary<(string,LinearSensitivityBasis),Complex>();var vectors=ImmutableArray.CreateBuilder<LinearSensitivityVector>();
        var measurements=ImmutableArray.CreateBuilder<LinearSensitivityMeasurement>();
        // A fresh execution nonce and per-stencil ordinal prevent a previous
        // point (or an earlier run) from masquerading as another perturbation.
        var executionId=Guid.NewGuid().ToString("N");var solveOrdinal=0;
        try
        {
            foreach(var parameter in plan.Parameters)
            {
                cancellationToken.ThrowIfCancellationRequested();
                Complex derivative=0;
                if(parameter.InactiveReason==null)
                {
                    var key=(parameter.WireId,parameter.Basis);
                    if(!cache.TryGetValue(key,out derivative))
                    {
                        var element=elements.Single(e=>e.Id==parameter.WireId);
                        var value=parameter.Basis switch
                        {
                            LinearSensitivityBasis.Resistance=>((Resistor)element).Ohms,
                            LinearSensitivityBasis.Capacitance=>((Capacitor)element).Farads,
                            LinearSensitivityBasis.Inductance=>((Inductor)element).Henries,
                            LinearSensitivityBasis.DcVoltage=>((Voltage)element).Volts,
                            LinearSensitivityBasis.DcCurrent=>((Current)element).Amps,
                            LinearSensitivityBasis.AcPhase=>plan.Phases[element.Id],
                            LinearSensitivityBasis.AcMagnitude=>((Ac)request.Analysis).SourcePhasors!.Where(s=>s.Id==element.Id).Select(s=>double.Hypot(s.Real,s.Imag)).SingleOrDefault(),
                            _=>throw new InvalidDataException("invalid_sensitivity_basis")
                        };
                        var floor=parameter.Basis switch{LinearSensitivityBasis.Capacitance=>1e-16,LinearSensitivityBasis.Inductance=>1e-12,LinearSensitivityBasis.Resistance=>1e-7,_=>1e-7};
                        var step=Math.Max(Math.Abs(value)*1e-4,floor);
                        if(value+step==value||value-step==value||value+step/2==value||value-step/2==value)throw new InvalidDataException("sensitivity_stencil_not_representable");
                        var coarse=(await Solve(value+step)-await Solve(value-step))/(2*step);
                        var fine=(await Solve(value+step/2)-await Solve(value-step/2))/step;
                        if(!Finite(coarse)||!Finite(fine)||Complex.Abs(coarse-fine)>1e-7+1e-3*Math.Max(Complex.Abs(coarse),Complex.Abs(fine)))
                            throw new InvalidDataException("sensitivity_derivative_unstable");
                        derivative=fine;cache.Add(key,derivative);measurements.Add(new(element.Id,parameter.Basis,value,step,coarse,fine));

                        async Task<Complex> Solve(double perturbed)
                        {
                            SimulationRequest changed;
                            if(parameter.Basis is LinearSensitivityBasis.AcMagnitude or LinearSensitivityBasis.AcPhase)
                            {
                                var analysis=(Ac)request.Analysis;var old=analysis.SourcePhasors!.SingleOrDefault(s=>s.Id==element.Id);
                                var magnitude=parameter.Basis==LinearSensitivityBasis.AcMagnitude?perturbed:old==null?0:double.Hypot(old.Real,old.Imag);
                                var angle=(parameter.Basis==LinearSensitivityBasis.AcPhase?perturbed:plan.Phases[element.Id])*Math.PI/180;
                                var phasor=new AcSourcePhasor(element.Id,magnitude*Math.Cos(angle),magnitude*Math.Sin(angle));
                                changed=request with{Analysis=analysis with{SourcePhasors=analysis.SourcePhasors!.Where(s=>s.Id!=element.Id).Append(phasor).ToArray()}};
                            }
                            else
                            {
                                Element replacement=element switch{Resistor r=>r with{Ohms=perturbed},Capacitor c=>c with{Farads=perturbed},Inductor l=>l with{Henries=perturbed},Voltage v=>v with{Volts=perturbed},Current i=>i with{Amps=perturbed},_=>throw new InvalidDataException("invalid_sensitivity_element")};
                                changed=request with{Circuit=request.Circuit with{Elements=elements.Select(e=>e.Id==element.Id?replacement:e).ToArray()}};
                            }
                            changed=changed with{CaseId="sens_"+executionId+"_"+(solveOrdinal++).ToString(System.Globalization.CultureInfo.InvariantCulture)};
                            var response=await client.RunAsync(changed,cancellationToken);
                            if(!response.Succeeded)throw new InvalidDataException("sensitivity_solve_failed");
                            var manifest=response.ReadManifest();if(!manifest.Complete||manifest.CaseId!=changed.CaseId||manifest.Signals.Select(s=>s.Id).Distinct(StringComparer.Ordinal).Count()!=manifest.Signals.Length)throw new InvalidDataException("sensitivity_incomplete_result");
                            Complex[] values;
                            if(plan.FrequencyHz is {} hz)
                            {if(manifest.Samples.Length!=0||manifest.AcSamples.Length!=1||manifest.AcSamples[0].FrequencyHz!=hz)throw new InvalidDataException("sensitivity_result_grid");values=manifest.AcSamples[0].Values.Select(v=>new Complex(v.Real,v.Imag)).ToArray();}
                            else{if(manifest.AcSamples.Length!=0||manifest.Samples.Length!=1||manifest.Samples[0].TimeS!=0)throw new InvalidDataException("sensitivity_result_grid");values=manifest.Samples[0].Values.Select(v=>new Complex(v,0)).ToArray();}
                            if(values.Length!=manifest.Signals.Length||values.Any(v=>!Finite(v)))throw new InvalidDataException("sensitivity_result_shape");
                            Complex At(string? node){if(node==null)return Complex.Zero;var index=Array.FindIndex(manifest.Signals,s=>s.Id=="v("+node+")"&&s.Quantity=="voltage"&&s.Unit=="V");if(index<0)throw new InvalidDataException("sensitivity_missing_output");return values[index];}
                            return At(plan.Positive)-At(plan.Negative);
                        }
                    }
                    derivative*=parameter.ChainFactor;
                }
                if(!Finite(derivative))return Fail("sensitivity_nonfinite_derivative");
                vectors.Add(new(parameter.Name,parameter.Unit,derivative,parameter.InactiveReason));
            }
            return new(vectors.ToImmutable(),null){Measurements=measurements.ToImmutable(),PlanFingerprint=plan.Fingerprint};
        }
        catch(Exception error)when(error is InvalidDataException or IOException or InvalidOperationException or System.ComponentModel.Win32Exception or System.Text.Json.JsonException)
        {return Fail(error is InvalidDataException?error.Message:"sensitivity_transport_failed:"+error.GetType().Name);}
    }
    private static bool Finite(Complex value)=>double.IsFinite(value.Real)&&double.IsFinite(value.Imaginary);
}
