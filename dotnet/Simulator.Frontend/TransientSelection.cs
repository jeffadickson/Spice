using System.Collections.Immutable;
using Simulator.Client;
using Simulator.Syntax;
namespace Simulator.Frontend;
/// <summary>Explicit transient operation over the supported generated circuit, not execution of the original deck program.</summary>
public sealed record SelectedTransient(BridgeResult Prepared,ImmutableArray<OperatingPointOmission> Omissions)
{
 /// <summary>Prepared request exists and all selected source profiles were admitted atomically.</summary>
 public bool Success=>Prepared.Success;
}
/// <summary>Maps retained source fields to existing Rust waveform models with named stop/step-dependent SPICE defaults.</summary>
public static class TransientSelection
{
 /// <summary>Selects backward Euler with explicit seconds and accepted-step budget. No UIC or original control program is executed.</summary>
 /// <remarks>Source DC bias differing from its transient initial value, overlapping pulses that reach a repeat, negative delays/damping and extra waveform fields are explicit refusals.</remarks>
 public static SelectedTransient Prepare(DeckSyntax syntax,double stopS,double maxStepS,int maxSteps=10000,BridgeLimits? limits=null,string backend="lu")
  =>PrepareCore(syntax,stopS,maxStepS,maxStepS,maxSteps,limits,backend,preparation:new());
 /// <summary>Selects a transient with an explicit source convention. Xyce710 currently supports EXP sources only.</summary>
 public static SelectedTransient Prepare(DeckSyntax syntax,double stopS,double maxStepS,RequestedPreparationOptions preparation,int maxSteps=10000,BridgeLimits? limits=null,string backend="lu")
  =>PrepareCore(syntax,stopS,maxStepS,maxStepS,maxSteps,limits,backend,preparation:preparation);
 // Requested TSTEP controls source defaults independently from the integration ceiling.
 internal static SelectedTransient PrepareRequested(DeckSyntax syntax,double stopS,double outputStepS,double maxStepS,int maxSteps,BridgeLimits? limits,string backend,SelectedOperatingPoint? preparedCircuit,RequestedPreparationOptions preparation)
  =>PrepareCore(syntax,stopS,maxStepS,outputStepS,maxSteps,limits,backend,preparedCircuit,preparation);
 private static SelectedTransient PrepareCore(DeckSyntax syntax,double stopS,double maxStepS,double defaultStepS,int maxSteps,BridgeLimits? limits,string backend,SelectedOperatingPoint? preparedCircuit=null,RequestedPreparationOptions? preparation=null)
 {
  SelectedTransient Fail(string code,SourceRange? range)=>new(new(null,ImmutableDictionary.Create<string,string>(StringComparer.OrdinalIgnoreCase),[],[new(code,range)]),[]);
  if(preparation is null||!Enum.IsDefined(preparation.SourceWaveformDialect))return Fail("unsupported_source_waveform_dialect",null);
  if(!double.IsFinite(stopS)||stopS<=0||!double.IsFinite(maxStepS)||maxStepS<=0||maxStepS>stopS||maxSteps is <1 or >100000)return Fail("invalid_transient_selection",null);
  if(Math.Ceiling(stopS/maxStepS)>maxSteps)return Fail("transient_step_budget",null);
  var selected=preparedCircuit??OperatingPointSelection.Select(syntax,limits,backend);if(!selected.Success)return new(selected.Prepared,[]);
  var prepared=selected.Prepared;if(prepared.SourceWaveforms.Length+prepared.TimeSources.Length>128)return Fail("transient_source_budget",null);
  if(preparation.SourceWaveformDialect==SourceWaveformDialect.Xyce710&&prepared.TimeSources.Length!=0)return Fail("unsupported_xyce_source_waveform",null);
  // For requested memoryless linear SIN, PULSE and PWL, ngspice starts from
  // the waveform value while a separate OP uses the declared DC source.
  var memorylessRequested=preparedCircuit!=null&&prepared.Request!.Circuit.Elements.All(e=>
      e is Resistor or Voltage or Current or Vcvs or Vccs or Cccs or Ccvs);
  var sources=new List<SourceOverride>();
  foreach(var source in prepared.SourceWaveforms){
   // This profile qualifies only EXP; refusing other waveforms avoids silently
   // applying ngspice-specific defaults under an unqualified Xyce label.
   if(preparation.SourceWaveformDialect==SourceWaveformDialect.Xyce710&&source.Kind!=SourceWaveformKind.Exponential)return Fail("unsupported_xyce_source_waveform",source.Range);
   if(!SourceWaveformPreparation.TryInitial(source.Kind,source.Parameters,out var initial))return Fail("unsupported_source_waveform",source.Range);
   var element=prepared.Request!.Circuit.Elements.Single(e=>e.Id==source.WireId);
   var nominal=element switch{Voltage v=>v.Volts,Current i=>i.Amps,_=>double.NaN};
   // The current configured runtime initializes from the time-zero source RHS.
   // A distinct bias on storage or nonlinear circuits needs separate qualification.
   if(nominal!=initial&&!(memorylessRequested&&source.Kind is (SourceWaveformKind.Sine or SourceWaveformKind.Pulse or SourceWaveformKind.Pwl)))return Fail("unsupported_transient_dc_bias",source.Range);
   var p=source.Parameters;
   double Field(int i,double fallback)=>p.Length>i?p[i]:fallback;
   Waveform waveform;
   switch(source.Kind){
    case SourceWaveformKind.Pulse:
     var rise=Field(3,defaultStepS);if(rise<=0)rise=defaultStepS;
     if(p.Length<=4){
      // ngspice defaults both width and period to TSTOP. A fall or repeat
      // cannot occur in this request, including at the exact stop endpoint.
      var pulseDelay=Field(2,0);
      var riseEnd=pulseDelay+rise;
      if(pulseDelay<0||!double.IsFinite(riseEnd)||riseEnd<=pulseDelay)return Fail("invalid_short_pulse_timing",source.Range);
      waveform=new Pwl(pulseDelay==0?[new(0,p[0]),new(riseEnd,p[1])]:
          [new(0,p[0]),new(pulseDelay,p[0]),new(riseEnd,p[1])]);
      break;
     }
     var fall=Field(4,defaultStepS);if(fall<=0)fall=defaultStepS;
     var width=p.Length==5?0:Field(5,stopS);if(width<0)width=stopS;
     var period=Field(6,stopS);if(period<=0)period=stopS;

     var delayS=Field(2,0);
     // In native default mode the eighth field limits repetition only when
     // positive. The cutoff uses a strict inequality, including at TSTOP.
     if(p.Length==8&&p[7]>0&&stopS-delayS>p[7]*period)
      return Fail("unsupported_pulse_count_cutoff",source.Range);
     var pulseLength=rise+width+fall;
     if(!double.IsFinite(pulseLength))return Fail("unsupported_pulse_overlap",source.Range);
     if(pulseLength>period)
     {
      // ngspice wraps phase only after the first period boundary. A
      // simulation ending at or before that boundary needs only cycle one.
      if(stopS-delayS>period)return Fail("unsupported_pulse_overlap",source.Range);
      var riseEnd=delayS+rise;
      var fallStart=riseEnd+width;
      var fallEnd=fallStart+fall;
      if(delayS<0||riseEnd<=delayS||width>0&&fallStart<=riseEnd||fallEnd<=fallStart||!double.IsFinite(fallEnd))
       return Fail("invalid_overlapping_pulse_timing",source.Range);
      var points=new List<Point>{new(0,p[0])};
      if(delayS>0)points.Add(new(delayS,p[0]));
      points.Add(new(riseEnd,p[1]));
      if(width>0)points.Add(new(fallStart,p[1]));
      points.Add(new(fallEnd,p[0]));
      waveform=new Pwl(points.ToArray());
      break;
     }
     waveform=new Pulse(p[0],p[1],delayS,rise,fall,width,period);break;
    case SourceWaveformKind.Sine:
     var frequency=Field(2,1/stopS);if(frequency==0)frequency=1/stopS;
     var delay=Field(3,0);var damping=Field(4,0);var phase=Field(5,0)*(Math.PI/180);
     if(!double.IsFinite(frequency)||frequency<=0||delay<0||damping<0||!double.IsFinite(phase))return Fail("unsupported_sine_profile",source.Range);
     waveform=new DampedSine(p[0],p[1],frequency,delay,damping,phase);break;
    case SourceWaveformKind.Pwl:
     waveform=new Pwl(Enumerable.Range(0,p.Length/2).Select(i=>new Point(p[2*i],p[2*i+1])).ToArray());break;
    case SourceWaveformKind.Exponential:
     // Pinned Xyce 7.10 SourceData preserves explicit zero delays. The
     // ngspice policy intentionally retains its historical zero normalization.
     var ngspice=preparation.SourceWaveformDialect==SourceWaveformDialect.NgspiceDefault;
     var td1=Field(2,ngspice?defaultStepS:0);if(ngspice&&td1==0)td1=defaultStepS;
     var tau1=Field(3,defaultStepS);if(ngspice&&tau1==0)tau1=defaultStepS;
     var td2=Field(4,td1+defaultStepS);if(ngspice&&td2==0)td2=td1+defaultStepS;
     var tau2=Field(5,defaultStepS);if(ngspice&&tau2==0)tau2=defaultStepS;
     if(td1<0||td2<td1||tau1<=0||tau2<=0||!double.IsFinite(td2))return Fail("unsupported_exponential_profile",source.Range);
     waveform=new Exponential(p[0],p[1],td1,tau1,td2,tau2);break;
    case SourceWaveformKind.FrequencyModulated:
    case SourceWaveformKind.AmplitudeModulated:
     var fm=source.Kind==SourceWaveformKind.FrequencyModulated;
     var carrier=Field(fm?2:4,fm?5/stopS:500/stopS);
     var modulation=Field(fm?4:3,fm?500/stopS:5/stopS);
     // Native SFFM uses its stop-dependent modulation default when the
     // explicit frequency is zero. AM has no such zero substitution.
     if(fm&&modulation==0)modulation=500/stopS;
     var modulationDelay=Field(5,0);var modulationPhase=Field(6,0)*(Math.PI/180);var carrierPhase=Field(7,0)*(Math.PI/180);
     if(!double.IsFinite(carrier)||!double.IsFinite(modulation)||carrier<=0||modulation<=0||!double.IsFinite(modulationPhase)||!double.IsFinite(carrierPhase))return Fail("unsupported_modulated_source_profile",source.Range);
     waveform=fm?new FrequencyModulated(p[0],p[1],carrier,Math.Clamp(Field(3,90),0,carrier/modulation),modulation,modulationDelay,modulationPhase,carrierPhase)
        :new AmplitudeModulated(p[0],p[1],Field(2,1),modulation,carrier,modulationDelay,modulationPhase,carrierPhase);break;
    default:return Fail("unsupported_source_waveform",source.Range);
   }
   sources.Add(new(source.WireId,waveform));
  }
  foreach(var timed in prepared.TimeSources)sources.Add(new(timed.WireId,new TimeExpression(timed.Expression)));
  // Nonlinear requested transients explicitly recover a physical time-zero
  // bias using existing bounded continuation. MOS latches can cross a static
  // source-scaling bifurcation; retain full sources and remove temporary Gmin
  // instead. This changes neither
  // timestep Newton budgets nor provider selection, and is retained on the wire.
  var nonlinear=prepared.Request!.Circuit.Elements.Any(e=>e is Diode or DiodeWithCapacitance or SpiceDiode or JunctionStorage or Mos1Channel or Bsim330 or Vbic or PspiceSwitch or Ltra);
  // Qualify the PN composition separately from sensitive MOS/line bias paths.
  // The named policy is carried on the public wire; no deck-name exception.
  var pnRecovery=prepared.Request.Circuit.Elements.Any(e=>e is Diode or DiodeWithCapacitance or SpiceDiode or JunctionStorage)
    && !prepared.Request.Circuit.Elements.Any(e=>e is Mos1Channel or Bsim330 or Bsim482 or Bsim1 or BsimSoiFdReference or Vbic or Ltra or GummelPoon);
  var request=prepared.Request with{CaseId="frontend_transient",Analysis=new TransientConfigured(new(stopS,maxStepS,maxSteps,Sources:sources.ToArray(),
      Method:pnRecovery?"trapezoidal":"backward_euler",
      InitialNewton:nonlinear?(prepared.Request.Circuit.Elements.Any(e=>e is Mos1Channel)
        ?new NewtonOptions(GminContinuation:new())
        // VBIC's verified full-source bias must not be replaced by a forced
        // source-zero path: coupled amplifier bias can fail at tiny scales
        // even when the authored operating point converges directly.
        :prepared.Request.Circuit.Elements.Any(e=>e is Vbic)
          ?new NewtonOptions():new NewtonOptions(Continuation:new(),RecoveryProfile:pnRecovery?NewtonRecoveryProfile.PnCriticalToleranceBand:null)):null)
        {LinearTrapezoidalRestarts=preparedCircuit!=null,RetainAdaptiveMidpoints=preparedCircuit!=null})};
  var omissions=selected.Omissions.Where(o=>o.Kind!="source_transient").Select(o=>o.Reason=="analysis_replaced_by_explicit_op"?o with{Reason="analysis_not_selected"}:o).ToImmutableArray();
  return new(prepared with{Request=request},omissions);
 }
}
