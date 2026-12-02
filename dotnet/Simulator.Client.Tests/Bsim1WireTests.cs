using System.Text.Json;
using Xunit;
namespace Simulator.Client.Tests;
/// <summary>The actual source-generated transport retains every BSIM1 private node and native scalar unit.</summary>
public sealed class Bsim1WireTests
{
    [Fact]
    public void Complete_level4_topology_round_trips_without_collapsing_private_nodes()
    {
        var device=new Bsim1("m",1,0,2,0,[3,4],new(1,27,1e-12,new(){["tox"]=.03,["rsh"]=35,["xpart"]=1},new(){["l"]=10e-6,["w"]=50e-6},["drain","source"]));
        var request=new SimulationRequest("bsim1-wire",new(["0","d","g","di","si"],[device]),new OperatingPoint());
        var json=JsonSerializer.Serialize(request,WireContext.Default.SimulationRequest);
        var decoded=JsonSerializer.Deserialize(json,WireContext.Default.SimulationRequest)!;
        var actual=Assert.IsType<Bsim1>(Assert.Single(decoded.Circuit.Elements));
        Assert.Equal(new[]{3,4},actual.InternalNodes);Assert.Equal(new[]{"drain","source"},actual.Model.InternalNodeNames);
        Assert.Equal(.03,actual.Model.ModelParameters["tox"]);Assert.Equal(10e-6,actual.Model.InstanceParameters["l"]);
        using var document=JsonDocument.Parse(json);Assert.Equal("bsim1",document.RootElement.GetProperty("circuit").GetProperty("elements")[0].GetProperty("kind").GetString());
    }
}
