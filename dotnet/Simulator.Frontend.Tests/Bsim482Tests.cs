using Simulator.Client;
using Simulator.Frontend;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;
public sealed class Bsim482Tests
{
    [Theory]
    [InlineData(27)]
    [InlineData(-55)]
    [InlineData(100)]
    public void Exact_model_retains_complete_distinct_gate_and_temperature(int temperature)
    {
        var text=$"Exact BSIM4\nVd d 0 1\nVg g 0 1\nM1 d g 0 0 mm l=1u w=10u nf=5\n.model mm nmos(level=14 version=4.82 rgatemod=1 rdsmod=0 rbodymod=0)\n.temp {temperature}\n.op\n.end\n";
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(text,collectDeclarations:true));Assert.Single(plan.Operations);
        var device=Assert.Single(Assert.Single(plan.Operations[0].Requests).Circuit.Elements.OfType<Bsim482>());Assert.Single(device.InternalNodes);Assert.DoesNotContain(device.InternalNodes[0],new[]{device.P,device.N,device.Gate,device.Bulk});Assert.Equal(temperature,device.Model.TemperatureCelsius);Assert.Equal(5,device.Model.InstanceParameters["nf"]);
    }
    [Theory]
    [InlineData("4.81",0)]
    [InlineData("4.82",1)]
    public void Unsupported_versions_and_body_topologies_are_refused(string version,int body)
    {
        var text=$"Bounded BSIM4\nVd d 0 1\nVg g 0 1\nM1 d g 0 0 mm l=1u w=10u\n.model mm nmos(level=14 version={version} rbodymod={body})\n.op\n.end\n";
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(text,collectDeclarations:true));Assert.Empty(plan.Operations);Assert.Contains(plan.Diagnostics,d=>d.Code=="unsupported_bsim482_profile");
    }
}
