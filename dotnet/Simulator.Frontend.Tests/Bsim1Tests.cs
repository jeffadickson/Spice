using System.Text.Json;
using Simulator.Client;
using Simulator.Frontend;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;
public sealed class Bsim1Tests
{
    private static RequestedAnalysisPlan Prepare(string model,string instance="",string analysis=".op",string geometry="l=1u w=10u") => RequestedAnalysis.Prepare(DeckParser.Parse($"Exact BSIM1\nVd d 0 1\nVg g 0 1\nM1 d g 0 0 mm {geometry} {instance}\n.model mm nmos(level=4 {model})\n{analysis}\n.end\n",collectDeclarations:true));
    [Theory]
    [InlineData("rsh=35",2)]
    [InlineData("rsh=0",0)]
    [InlineData("rsh=35",1,"nrs=0")]
    public void Full_native_topology_and_units_survive_generated_preparation(string model,int internalCount,string instance="")
    {
        var plan=Prepare(model+" tox=.03 dl=.1 dw=.2 xpart=1 temp=27",instance);
        Assert.Single(plan.Operations);
        var request=Assert.Single(plan.Operations[0].Requests);
        using var json=JsonDocument.Parse(JsonSerializer.Serialize(request,WireFormat.Options));
        var device=Assert.Single(json.RootElement.GetProperty("circuit").GetProperty("elements").EnumerateArray(),e=>e.GetProperty("kind").GetString()=="bsim1");
        var nodes=device.GetProperty("internal_nodes").EnumerateArray().Select(v=>v.GetInt32()).ToArray();
        Assert.Equal(internalCount,nodes.Length);Assert.Equal(internalCount,nodes.Distinct().Count());
        foreach(var node in nodes)Assert.DoesNotContain(node,new[]{device.GetProperty("p").GetInt32(),device.GetProperty("n").GetInt32(),device.GetProperty("gate").GetInt32(),device.GetProperty("bulk").GetInt32()});
        var values=device.GetProperty("model").GetProperty("model_parameters");
        Assert.Equal(.03,values.GetProperty("tox").GetDouble());Assert.Equal(.1,values.GetProperty("dl").GetDouble());Assert.Equal(1,values.GetProperty("xpart").GetDouble());
    }
    [Theory]
    [InlineData("unknown=1","")]
    [InlineData("tox=.03 tox=.04","")]
    [InlineData("xpart=.5","")]
    [InlineData("rsh=-1","")]
    [InlineData("tox=1e999","")]
    [InlineData("rsh=35","nrd=-1")]
    [InlineData("rsh=35","nrs=-1")]
    public void Invalid_scalar_or_geometry_is_refused(string model,string instance)
    {
        var plan=Prepare(model,instance);Assert.Empty(plan.Operations);Assert.Contains(plan.Diagnostics,d=>d.Code=="unsupported_bsim1_profile");
    }
    [Theory]
    [InlineData(".ac lin 1 1k 1k")]
    [InlineData(".tran 1n 10n")]
    public void Dynamic_analyses_are_explicitly_refused(string analysis)
    {
        var plan=Prepare("rsh=35",analysis:analysis);Assert.Empty(plan.Operations);Assert.Contains(plan.Diagnostics,d=>d.Code=="unsupported_bsim1_dynamic");
    }
    [Theory]
    [InlineData("l=0 w=10u","")]
    [InlineData("l=-1u w=10u","")]
    [InlineData("l=1u w=0","")]
    [InlineData("l=1u w=-10u","")]
    [InlineData("l=1u w=10u","m=0")]
    [InlineData("l=1u w=10u","m=-1")]
    [InlineData("l=1u w=10u","off=.5")]
    public void Each_nonpositive_geometry_and_invalid_flag_is_isolated(string geometry,string instance)
    {
        var plan=Prepare("rsh=35",instance,geometry:geometry);Assert.Empty(plan.Operations);Assert.Contains(plan.Diagnostics,d=>d.Code=="unsupported_bsim1_profile");
    }
    [Theory]
    [InlineData("off=0")]
    [InlineData("off=1")]
    public void Both_native_flag_values_are_admitted(string instance)
    {
        var plan=Prepare("rsh=35",instance);Assert.Single(plan.Operations);var device=Assert.Single(Assert.Single(plan.Operations[0].Requests).Circuit.Elements.OfType<Bsim1>());Assert.Equal(double.Parse(instance.AsSpan(4),System.Globalization.CultureInfo.InvariantCulture),device.Model.InstanceParameters["off"]);
    }
    [FsCheck.Xunit.Property(MaxTest=64,Replay="2033,2026120201")]
    public bool Sheet_square_profiles_preserve_exact_topology_and_reject_unknown_fields(FsCheck.NonNegativeInt input)
    {
        var drain=input.Get%3;var source=(input.Get/3)%3;
        var plan=Prepare("rsh=35",$"nrd={drain} nrs={source}");
        var device=Assert.Single(Assert.Single(plan.Operations[0].Requests).Circuit.Elements.OfType<Bsim1>());
        var expected=new List<string>();if(drain!=0)expected.Add("drain");if(source!=0)expected.Add("source");
        Assert.Equal(expected,device.Model.InternalNodeNames);Assert.Equal(expected.Count,device.InternalNodes.Distinct().Count());
        var invalid=Prepare($"rsh=35 unknown{input.Get}=1");
        return invalid.Operations.IsEmpty&&invalid.Diagnostics.Any(d=>d.Code=="unsupported_bsim1_profile");
    }
    [Bsim1OriginalFact]
    public void Unchanged_original_retains_all_501_coordinates_and_ten_prime_nodes()
    {
        var file=Environment.GetEnvironmentVariable("SPICE_BSIM1_ORIGINAL")!;
        Assert.True(Path.IsPathFullyQualified(file));Assert.True(File.Exists(file));
        Assert.Equal("8996a3843bbadf007ce16ceba67cbe6ec227b58389d715b5e325773175ff585d",Convert.ToHexStringLower(System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(file))));
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(File.ReadAllText(file),collectDeclarations:true));
        var operation=Assert.Single(plan.Operations);Assert.Equal(501,operation.Coordinates.Length);Assert.Equal(501,operation.Requests.Length);
        Assert.Equal(0,operation.Coordinates[0]);Assert.Equal(5,operation.Coordinates[^1]);
        foreach(var request in operation.Requests)
        {
            var devices=request.Circuit.Elements.OfType<Bsim1>().ToArray();Assert.Equal(5,devices.Length);
            Assert.Equal(10,devices.SelectMany(d=>d.InternalNodes).Distinct().Count());
            Assert.All(devices,d=>{Assert.Equal(new[]{"drain","source"},d.Model.InternalNodeNames);Assert.Equal(35,d.Model.ModelParameters["rsh"]);Assert.Equal(.03,d.Model.ModelParameters["tox"]);});
        }
    }}
/// <summary>The unchanged external corpus is an explicit qualification input, not a default-test dependency.</summary>
public sealed class Bsim1OriginalFactAttribute:FactAttribute
{
    public Bsim1OriginalFactAttribute(){if(string.IsNullOrEmpty(Environment.GetEnvironmentVariable("SPICE_BSIM1_ORIGINAL")))Skip="Set SPICE_BSIM1_ORIGINAL to the hash-pinned unchanged original corpus deck for qualification.";}
}