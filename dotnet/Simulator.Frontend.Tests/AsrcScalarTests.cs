using Simulator.Client;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;

/// <summary>ASRC constant semantics are independent of numparam and source-waveform PWL semantics.</summary>
public sealed class AsrcScalarTests
{
    private static RequestedAnalysisPlan Prepare(string law,string definitions="")=>RequestedAnalysis.Prepare(
        DeckParser.Parse($"ASRC\n{definitions}\nB1 out 0 V={{{law}}}\nR1 out 0 1k\n.op\n.end\n",collectDeclarations:true));
    [Theory]
    [InlineData("u(-.01)",0)][InlineData("u(0)",.5)][InlineData("u(.01)",1)]
    [InlineData("uramp(-1)",0)][InlineData("uramp(0)",0)][InlineData("uramp(.25)",.25)]
    [InlineData("u2(-.25)",0)][InlineData("u2(0)",0)][InlineData("u2(.25)",.25)][InlineData("u2(1)",1)][InlineData("u2(1.25)",1)]
    [InlineData("eq0(0)",1)][InlineData("eq0(1e-100)",0)][InlineData("ne0(0)",0)][InlineData("ne0(-1e-100)",1)]
    [InlineData("gt0(0)",0)][InlineData("gt0(1)",1)][InlineData("lt0(0)",0)][InlineData("lt0(-1)",1)]
    [InlineData("ge0(0)",1)][InlineData("ge0(-1)",0)][InlineData("le0(0)",1)][InlineData("le0(1)",0)]
    [InlineData("pwl(-100,-10,-8,2,4,12,9,22,19)",-98)]
    [InlineData("pwl(.5,-10,-8,2,4,12,9,22,19)",2.5)]
    [InlineData("pwl(6,-10,-8,2,4,12,9,22,19)",6)]
    [InlineData("pwl(100,-10,-8,2,4,12,9,22,19)",97)]
    [InlineData("pwl(100,22,19,12,9,2,4,-10,-8)",97)]
    [InlineData("pwl(.5,22,19,12,9,2,4,-10,-8)",2.5)]
    [InlineData("pwl(2,22,19,12,9,2,4,-10,-8)",4)]
    [InlineData("pwl(22,22,19,12,9,2,4,-10,-8)",19)]
    [InlineData("pwl(-10,22,19,12,9,2,4,-10,-8)",-8)]
    public void Constant_functions_fold_to_the_independent_reference_value(string law,double expected)
    {
        var result=Prepare(law);Assert.True(result.Success,string.Join(',',result.Diagnostics.Select(d=>d.Code)));
        Assert.Equal(expected,Assert.Single(result.Operations[0].Requests[0].Circuit.Elements.OfType<Voltage>()).Volts,12);
    }
    [Theory][InlineData("pwl(0,0,1,0,2)")][InlineData("pwl(0,0,1,2,2,1,3)")][InlineData("pwl(0,0,1)")][InlineData("u(1,2)")]
    public void Malformed_function_profiles_refuse_without_a_partial_request(string law)
    {var result=Prepare(law);Assert.False(result.Success);Assert.Empty(result.Operations);}
    [Fact]
    public void Behavioral_builtins_propagate_through_macros_but_declared_functions_shadow_them()
    {
        var nested=Prepare("f(-2)",".func f(x) {uramp(x)+u(x)}");Assert.True(nested.Success,string.Join(',',nested.Diagnostics.Select(d=>d.Code)));Assert.Equal(0,Assert.Single(nested.Operations[0].Requests[0].Circuit.Elements.OfType<Voltage>()).Volts);
        var shadow=Prepare("u(2)",".func u(x) {x+7}");Assert.True(shadow.Success);Assert.Equal(9,Assert.Single(shadow.Operations[0].Requests[0].Circuit.Elements.OfType<Voltage>()).Volts);
    }
    [Theory][InlineData("u(0)")][InlineData("uramp(1)")][InlineData("eq0(0)")][InlineData("pwl(0,0,1,1,2)")]
    public void New_behavioral_names_do_not_silently_expand_numparam(string law)
    {var c=DeckParser.Parse($"Parameters\n.param x={{{law}}}\n.end\n",collectDeclarations:true).Declarations!;Assert.False(ParameterEvaluator.Evaluate(c).Success);}
    [Theory][InlineData("pwl(0,-1e308,0,1e308,1)")][InlineData("pwl(0,-1, -1e308,1,1e308)")]
    public void Finite_arguments_cannot_hide_infinite_interpolation_intermediates(string law)
    {var result=Prepare(law);Assert.False(result.Success);Assert.Empty(result.Operations);Assert.NotEmpty(result.Diagnostics);}
}
