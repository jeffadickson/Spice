using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;

/// <summary>Physical probe names are literals, even when they collide with macro formals.</summary>
public sealed class RuntimeFunctionTests
{
    private static BehavioralSourcePreparation Prepare(string definitions,string expression)
    {
        var parsed=DeckParser.Parse($"function probes\n{definitions}\nB1 out 0 V={{{expression}}}\n.end\n",collectDeclarations:true);
        Assert.Equal("accepted_structure",parsed.Status);
        var catalog=parsed.Declarations!;
        return BehavioralSourceLowering.Prepare(catalog,Assert.Single(catalog.BehavioralSources),ParameterEvaluator.Evaluate(catalog));
    }

    [Theory]
    [InlineData(".func f(p) 'v(p)+p'","f(17)",17,1)]
    [InlineData(".func f(p) 'p+v(p)+p'","f(17)",34,1)]
    [InlineData(".func f(p) 'p*v(p)'","f(2+3)",0,5)]
    [InlineData(".func g(p) 'v(p)+p'\n.func f(x) '2*g(x)'","f(17)",34,2)]
    public void Affine_macros_preserve_literal_nodes_and_bind_numeric_values(string definitions,string expression,double offset,double coefficient)
    {
        var result=Prepare(definitions,expression);
        Assert.True(result.Success,string.Join(',',result.Diagnostics.Select(d=>d.Code)));
        Assert.Equal(offset,result.Source!.Offset);
        var term=Assert.Single(result.Source.Terms);Assert.Equal("p",term.Node.Text);Assert.Equal(coefficient,term.Coefficient);
        Assert.InRange(term.Node.Range.Start,result.Source.Range.Start,result.Source.Range.Start+result.Source.Range.Length);
    }

    [Theory]
    [InlineData(".func f(p) 'f(p)+v(p)'","f(1)")]
    [InlineData(".func f(p) 'p+v(p)'","f(v(in))")]
    [InlineData(".func f(p) 'p>0?v(p):0'","f(1)")]
    [InlineData(".func f(p) 'p+v(p)'","f(1,2)")]
    [InlineData(".func f(p,p) 'p+v(p)'","f(1,2)")]
    [InlineData(".func f(p) 'v(p)*v(other)'","f(1)")]
    public void Unsupported_macros_refuse_atomically(string definitions,string expression)
    {
        var result=Prepare(definitions,expression);Assert.False(result.Success);Assert.Null(result.Source);Assert.NotEmpty(result.Diagnostics);
    }

    [Fact]
    public void Scalar_conditionals_inside_macros_still_use_the_scalar_evaluator()
    {
        var result=Prepare(".func clamp(x,p,n) 'x<p?p:x>n?n:x'\n.func f(x) 'v(p)+clamp(x,3,5)'","f(2)");
        Assert.True(result.Success,string.Join(',',result.Diagnostics.Select(d=>d.Code)));Assert.Equal(3,result.Source!.Offset);
        Assert.Equal("p",Assert.Single(result.Source.Terms).Node.Text);
    }

    [Fact]
    public void Current_probe_name_is_not_replaced_by_the_numeric_argument()
    {
        var parsed=DeckParser.Parse("branch macro\n.func f(n,vp) 'n+i(vp)+vp'\nB1 out 0 V={f(17,10000)}\n.end\n",collectDeclarations:true);
        var c=parsed.Declarations!;var source=Assert.Single(c.BehavioralSources);
        var result=AffineVoltageExpressionEvaluator.EvaluateBranchCurrents(c,ParameterEvaluator.Evaluate(c),source.Expression!);
        Assert.Empty(result.Diagnostics);Assert.Equal(10017,result.Form!.Offset);
        var branch=Assert.Single(result.Form.Terms);Assert.Equal("vp",branch.Branch.Text);Assert.Equal(1,branch.Coefficient);
        Assert.Equal(source.Expression!.Range,branch.Branch.Range);
    }

    [Fact]
    public void Unexpanded_expressions_keep_exact_physical_offsets()
    {
        var result=Prepare(".func unused(x) 'x'","2 * v(p) + 1");
        Assert.True(result.Success);var term=Assert.Single(result.Source!.Terms);
        Assert.Equal(3,term.Node.Range.Line);Assert.Equal(1,term.Node.Range.Length);
    }

    [Fact]
    public void Scalar_short_circuit_does_not_evaluate_an_inactive_recursive_branch()
    {
        var result=Prepare(".func f(x) 'x>0?1:f(1)'","v(p)+f(1)");
        Assert.True(result.Success,string.Join(',',result.Diagnostics.Select(d=>d.Code)));Assert.Equal(1,result.Source!.Offset);
    }

    [Theory]
    [InlineData("time")][InlineData("temper")][InlineData("hertz")]
    public void Runtime_like_names_can_be_numeric_formals(string formal)
    {
        var result=Prepare($".func f({formal}) '{formal}>0?1:f(1)'","v(p)+f(1)");
        Assert.True(result.Success,string.Join(',',result.Diagnostics.Select(d=>d.Code)));Assert.Equal(1,result.Source!.Offset);
    }

    [Fact]
    public void An_inactive_runtime_branch_is_still_outside_the_affine_contract()
    {
        Assert.False(Prepare(".func f(x) 'x>0?1:v(p)'","f(1)").Success);
    }

    [Fact]
    public void Definition_function_namespace_and_actual_instance_values_are_distinct()
    {
        var parsed=DeckParser.Parse("lexical functions\n.param free=9\n.func f(x) 'v(p)+sin(x)+free'\nX1 out cell free=7\n.subckt cell out free=2\n.func sin(x) '100'\nB1 out 0 V={f(1)}\n.ends\n.end\n",collectDeclarations:true);
        var c=parsed.Declarations!;var instance=Assert.Single(InstanceBinder.Bind(c).Instances);
        var env=ParameterEvaluator.ForInstance(c,instance,ParameterEvaluator.Evaluate(c));
        var result=BehavioralSourceLowering.Prepare(c,Assert.Single(c.BehavioralSources),env);
        Assert.True(result.Success,string.Join(',',result.Diagnostics.Select(d=>d.Code)));
        Assert.Equal(7+Math.Sin(1),result.Source!.Offset,12);
    }

    [Theory]
    [InlineData("f(1) junk")][InlineData("f(1);garbage")][InlineData("f(1))")][InlineData("f(")]
    public void Malformed_calls_cannot_be_accepted_as_a_valid_prefix(string text)
    {
        var parsed=DeckParser.Parse("invalid macro\n.func f(p) 'v(p)+p'\n.end\n",collectDeclarations:true);
        var c=parsed.Declarations!;var result=AffineVoltageExpressionEvaluator.Evaluate(c,ParameterEvaluator.Evaluate(c),new(text,new(20,text.Length,2,1)));
        Assert.Null(result.Form);Assert.NotEmpty(result.Diagnostics);
    }

    [FsCheck.Xunit.Property(MaxTest=64,Replay="8121,2026113027")]
    public bool Scalar_binding_preserves_gain_and_offset_without_renaming_the_probe(int input)
    {
        var gain=input%1000;var result=Prepare(".func f(p) 'p*v(p)+p'",$"f({gain})");
        return result.Success&&result.Source!.Offset==gain&&(gain==0?result.Source.Terms.IsEmpty:result.Source.Terms.Length==1&&result.Source.Terms[0].Node.Text=="p"&&result.Source.Terms[0].Coefficient==gain);
    }
}
