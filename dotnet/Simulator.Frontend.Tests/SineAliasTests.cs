using Simulator.Client;
using Simulator.Syntax;
using Xunit;
using FsCheck;
using FsCheck.Xunit;
namespace Simulator.Frontend.Tests;

/// <summary>Generated source metadata aliases; numerical admission remains a separate contract.</summary>
public sealed class SineAliasTests
{
 private static DeckSyntax Deck(string tail,string family="V")=>DeckParser.Parse("Sine alias\n"+family+"1 in 0 "+tail+"\nR1 in out 1k\nC1 out 0 1n\n.tran 1n 100n\n.end\n",collectDeclarations:true);
 private static string Tail(string alias,int order)
 {
  string[] clauses=["AC 1","DC 0",alias+"(0 10m 10Meg 0 0)"];
  int[][] orders=[[0,1,2],[0,2,1],[1,0,2],[1,2,0],[2,0,1],[2,1,0]];
  return string.Join(' ',orders[order].Select(i=>clauses[i]));
 }
 [Theory]
 [InlineData("Sine",0,"V")][InlineData("SINE",1,"I")]
 [InlineData("sInE",2,"V")][InlineData("SIN",3,"I")]
 [InlineData("sine",4,"V")][InlineData("SINE",5,"I")]
 public void Alias_case_and_clause_order_retain_independent_dc_ac_and_sine_metadata(string alias,int order,string family)
 {
  var syntax=Deck(Tail(alias,order),family);
  var source=Assert.Single(syntax.Declarations!.Primitives,p=>p.Family==family);
  var excitation=Assert.IsType<SourceExcitationSyntax>(source.Excitation);
  Assert.Equal("0",excitation.Dc!.Text);Assert.Equal("1",excitation.AcMagnitude!.Text);Assert.Null(excitation.AcPhase);
  var wave=Assert.IsType<SourceWaveformSyntax>(excitation.Waveform);
  Assert.Equal(SourceWaveformKind.Sine,wave.Kind);Assert.Equal(new[]{"0","10m","10Meg","0","0"},wave.Values.Select(v=>v.Text));
  var plan=RequestedAnalysis.Prepare(syntax);Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
  var selected=Assert.IsType<TransientConfigured>(Assert.Single(Assert.Single(plan.Operations).Requests).Analysis);
  var bound=Assert.IsType<DampedSine>(Assert.Single(selected.Options.Sources!).Waveform);
  Assert.Equal(.01,bound.Amplitude);Assert.Equal(1e7,bound.FrequencyHz);Assert.Equal(0,bound.DelayS);Assert.Equal(0,bound.DampingPerS);
 }
 [Theory]
 [InlineData("AC SINE(0 1 10)")]
 [InlineData("SINE(0 1 10) AC")]
 public void Waveform_alias_cannot_be_consumed_as_an_optional_ac_scalar(string tail)
 {
  var syntax=Deck(tail);var excitation=Assert.Single(syntax.Declarations!.Primitives,p=>p.Family=="V").Excitation!;
  Assert.NotNull(excitation);Assert.Equal("1",excitation.AcMagnitude!.Text);Assert.Null(excitation.AcPhase);Assert.Equal(SourceWaveformKind.Sine,excitation.Waveform!.Kind);
 }
 [Theory]
 [InlineData("AC 1 SINE",false)]
 [InlineData("AC 1 {SINE}",true)]
 public void Reserved_bare_alias_is_not_an_ac_phase_but_explicit_parameter_braces_remain_valid(string tail,bool accepted)
 {
  // Defining the parameter isolates the reserved-word guard: an undefined
  // scalar must not accidentally catch a missing waveform/AC boundary check.
  var syntax=DeckParser.Parse("Reserved alias\n.param SINE=90\nV1 in 0 "+tail+"\nR1 in 0 1k\n.ac lin 1 1 1\n.end\n",collectDeclarations:true);
  var plan=RequestedAnalysis.Prepare(syntax);Assert.Equal(accepted,plan.Success);
  if(!accepted)Assert.Empty(plan.Operations);
 }
 [Theory]
 [InlineData("SINEX(0 1 10)")][InlineData("SINUSOID(0 1 10)")]
 [InlineData("SINE(0)")][InlineData("SINE(0 1 10 0 0 0 7)")]
 [InlineData("SINE(0 1e999 10)")][InlineData("SINE(0 1 10) SIN(0 1 10)")]
 [InlineData("AC 1 AC 2 SINE(0 1 10)")][InlineData("DC 0 DC 1 SINE(0 1 10)")]
 [InlineData("SINE(0 1 10) unknown=1")][InlineData("AC 1 SINE(0 1 10")]
 public void Near_miss_duplicate_and_malformed_source_profiles_refuse_atomically(string tail)
 {
  var plan=RequestedAnalysis.Prepare(Deck(tail));Assert.False(plan.Success);Assert.Empty(plan.Operations);Assert.NotEmpty(plan.Diagnostics);
 }
 [Fact]
 public void Alias_does_not_broaden_the_separately_bounded_xyce_exp_profile()
 {
  var plan=RequestedAnalysis.Prepare(Deck("SINE(0 1 10)"),new RequestedPreparationOptions(SourceWaveformDialect.Xyce710));
  Assert.False(plan.Success);Assert.Empty(plan.Operations);Assert.Contains(plan.Diagnostics,d=>d.Code=="unsupported_xyce_source_waveform");
 }
 [Property(MaxTest=32,Replay="984,2026120201")]
 public bool Alias_case_and_order_do_not_change_resolved_wire_fields(NonNegativeInt input)
 {
  var order=input.Get%6;var alias=new string("sine".Select((c,i)=>(input.Get&(1<<i))==0?c:char.ToUpperInvariant(c)).ToArray());
  var actual=RequestedAnalysis.Prepare(Deck(Tail(alias,order)));var reference=RequestedAnalysis.Prepare(Deck(Tail("SIN",order)));
  if(!actual.Success||!reference.Success)return false;
  var a=Assert.Single(Assert.IsType<TransientConfigured>(actual.Operations[0].Requests[0].Analysis).Options.Sources!).Waveform;
  var b=Assert.Single(Assert.IsType<TransientConfigured>(reference.Operations[0].Requests[0].Analysis).Options.Sources!).Waveform;
  return Equals(a,b);
 }
 [SineOriginalFact]
 public void Hash_pinned_original_diffamp_retains_sine_and_native_vbic_dynamic_requests()
 {
  var path=Environment.GetEnvironmentVariable("SPICE_SINE_ORIGINAL")!;
  Assert.Equal("685c881e39c2238268dbf1686dd537c9fc269c550f8eaed937bdae1e6b2cbf16",Convert.ToHexStringLower(System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(path))));
  var syntax=DeckParser.Parse(File.ReadAllText(path),collectDeclarations:true);
  var excitation=Assert.Single(syntax.Declarations!.Primitives,p=>p.Name=="V2").Excitation!;
  Assert.Equal(SourceWaveformKind.Sine,excitation.Waveform!.Kind);
  var plan=RequestedAnalysis.Prepare(syntax);Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
  Assert.Equal(new[]{"op","tran","ac"},plan.Operations.Select(o=>o.Kind));
  Assert.All(plan.Operations,o=>Assert.All(o.Requests,r=>Assert.Contains(r.Circuit.Elements,e=>e is Vbic)));
  // Preparation is not execution: src/api.rs still refuses VBIC outside DC.
  // Do not count this alias-only change as original AC/transient qualification.
 }
}
/// <summary>The unchanged external original is optional in the ordinary unit gate.</summary>
public sealed class SineOriginalFactAttribute:FactAttribute
{
 public SineOriginalFactAttribute(){if(!File.Exists(Environment.GetEnvironmentVariable("SPICE_SINE_ORIGINAL")))Skip="Set SPICE_SINE_ORIGINAL to the hash-pinned external VBIC diffamp deck.";}
}
