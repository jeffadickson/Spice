using Simulator.Client;
using Simulator.Frontend;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;
public sealed class VbicTests
{
    [Theory][InlineData("npn",1)][InlineData("pnp",-1)]
    public void Level4_preserves_full_node_topology_and_polarity(string family,int polarity)
    {
        var text=$"VBIC DC\nVc c 0 1\nVb b 0 .65\nQ1 c b 0 mm m=2\n.model mm {family}(level=4 is=1e-16 rcx=10 rbx=10 re=2 rs=20 td=20p)\n.op\n.end\n";
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(text,collectDeclarations:true));
        var q=Assert.Single(Assert.Single(Assert.Single(plan.Operations).Requests).Circuit.Elements.OfType<Vbic>());
        Assert.Equal(polarity,q.Model.Polarity);Assert.Equal(9,q.InternalNodes.Length);Assert.Equal(2,q.Model.InstanceParameters["m"]);
        Assert.Equal(new[]{"collector","base","emitter","substrate","collCI","baseBP","baseBI","xf1","xf2"},q.Model.InternalNodeNames);
    }
    [Theory][InlineData("rcx=-1")][InlineData("rbx=-1")][InlineData("re=-1")][InlineData("rs=-1")][InlineData("td=-1p")][InlineData("rcx=1 rcx=2")]
    public void Invalid_topology_selectors_refuse_without_partial_operations(string terms)
    {
        var text=$"Invalid VBIC\nVc c 0 1\nVb b 0 .65\nQ1 c b 0 mm\n.model mm npn(level=4 {terms})\n.op\n.end\n";
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(text,collectDeclarations:true));
        Assert.Empty(plan.Operations);Assert.NotEmpty(plan.Diagnostics);
    }    [Theory][InlineData(-55)][InlineData(150)]
    public void Explicit_operating_temperature_reaches_the_native_contract(int temperature)
    {
        var text=$"VBIC temperature\nVc c 0 1\nVb b 0 .65\nQ1 c b 0 mm\n.model mm npn(level=4)\n.temp {temperature}\n.op\n.end\n";
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(text,collectDeclarations:true));
        var q=Assert.Single(Assert.Single(Assert.Single(plan.Operations).Requests).Circuit.Elements.OfType<Vbic>());
        Assert.Equal(temperature,q.Model.TemperatureCelsius);
    }    [Theory]
    [InlineData("", "trapezoidal")]
    [InlineData(".options method=gear maxord=1\n", "backward_euler")]
    [InlineData(".options method=trap\n", "trapezoidal")]
    public void Charged_vbic_transient_preserves_method_and_adaptive_history(string setting,string method)
    {
        var text="VBIC charge\nVc c 0 1\nVb b 0 dc .65 sin(.65 .001 1g)\nQ1 c b 0 mm\n.model mm npn(level=4 td=20p cje=1p cjc=2p)\n"
            +setting+".tran 1p 200p 0 10p\n.end\n";
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(text,collectDeclarations:true));
        Assert.Empty(plan.Diagnostics);
        var operation=Assert.Single(plan.Operations);
        var request=Assert.Single(operation.Requests);
        var options=Assert.IsType<TransientConfigured>(request.Analysis).Options;
        Assert.Equal(method,options.Method);
        Assert.NotNull(options.Adaptive);
        Assert.Null(options.InitialState);
        Assert.NotNull(options.InitialNewton);
        Assert.Null(options.InitialNewton.Continuation);
        Assert.InRange(Math.Abs(options.MaxStepS-10e-12),0,1e-26);
        Assert.True(options.RetainAdaptiveMidpoints);
    }
}
