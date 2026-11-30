using Simulator.Syntax;
using Simulator.Client;
using Xunit;
namespace Simulator.Frontend.Tests;
/// <summary>Whole-card physical admission for the exact sidewall DC corpus profile.</summary>
public sealed class DiodeSidewallTests
{
 public static string Deck(string extra="",string instance="PJ=.5")=>$"Sidewall\nVIN 1 0 1\nVMON 1 2 0\nD1 2 0 DMOD {instance}\n.MODEL DMOD D(IS=1e-15 CJO=1e-15 RS=1 JSW=1e-15 CJSW=1e-15 {extra})\n.DC VIN -2 1 .05\n.PRINT DC V(1) I(VMON) N(D1:Cd)\n.END\n";
 [Theory][InlineData("NS=.65")][InlineData("PHP=.85")][InlineData("FCS=.85")][InlineData("MJSW=.4")]
 public void Sidewall_cards_prepare_without_parameter_erasure(string option){
  var syntax=DeckParser.Parse(Deck(option),collectDeclarations:true);var plan=RequestedAnalysis.Prepare(syntax);
  Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
  Assert.Equal(61,Assert.Single(plan.Operations).Coordinates.Length);
  Assert.Contains(plan.CircuitPreparation!.Request!.Circuit.Elements.OfType<SpiceDiode>(),d=>d.Model.SaturationAmps==5e-16);
  var storage=Assert.Single(plan.CircuitPreparation.Request.Circuit.Elements.OfType<JunctionStorage>());
  Assert.Equal(5e-16,storage.Model.JunctionFarads);
 }
 [Theory][InlineData("PJ=-1","")][InlineData("PJ=NaN","")][InlineData("PJ=.5 PJ=.4","")]
 [InlineData("PJ=.5","NS=0")][InlineData("PJ=.5","FCS=1")][InlineData("PJ=.5","MJSW=1")]
 [InlineData("PJ=.5","PHP=0")][InlineData("PJ=.5","BV=5 TT=1n")]
 public void Invalid_or_unqualified_profiles_refuse_atomically(string instance,string option){
  var plan=RequestedAnalysis.Prepare(DeckParser.Parse(Deck(option,instance),collectDeclarations:true));Assert.False(plan.Success);Assert.Empty(plan.Operations);
 }
 [Fact] public void Zero_perimeter_does_not_invent_a_small_sidewall_contribution(){
  var plan=RequestedAnalysis.Prepare(DeckParser.Parse(Deck("","PJ=0"),collectDeclarations:true));Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
  Assert.DoesNotContain(plan.CircuitPreparation!.Request!.Circuit.Elements.OfType<SpiceDiode>(),d=>d.Model.SaturationAmps!=1e-15);
  Assert.Empty(plan.CircuitPreparation.Request.Circuit.Elements.OfType<JunctionStorage>());
 }
 [Fact] public void Capacitance_and_inactive_nbv_are_retained_in_independent_projection(){
  var text=Deck("NBV=2");var syntax=DeckParser.Parse(text,collectDeclarations:true);var plan=RequestedAnalysis.Prepare(syntax);Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
  var prepared=plan.CircuitPreparation!.Request!;Assert.NotEmpty(prepared.Experiment!.Observables!);
  var projected=Simulator.RequestedQualification.OriginalProjection.Create(text,syntax,plan.Operations[0],plan);
  Assert.Contains(".save all @d1[cd]",projected.Text);Assert.Contains("NBV=2",projected.Text);
  Assert.Contains(plan.Observations,o=>o.Reason=="diode_nbv_inactive_without_bv");
 }}
