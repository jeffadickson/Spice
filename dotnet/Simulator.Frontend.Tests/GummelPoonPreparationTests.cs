using Simulator.Client;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;
[Collection("GP native module environment")]
public sealed class GummelPoonPreparationTests
{
 private const string Deck="GP\nV1 c 0 1\nV2 b 0 .7\nQ1 c b 0 gp\n.model gp npn(level=1 is=1e-16 nk=.9 rb=10 rc=2)\n.op\n.end\n";
 private static RequestedAnalysisPlan Prepare(string text=Deck)=>RequestedAnalysis.Prepare(DeckParser.Parse(text,collectDeclarations:true));
 [GpNativeFact] public void NativeMetadataPreservesSelectorScalarsAndActualSetupOrder(){var plan=Prepare();Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));var model=Assert.Single(plan.Operations[0].Requests[0].Circuit.Elements.OfType<GummelPoon>());Assert.Equal(new[]{"collCX","base"},model.Model.InternalNodeNames);Assert.Equal(2,model.InternalNodes.Length);Assert.Equal(1,model.Model.ModelParameters["level"]);Assert.Equal(.9,model.Model.ModelParameters["nk"]);Assert.Equal(1,model.Model.Polarity);Assert.Contains(plan.Operations[0].Requests[0].Circuit.Elements,e=>e is Voltage v&&v.Id==model.Id.Replace("_native","",StringComparison.Ordinal)&&v.Volts==0);}
 [GpNativeTheory][InlineData("level=1","level=2")][InlineData("level=1","level=0")][InlineData("nk=.9","nk=.9 npn=1")][InlineData("nk=.9","nk=.9 pnp=1")][InlineData("rb=10","rb=10 rbm=1")][InlineData("rc=2","rc=2 rco=0")][InlineData("nk=.9","nk=.9 nkf=.8")][InlineData("nk=.9","nk=.9 nonsense=1")]
 public void UnsupportedOrAliasedModelCannotPublishPartialOperation(string from,string to){var plan=Prepare(Deck.Replace(from,to,StringComparison.Ordinal));Assert.False(plan.Success);Assert.Empty(plan.Operations);Assert.NotEmpty(plan.Diagnostics);}
 [GpNativeTheory][InlineData(".ac lin 1 1 1")][InlineData(".tran 1n 2n")][InlineData(".sens v(c) dc")][InlineData(".noise v(c) V1 lin 2 1 2")][InlineData(".tf v(c) V1")]
 public void DcKernelDoesNotAdmitOtherAnalyses(string analysis){var plan=Prepare(Deck.Replace(".op",analysis,StringComparison.Ordinal));Assert.False(plan.Success);Assert.Empty(plan.Operations);}
 [GpNativeFact] public void LegacyCompositionDoesNotRequireTheNewModule(){var before=Environment.GetEnvironmentVariable("SPICE_GP_HOST");try{Environment.SetEnvironmentVariable("SPICE_GP_HOST",null);var plan=Prepare(Deck.Replace("level=1 is=1e-16 nk=.9 rb=10 rc=2","bf=80",StringComparison.Ordinal));Assert.True(plan.Success);Assert.DoesNotContain(plan.Operations[0].Requests[0].Circuit.Elements,e=>e is GummelPoon);var advanced=Prepare();Assert.False(advanced.Success);Assert.Contains(advanced.Diagnostics,d=>d.Code=="gummel_poon_module_unavailable");}finally{Environment.SetEnvironmentVariable("SPICE_GP_HOST",before);}}
 [GpNativeProperty]
 public void ScalarMagnitudeIsRetainedRatherThanTranslatedToAnotherModel(FsCheck.PositiveInt input){var nk=.5+(input.Get%1000)/1000d;var text=Deck.Replace("nk=.9","nk="+nk.ToString("R",System.Globalization.CultureInfo.InvariantCulture),StringComparison.Ordinal);var plan=Prepare(text);Assert.True(plan.Success);Assert.Equal(nk,Assert.Single(plan.Operations[0].Requests[0].Circuit.Elements.OfType<GummelPoon>()).Model.ModelParameters["nk"]);}
 [GpNativeCircuitTheory][InlineData("ikf=1m","ikf",.001)][InlineData("irb=1m","irb",.001)][InlineData("iss=1f","iss",1e-15)]
 public async Task NewlyQualifiedCatalogTermsUseFullNativeLaw(string term,string key,double value){var plan=Prepare(Deck.Replace("nk=.9",term,StringComparison.Ordinal));Assert.True(plan.Success);var request=plan.Operations[0].Requests[0];var element=Assert.Single(request.Circuit.Elements.OfType<GummelPoon>());Assert.Equal(value,element.Model.ModelParameters[key]);var metadata=Assert.Single(plan.CircuitPreparation!.Origins.Where(o=>o.GummelPoon is not null)).GummelPoon!;Assert.Equal(metadata.EffectiveRbOhms,metadata.EffectiveRbmOhms);Assert.Equal(34u,metadata.StateSlots);using var deadline=new CancellationTokenSource(TimeSpan.FromSeconds(30));var response=await new SimulationClient(Environment.GetEnvironmentVariable("SPICE_TEST_EXECUTABLE")!).RunAsync(request,deadline.Token);Assert.True(response.Succeeded,response.Payload.GetRawText());}
 [GpNativeFact] public void PnpPolarityIsPreservedSeparatelyFromCatalogFlags(){var plan=Prepare(Deck.Replace("npn(","pnp(",StringComparison.Ordinal));Assert.True(plan.Success);Assert.Equal(-1,Assert.Single(plan.Operations[0].Requests[0].Circuit.Elements.OfType<GummelPoon>()).Model.Polarity);} // Pinned bjttemp.c: explicit TEMP wins; otherwise global ambient + DTEMP.
 // TNOM is independently the model's nominal temperature, never the ambient.
 [GpNativeTheory]
 [InlineData("npn","",27)]
 [InlineData("npn","dtemp=7",34)]
 [InlineData("npn","temp=80",80)]
 [InlineData("npn","temp=80 dtemp=7",80)]
 [InlineData("pnp","temp=80 dtemp=7",80)]
 public void InstanceTemperatureMetadataIsDistinctFromGlobalAndModelNominal(string family,string instance,double effectiveCelsius)
 {
  var text=Deck.Replace("Q1 c b 0 gp\n","Q1 c b 0 gp "+instance+"\n",StringComparison.Ordinal).Replace("npn(",family+"(",StringComparison.Ordinal).Replace("rc=2)","rc=2 tnom=10)",StringComparison.Ordinal).Replace(".op\n",".options temp=27\n.op\n",StringComparison.Ordinal);
  var plan=Prepare(text);Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
  var element=Assert.Single(plan.Operations[0].Requests[0].Circuit.Elements.OfType<GummelPoon>());
  Assert.Equal(27,element.Model.TemperatureCelsius);Assert.Equal(10,element.Model.ModelParameters["tnom"]);
  if(instance.Contains("temp=80",StringComparison.Ordinal))Assert.Equal(80,element.Model.InstanceParameters["temp"]);
  if(instance.Contains("dtemp=7",StringComparison.Ordinal))Assert.Equal(7,element.Model.InstanceParameters["dtemp"]);
  var info=Assert.Single(plan.CircuitPreparation!.Origins.Where(o=>o.GummelPoon is not null)).GummelPoon!;
  Assert.Equal(0x10001u,info.Abi);
  Assert.Equal(effectiveCelsius+273.15,info.EffectiveTemperatureKelvin,12);
  Assert.Equal(10+273.15,info.NominalTemperatureKelvin,12);
 } [GpOldAbiFact] public void OldTemperatureMetadataAbiCannotPublishEvenWhenSourcePinMatches()
 {
  var selected=Environment.GetEnvironmentVariable("SPICE_GP_HOST");
  try{Environment.SetEnvironmentVariable("SPICE_GP_HOST",Environment.GetEnvironmentVariable("SPICE_GP_OLD_ABI_HOST"));var plan=Prepare();Assert.False(plan.Success);Assert.Empty(plan.Operations);Assert.Contains(plan.Diagnostics,d=>d.Code=="gummel_poon_module_identity");}
  finally{Environment.SetEnvironmentVariable("SPICE_GP_HOST",selected);}
 }}
