using Simulator.Client;
using Simulator.Syntax;
using System.Text.Json;
using FsCheck;
using FsCheck.Xunit;
using Xunit;
namespace Simulator.Frontend.Tests;

public sealed class SourceWaveformDialectTests
{
 [Property(MaxTest=48,Replay="981,20261203")]
 public bool Positive_exp_constants_are_retained_without_default_substitution(PositiveInt rise,PositiveInt fall)
 {
  var tau1=(1+rise.Get%1000)/1000000.0;var tau2=(1+fall.Get%1000)/1000000.0;
  var fields=FormattableString.Invariant($"0 {tau1:R} .003 {tau2:R}");
  var wave=Wave(RequestedAnalysis.Prepare(Deck(fields),new RequestedPreparationOptions(SourceWaveformDialect.Xyce710)));
  return wave.RiseDelayS==0&&wave.RiseTauS==tau1&&wave.FallDelayS==.003&&wave.FallTauS==tau2;
 }
 private static DeckSyntax Deck(string fields)=>DeckParser.Parse("Dialect witness\nV1 a 0 EXP(0 5 "+fields+")\nR1 a out 1\nC1 out 0 1\n.tran 1m 5m\n.end\n",collectDeclarations:true);
 private static Exponential Wave(RequestedAnalysisPlan plan)
 {
  Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
  return Assert.IsType<Exponential>(Assert.Single(Assert.IsType<TransientConfigured>(Assert.Single(Assert.Single(plan.Operations).Requests).Analysis).Options.Sources!).Waveform);
 }
 [Fact]
 public void Default_overload_retains_ngspice_and_explicit_xyce_preserves_zero_delay()
 {
  var syntax=Deck("0 1m 1");
  var original=Wave(RequestedAnalysis.Prepare(syntax));
  Assert.Equal(original,Wave(RequestedAnalysis.Prepare(syntax,new RequestedPreparationOptions())));
  var explicitPlan=RequestedAnalysis.Prepare(syntax,new RequestedPreparationOptions(SourceWaveformDialect.Xyce710));
  Assert.Equal(SourceWaveformDialect.Xyce710,explicitPlan.SourceWaveformDialect);
  Assert.Equal(.001,original.RiseDelayS);Assert.Equal(0,Wave(explicitPlan).RiseDelayS);
 }
 [Theory]
 [InlineData("",0,.001,.001,.001)]
 [InlineData("0",0,.001,.001,.001)]
 [InlineData(".0002 .002 .003 .004",.0002,.002,.003,.004)]
 [InlineData("0 .002 0 .004",0,.002,0,.004)]
 public void Xyce_exp_defaults_distinguish_missing_fields(string fields,double delay,double rise,double fallDelay,double fall)
 {
  var wave=Wave(RequestedAnalysis.Prepare(Deck(fields),new RequestedPreparationOptions(SourceWaveformDialect.Xyce710)));
  Assert.Equal(delay,wave.RiseDelayS);Assert.Equal(rise,wave.RiseTauS);Assert.Equal(fallDelay,wave.FallDelayS);Assert.Equal(fall,wave.FallTauS);
 }
 [Theory]
 [InlineData("",.001,.001,.002,.001)]
 [InlineData("0 0 0 0",.001,.001,.002,.001)]
 [InlineData(".0002 .002 .003 .004",.0002,.002,.003,.004)]
 public void Ngspice_omission_zero_normalization_and_positive_fields_stay_distinct(string fields,double delay,double rise,double fallDelay,double fall)
 {
  var wave=Wave(RequestedAnalysis.Prepare(Deck(fields)));
  Assert.Equal(delay,wave.RiseDelayS);Assert.Equal(rise,wave.RiseTauS);Assert.Equal(fallDelay,wave.FallDelayS);Assert.Equal(fall,wave.FallTauS);
 }
 [Theory]
 [InlineData("0 0 1","unsupported_exponential_profile")]
 [InlineData("0 1m 1 0","unsupported_exponential_profile")]
 [InlineData("-1 1m 1","unsupported_source_waveform")]
 [InlineData("1 1m 0","unsupported_exponential_profile")]
 public void Unsupported_xyce_exp_profiles_fail_atomically(string fields,string code)
 {
  var plan=RequestedAnalysis.Prepare(Deck(fields),new RequestedPreparationOptions(SourceWaveformDialect.Xyce710));
  Assert.False(plan.Success);Assert.Empty(plan.Operations);Assert.Contains(plan.Diagnostics,d=>d.Code==code);
 }
 [Fact]
 public void Invalid_policy_is_a_structured_atomic_refusal_at_both_entrypoints()
 {
  var options=new RequestedPreparationOptions((SourceWaveformDialect)999);
  var plan=RequestedAnalysis.Prepare(Deck("0 1m 1"),options);
  Assert.False(plan.Success);Assert.Empty(plan.Operations);Assert.Contains(plan.Diagnostics,d=>d.Code=="unsupported_source_waveform_dialect");
  var selected=TransientSelection.Prepare(Deck("0 1m 1"),.005,.001,options);
  Assert.False(selected.Success);Assert.Null(selected.Prepared.Request);
 }
 [Fact]
 public void Direct_selection_receives_the_same_explicit_policy()
 {
  var selected=TransientSelection.Prepare(Deck("0 1m 1"),.005,.001,new RequestedPreparationOptions(SourceWaveformDialect.Xyce710));
  Assert.True(selected.Success);var wave=Assert.IsType<Exponential>(Assert.Single(Assert.IsType<TransientConfigured>(selected.Prepared.Request!.Analysis).Options.Sources!).Waveform);
  Assert.Equal(0,wave.RiseDelayS);
 }
 [Fact]
 public void Null_options_and_unqualified_waveforms_refuse_without_partial_requests()
 {
  var syntax=Deck("0 1m 1");
  Assert.False(RequestedAnalysis.Prepare(syntax,null!).Success);
  Assert.False(TransientSelection.Prepare(syntax,.005,.001,null!).Success);
  syntax=DeckParser.Parse("Unsupported\nV1 a 0 SIN(0 1 1)\nR1 a 0 1\n.tran 1m 5m\n.end\n",collectDeclarations:true);
  var plan=RequestedAnalysis.Prepare(syntax,new RequestedPreparationOptions(SourceWaveformDialect.Xyce710));
  Assert.False(plan.Success);Assert.Empty(plan.Operations);Assert.Contains(plan.Diagnostics,d=>d.Code=="unsupported_xyce_source_waveform");
 }
 [Theory]
 [InlineData(".op\n.tran 1m 5m")]
 [InlineData(".control\ntran 1m 5m\n.endc")]
 [InlineData(".tran 1m 5m\n.control\nrun\nrun\n.endc")]
 public void Every_supported_requested_control_path_propagates_policy(string controls)
 {
  var syntax=DeckParser.Parse("Control dialect\nV1 a 0 EXP(0 5 0 1m 1)\nR1 a out 1\nC1 out 0 1\n"+controls+"\n.end\n",collectDeclarations:true);
  var plan=RequestedAnalysis.Prepare(syntax,new RequestedPreparationOptions(SourceWaveformDialect.Xyce710));
  Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
  foreach(var operation in plan.Operations.Where(o=>o.Kind=="tran"))
   foreach(var request in operation.Requests)
    Assert.Equal(0,Assert.IsType<Exponential>(Assert.Single(Assert.IsType<TransientConfigured>(request.Analysis).Options.Sources!).Waveform).RiseDelayS);
 }
 [RequestedNativeFact]
 public async Task Paired_exp_policies_match_independent_rc_state_and_current_laws_on_actual_backends()
 {
  var folder=Path.Combine(Environment.GetEnvironmentVariable("SPICE_REQUESTED_ARTIFACTS")!,"source-dialect-"+Guid.NewGuid().ToString("N"));
  Directory.CreateDirectory(folder);
  var backends=File.Exists(Environment.GetEnvironmentVariable("SPICE_INTEL_HOST"))?new[]{"lu","faer","intel"}:new[]{"lu","faer"};
  foreach(var backend in backends)foreach(var dialect in new[]{SourceWaveformDialect.NgspiceDefault,SourceWaveformDialect.Xyce710})
  {
   // Forced source and nonforced storage are independently checked at actual
   // accepted endpoints. This does not use the qualification output observer.
   var syntax=DeckParser.Parse("Paired RC law\nVOFF a 0 2\nVEXP in a EXP(0 5 0 1m 1)\nR1 in out 1\nC1 out 0 1\n.tran 1m 2m 0 1u\n.options timeint method=trap conststep=1\n.options output outputtimepoints=1m,2m\n.end\n",collectDeclarations:true);
   var plan=RequestedAnalysis.Prepare(syntax,new RequestedPreparationOptions(dialect),maxPoints:10000,backend:backend);
   Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
   var results=await RequestedAnalysis.ExecuteAsync(plan,new(Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE")!));
   var result=Assert.Single(results);Assert.True(result.Success);
   var response=Assert.Single(result.Points).Response!;var manifest=response.ReadManifest();
   await File.WriteAllTextAsync(Path.Combine(folder,$"{backend}-{dialect}.response.json"),response.Payload.ToString());
   await File.WriteAllTextAsync(Path.Combine(folder,$"{backend}-{dialect}.request.json"),JsonSerializer.Serialize(Assert.Single(plan.Operations).Requests[0],WireFormat.Options));
   var bridge=plan.CircuitPreparation!;
   int Signal(string id){var i=Array.FindIndex(manifest.Signals,s=>s.Id==id);Assert.True(i>=0,id);return i;}
   var input=Signal("v("+bridge.RootNodes["in"]+")");var output=Signal("v("+bridge.RootNodes["out"]+")");
   // The manifest publishes MNA voltage-source branch current. Its negative
   // equals the series resistor current by topology, independently of R's law.
   var sourceBranch=Assert.Single(bridge.Request!.Circuit.Elements.OfType<Voltage>(),v=>v.N!=0);
   var current=Signal("i("+sourceBranch.Id+")");
   foreach(var time in new[]{.001,.002})
   {
    var sample=Assert.Single(manifest.Samples,s=>s.TimeS==time);
    var elapsed=Math.Max(0,time-(dialect==SourceWaveformDialect.NgspiceDefault?.001:0));
    var source=2+5*(1-Math.Exp(-elapsed/.001));
    // Exact first-order RC convolution, tauC=1 s, tauSource=.001 s.
    var capacitor=2+5*(1-(Math.Exp(-elapsed)-.001*Math.Exp(-elapsed/.001))/.999);
    Assert.InRange(Math.Abs(sample.Values[input]-source),0,2e-12);
    Assert.InRange(Math.Abs(sample.Values[output]-capacitor),0,2e-7);
    Assert.InRange(Math.Abs(-sample.Values[current]-(source-capacitor)),0,2e-7);
   }
  }
 }
}
