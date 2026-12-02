using Simulator.Frontend;
using Simulator.Syntax;
using Simulator.RequestedQualification;
using Xunit;
namespace Simulator.Frontend.Tests;
public sealed class AuthoredOutputObserverTests
{
 private const string Original="observer\nV1 1 0 1\nR1 1 0 1k\n.tran 1m 5m\n.options output outputtimepoints=1m,2m,3m\n.end\n";
 [Fact] public void Original_times_produce_only_ground_current_observation_and_versioned_provenance()
 {
  var syntax=DeckParser.Parse(Original,collectDeclarations:true);var plan=RequestedAnalysis.Prepare(syntax);Assert.True(plan.Success);
  var operation=Assert.Single(plan.Operations);var projected=OriginalProjection.Create(Original,syntax,operation,plan).Text;
  var result=AuthoredOutputObserver.Apply(Original,syntax,operation,projected);
  var manifest=Assert.IsType<OutputTimeObservationManifest>(result.Manifest);
  Assert.EndsWith("PWL(0.001 0 0.002 0 0.003 0)",manifest.ObserverCard);Assert.Equal(new[]{.001,.002,.003},manifest.TimesS);Assert.Contains(" 0 0 PWL(",manifest.ObserverCard);
  Assert.Equal(projected,result.Text.Replace(manifest.ObserverCard+"\n","",StringComparison.Ordinal));
  Assert.Equal(System.Text.Json.JsonSerializer.Serialize(result),System.Text.Json.JsonSerializer.Serialize(AuthoredOutputObserver.Apply(Original,syntax,operation,projected)));
 }
 [Fact] public void Tampered_metadata_is_rejected()
 {
  var syntax=DeckParser.Parse(Original,collectDeclarations:true);var operation=Assert.Single(RequestedAnalysis.Prepare(syntax).Operations);
  Assert.Throws<InvalidDataException>(()=>AuthoredOutputObserver.Apply(Original,syntax,operation with{OutputTimePointsS=[.004]},Original));
 }
 [Theory]
 [InlineData("1m,1m")][InlineData("2m,1m")][InlineData("-1m,2m")]
 [InlineData("1m,6m")][InlineData("1m,unknown")][InlineData("1m,{1/0}")]
 public void Invalid_original_fields_refuse_even_with_plausible_metadata(string points)
 {
  var source=Original.Replace("1m,2m,3m",points,StringComparison.Ordinal);var syntax=DeckParser.Parse(source,collectDeclarations:true);
  var analysis=Assert.Single(syntax.Declarations!.Analyses);
  var operation=new RequestedOperation("forged","tran",analysis.Range,[],[]){OutputTimePointsS=[.001,.002]};
  Assert.Throws<InvalidDataException>(()=>AuthoredOutputObserver.Apply(source,syntax,operation,source));
 }
 [Fact] public void Omitted_reordered_and_nonfinite_metadata_refuse()
 {
  var syntax=DeckParser.Parse(Original,collectDeclarations:true);var operation=Assert.Single(RequestedAnalysis.Prepare(syntax).Operations);
  foreach(var points in new double[][]{[],[.003,.002,.001],[.001,double.NaN,.003]})
   Assert.Throws<InvalidDataException>(()=>AuthoredOutputObserver.Apply(Original,syntax,operation with{OutputTimePointsS=[..points]},Original));
  Assert.Throws<InvalidDataException>(()=>AuthoredOutputObserver.Apply(Original,syntax,operation with{Range=operation.Range with{Start=0}},Original));
 }
 [Fact] public void No_original_output_control_preserves_projection_and_refuses_invented_points()
 {
  var source="plain\nV1 1 0 1\nR1 1 0 1k\n.tran 1m 5m\n.end\n";
  var syntax=DeckParser.Parse(source,collectDeclarations:true);var operation=Assert.Single(RequestedAnalysis.Prepare(syntax).Operations);
  var observed=AuthoredOutputObserver.Apply(source,syntax,operation,source);Assert.Equal(source,observed.Text);Assert.Null(observed.Manifest);
  Assert.Throws<InvalidDataException>(()=>AuthoredOutputObserver.Apply(source,syntax,operation with{OutputTimePointsS=[.001]},source));
  Assert.Null(AuthoredOutputObserver.Apply(source,syntax,operation with{Kind="op"},source).Manifest);
 }
 [Fact] public void Case_insensitive_collision_uses_deterministic_distinct_name()
 {
  var source=Original.Replace("V1 1", "I__AUTHORED_OUTPUT_OBSERVER 0 0 0\nI__authored_output_observer_1 0 0 0\nV1 1",StringComparison.Ordinal);
  var syntax=DeckParser.Parse(source,collectDeclarations:true);var operation=new RequestedOperation("collision","tran",Assert.Single(syntax.Declarations!.Analyses).Range,[],[]){OutputTimePointsS=[.001,.002,.003]};
  Assert.Equal("I__authored_output_observer_2",AuthoredOutputObserver.Apply(source,syntax,operation,source).Manifest!.ObserverName);
 }
 [FsCheck.Xunit.Property(MaxTest=32,Replay="413,20261203")]
 public void Original_parameter_expressions_are_independent_of_request_numeric_arguments(byte seed)
 {
  var value=seed+1;var source=Original.Replace("V1 1",$".param knot={value}u\nV1 1",StringComparison.Ordinal).Replace("1m,2m,3m","{knot},{knot+1u}",StringComparison.Ordinal);
  var syntax=DeckParser.Parse(source,collectDeclarations:true);var operation=Assert.Single(RequestedAnalysis.Prepare(syntax).Operations) with{Arguments=[double.NaN],Requests=[]};
  var manifest=AuthoredOutputObserver.Apply(source,syntax,operation,source).Manifest!;
  Assert.Equal(value*1e-6,manifest.TimesS[0],12);Assert.Equal(value*1e-6+1e-6,manifest.TimesS[1],12);
 }
 [Fact] public void Count_budget_refuses_independently_of_operation_metadata()
 {
  var source=Original.Replace("1m,2m,3m",string.Join(',',Enumerable.Range(1,1025).Select(i=>i+"u")),StringComparison.Ordinal);
  var syntax=DeckParser.Parse(source,collectDeclarations:true);var analysis=Assert.Single(syntax.Declarations!.Analyses);
  Assert.Throws<InvalidDataException>(()=>AuthoredOutputObserver.Apply(source,syntax,new("test","tran",analysis.Range,[],[]),source));
 }
 [Theory]
 [InlineData(".control\nrun\n.endc\n")]
 [InlineData(".temp 30\n")]
 [InlineData(".options output outputtimepoints=4m\n")]
 public void Unsupported_original_control_profiles_refuse_explicitly(string extra)
 {
  var source=Original.Replace(".end\n",extra+".end\n",StringComparison.Ordinal);var syntax=DeckParser.Parse(source,collectDeclarations:true);
  var operation=new RequestedOperation("profile","tran",Assert.Single(syntax.Declarations!.Analyses).Range,[],[]){OutputTimePointsS=[.001,.002,.003]};
  Assert.Throws<InvalidDataException>(()=>AuthoredOutputObserver.Apply(source,syntax,operation,source));
 }
 [Fact] public void Mismatched_original_syntax_refuses_and_implicit_end_appends_observer()
 {
  var syntax=DeckParser.Parse(Original,collectDeclarations:true);var operation=Assert.Single(RequestedAnalysis.Prepare(syntax).Operations);
  Assert.Throws<InvalidDataException>(()=>AuthoredOutputObserver.Apply(Original.Replace("1k","2k",StringComparison.Ordinal),syntax,operation,Original));
  Assert.Contains("PWL(",AuthoredOutputObserver.Apply(Original,syntax,operation,Original.Replace(".end\n","",StringComparison.Ordinal)).Text);
 }
}
