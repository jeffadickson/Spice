using System.Text.Json;
using Xunit;
namespace Simulator.Client.Tests;

/// <summary>The actual source-generated public transport preserves all four terminals and per-length SI parameters.</summary>
public sealed class LtraWireTests
{
    [Fact]
    public void Bounded_line_round_trips_through_source_generated_metadata()
    {
        var line=new Ltra("O1",1,2,3,4,new(2,3e-6,4e-9,5));
        var request=new SimulationRequest("line-wire",new(["0","a","b","c","d"],[line]),new Ac([10,1000]));
        var json=JsonSerializer.Serialize(request,WireFormat.Options);
        var decoded=JsonSerializer.Deserialize<SimulationRequest>(json,WireFormat.Options)!;
        Assert.Equal(line,Assert.IsType<Ltra>(Assert.Single(decoded.Circuit.Elements)));
        using var doc=JsonDocument.Parse(json);
        var element=doc.RootElement.GetProperty("circuit").GetProperty("elements")[0];
        Assert.Equal("ltra",element.GetProperty("kind").GetString());
        Assert.Equal(3,element.GetProperty("p2").GetInt32());Assert.Equal(4,element.GetProperty("n2").GetInt32());
        Assert.Equal(3e-6,element.GetProperty("model").GetProperty("inductance").GetDouble());
        Assert.Equal(4e-9,element.GetProperty("model").GetProperty("capacitance").GetDouble());
    }
}
