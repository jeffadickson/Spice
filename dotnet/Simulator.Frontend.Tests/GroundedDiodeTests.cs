using Simulator.Client;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;
/// <summary>A ground-tied junction retains its validated law and identity without relaxing other short profiles.</summary>
public sealed class GroundedDiodeTests
{
    private static RequestedAnalysisPlan Prepare(string body)=>RequestedAnalysis.Prepare(DeckParser.Parse("Grounded junction\nV1 in 0 1\nR1 in out 1k\nC1 out 0 1u\n"+body+"\n.op\n.ac lin 2 100 1000\n.tran 1u 10u\n.end\n",collectDeclarations:true),backend:"faer");
    [Fact]
    public void Grounded_junction_retains_model_and_original_identity_in_each_requested_analysis()
    {
        var plan=Prepare("Dground 0 0 dm\n.model dm D(IS=1e-14 CJO=2p TT=1n)");
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        Assert.Equal(new[]{"op","ac","tran"},plan.Operations.Select(o=>o.Kind));
        foreach(var operation in plan.Operations){foreach(var request in operation.Requests){var d=Assert.Single(request.Circuit.Elements.OfType<SpiceDiode>());Assert.Equal(0,d.P);Assert.Equal(0,d.N);Assert.Equal(1e-14,d.Model.SaturationAmps);Assert.Equal(2e-12,d.Model.JunctionFarads);}}
    }
    [Theory]
    [InlineData("Dground out out dm\n.model dm D")]
    [InlineData("Vbad 0 0 1")]
    [InlineData("Rbad 0 0 1k")]
    public void Unsupported_self_connections_still_refuse_atomically(string body)
    {var plan=Prepare(body);Assert.False(plan.Success);Assert.Empty(plan.Operations);}
    [Theory]
    [InlineData("IS=-1")][InlineData("CJO=-1")][InlineData("N=0")]
    public void Ground_connection_cannot_hide_invalid_model_laws(string parameters)
    {var plan=Prepare($"Dground 0 0 dm\n.model dm D({parameters})");Assert.False(plan.Success);Assert.Empty(plan.Operations);}
}
