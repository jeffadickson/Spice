using Simulator.Client;
using Simulator.Syntax;
using System.Text.Json;
using Xunit;
namespace Simulator.Frontend.Tests;
/// <summary>Extrema remain typed dynamic laws, including unknown-input and unsupported-time boundaries.</summary>
public sealed class ExtremaExpressionTests
{
    private static RequestedAnalysisPlan Plan(string expression,string definitions="")=>RequestedAnalysis.Prepare(DeckParser.Parse(
        $"Extrema\n{definitions}\nV1 input 0 2\nV2 other 0 3\nB1 out 0 V={{{expression}}}\nR1 out 0 1k\n.op\n.end\n",collectDeclarations:true));
    [Theory][InlineData("max(0,v(input))","max")][InlineData("max(v(input),0)","max")]
    [InlineData("min(0,v(input))","min")][InlineData("min(v(input),0)","min")]
    [InlineData(" max(v(input),1e308) ","max")]
    public void Unknown_inputs_are_not_folded_into_the_selected_constant_operand(string law,string operation)
    {
        var plan=Plan(law);Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        var source=Assert.Single(plan.Operations[0].Requests[0].Circuit.Elements.OfType<BehavioralVoltage>());
        Assert.NotEqual(source.Cp,source.Cn);
        using var json=JsonDocument.Parse(JsonSerializer.Serialize(source.Expression,WireFormat.Options));
        Assert.Equal(operation,json.RootElement.GetProperty("op").GetString());
        var round=JsonSerializer.Deserialize<BoundedExpression>(json.RootElement.GetRawText(),WireFormat.Options);
        Assert.Equal(source.Expression,round);
    }
    [Theory][InlineData("max(v(input),v(other))")][InlineData("min(0,ln(-1))")]
    [InlineData("max(time,0)")][InlineData("min(time,0)")][InlineData("max(0,v(input),1)")]
    public void Invalid_domains_arity_controls_and_smooth_time_profiles_refuse_atomically(string law)
    {var plan=Plan(law);Assert.False(plan.Success);Assert.Empty(plan.Operations);}
    [Fact]
    public void Declared_extremum_name_keeps_macro_precedence()
    {
        var plan=Plan("max(v(input),2)",".func max(x,y) {x*x+y}");
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        var source=Assert.Single(plan.Operations[0].Requests[0].Circuit.Elements.OfType<BehavioralVoltage>());
        Assert.IsType<ExpressionAdd>(source.Expression);
    }
}
