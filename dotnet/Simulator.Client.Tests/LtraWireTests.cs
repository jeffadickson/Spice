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
        Assert.False(element.TryGetProperty("history_controls",out _));
        Assert.Equal(3,element.GetProperty("p2").GetInt32());Assert.Equal(4,element.GetProperty("n2").GetInt32());
        Assert.Equal(3e-6,element.GetProperty("model").GetProperty("inductance").GetDouble());
        Assert.Equal(4e-9,element.GetProperty("model").GetProperty("capacitance").GetDouble());
    }
    [Fact]
    public void Nondefault_history_controls_round_trip_with_native_field_names()
    {
        var line=new Ltra("O1",1,0,2,0,new(2,3e-6,4e-9,5)){HistoryControls=new(CompactAbsoluteTolerance:1e-14)};
        var request=new SimulationRequest("line-history-wire",new(["0","a","b"],[line]),new OperatingPoint());
        var json=JsonSerializer.Serialize(request,WireFormat.Options);
        var decoded=JsonSerializer.Deserialize<SimulationRequest>(json,WireFormat.Options)!;
        Assert.Equal(line,Assert.IsType<Ltra>(Assert.Single(decoded.Circuit.Elements)));
        using var doc=JsonDocument.Parse(json);
        var controls=doc.RootElement.GetProperty("circuit").GetProperty("elements")[0].GetProperty("history_controls");
        Assert.Equal(1,controls.GetProperty("breakpoint_relative_tolerance").GetDouble());
        Assert.Equal(1,controls.GetProperty("breakpoint_absolute_tolerance").GetDouble());
        Assert.Equal(1e-3,controls.GetProperty("compact_relative_tolerance").GetDouble());
        Assert.Equal(1e-14,controls.GetProperty("compact_absolute_tolerance").GetDouble());
        Assert.True(controls.GetProperty("step_limit").GetBoolean());Assert.False(controls.GetProperty("trunc_dont_cut").GetBoolean());
        Assert.Equal(new LtraHistoryControls(),new LtraHistoryControls(1,1,1e-3,1e-12,true,false));
        Assert.Equal(4,doc.RootElement.GetProperty("circuit").GetProperty("elements")[0].GetProperty("model").EnumerateObject().Count());
    }
    [Theory][InlineData(3)][InlineData(null)]
    public void Integration_recovery_count_decodes_from_source_generated_metadata_and_preserves_old_payloads(int? count)
    {
        var manifest=new ResultManifest("1","line-history","succeeded",true,[],[],[],[],[],
            new IntegrationInfo("backward_euler","operating_point",2,0,2,0,2,0,0),
            new BackendInfo("test","cpu",128,false,false,true,false,"test"),"hash");
        var node=System.Text.Json.Nodes.JsonNode.Parse(JsonSerializer.Serialize(manifest,WireFormat.Options))!;
        if(count is {} value)node["integration"]!["line_absolute_recoveries"]=value;
        var decoded=JsonSerializer.Deserialize<ResultManifest>(node.ToJsonString(),WireFormat.Options)!;
        Assert.Equal(count,decoded.Integration!.LineAbsoluteRecoveries);
        var roundTrip=System.Text.Json.Nodes.JsonNode.Parse(JsonSerializer.Serialize(decoded,WireFormat.Options))!;
        Assert.Equal(count,roundTrip["integration"]!["line_absolute_recoveries"]?.GetValue<int>());
    }
}
