using System.Text.Json;
using System.Text.Json.Nodes;
using Simulator.Client;
using Xunit;
public sealed class NoiseWireTests
{
    private static JsonObject Payload()=>JsonNode.Parse("""
    {"schema_version":"1","case_id":"noise","status":"succeeded","complete":true,
     "signals":[{"id":"v(x)","quantity":"voltage","unit":"V"}],"samples":[{"time_s":0,"values":[0.5]}],"ac_samples":[],
     "measurements":[],"assertions":[],"backend":{"id":"test","placement":"cpu","max_unknowns":256,"sparse":false,"gpu":false,"complex":true,"prepared_real":false,"provider_version":"test"},"request_sha256":"hash",
     "noise":{"samples":[{"frequency_hz":1,"output_density":2e-9,"input_density":4e-11},{"frequency_hz":10,"output_density":2e-9,"input_density":4e-11}],"output_total":6e-9,"input_total":1.2e-10,"output_unit":"V","input_unit":"A","representation":"amplitude_density","bias":[0.5],"complex_solves":4}}
    """)!.AsObject();
    private static SimulationResponse Response(JsonObject p)=>new("1","succeeded",true,JsonSerializer.SerializeToElement(p));
    [Fact] public void Typed_noise_and_absent_old_payloads_roundtrip()
    {
        var p=Payload();var m=Response(p).ReadManifest();Assert.Equal(2,m.Noise!.Samples.Length);
        Assert.Equal(6e-9,m.Noise.OutputTotal);Assert.Equal(.5,m.Samples.Single().Values.Single());
        p.Remove("noise");Assert.Null(Response(p).ReadManifest().Noise);
        var request=new SimulationRequest("test",new(["0","x"],[new Resistor("R",1,0,50)]),new Noise([1,10],1,0,"I",[new("R",2,298.15,100,1e-6,1e-5,1e-8,1e-8,1,1,1e-16,1.1,1)]));
        var wire=JsonSerializer.SerializeToElement(request,WireFormat.Options).GetProperty("analysis");
        Assert.Equal("noise",wire.GetProperty("kind").GetString());Assert.Equal(100,wire.GetProperty("resistors")[0].GetProperty("per_copy_ohms").GetDouble());
        Assert.Equal(13,wire.GetProperty("resistors")[0].EnumerateObject().Count());
    }
    [Theory]
    [InlineData("output_total")][InlineData("input_total")][InlineData("complex_solves")]
    public void Missing_numeric_noise_fields_never_default_to_zero(string field)
    {var p=Payload();p["noise"]!.AsObject().Remove(field);Assert.Throws<InvalidDataException>(()=>Response(p).ReadManifest());}
    [Theory]
    [InlineData("output_unit","V^2")][InlineData("input_unit","W")][InlineData("representation","power_density")]
    public void Squared_and_wrong_dimensions_refuse(string field,string value)
    {var p=Payload();p["noise"]![field]=value;Assert.Throws<InvalidDataException>(()=>Response(p).ReadManifest());}
    [Fact] public void Duplicate_frequency_and_mismatched_bias_refuse()
    {
        var p=Payload();p["noise"]!["samples"]![1]!["frequency_hz"]=1;
        Assert.Throws<InvalidDataException>(()=>Response(p).ReadManifest());
        p=Payload();p["noise"]!["bias"]![0]=2;
        Assert.Throws<InvalidDataException>(()=>Response(p).ReadManifest());
    }
    [Fact] public void Duplicate_fields_are_rejected_before_publication()
    {
        var json=Payload().ToJsonString().Replace("\"output_total\":6E-09","\"output_total\":6E-09,\"output_total\":6E-09");
        // Construct a duplicate independent of serializer exponent formatting.
        var at=json.IndexOf("\"noise\":",StringComparison.Ordinal);json=json.Insert(at+9,"\"output_total\":6e-9,");
        Assert.Throws<InvalidDataException>(()=>new SimulationResponse("1","succeeded",true,JsonDocument.Parse(json).RootElement.Clone()).ReadManifest());
    }
}
