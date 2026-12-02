using FsCheck.Xunit;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Syntax.Tests;

public sealed class VoltageDerivativeTests
{
    [Property(MaxTest=32,Replay="411,20261203")]
    public void Signed_differential_derivative_retains_gauge_invariance_and_constant_offset(byte seed)
    {
        var coefficient=seed%16-8;if(coefficient==0)coefficient=1;
        var syntax=DeckParser.Parse($"derivative\nB1 out 0 I={{{coefficient}*ddt(v(a,b)+2)}}\n.end\n",collectDeclarations:true);
        var catalog=syntax.Declarations!;var source=Assert.Single(catalog.BehavioralSources);
        var result=VoltageDerivativeExpressionEvaluator.Evaluate(catalog,ParameterEvaluator.Evaluate(catalog),source.Expression!);
        Assert.NotNull(result.Form);Assert.Equal(coefficient,result.Form.Farads);
        Assert.Equal(0,result.Form.Control.Terms.Sum(t=>t.Coefficient));Assert.Equal(2,result.Form.Control.Offset);
    }
}
