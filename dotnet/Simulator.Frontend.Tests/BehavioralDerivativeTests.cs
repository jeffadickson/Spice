using Simulator.Client;
using Simulator.Syntax;
using Simulator.RequestedQualification;
using System.Security.Cryptography;
using System.Text.Json;
using System.Runtime.CompilerServices;
using Xunit;
namespace Simulator.Frontend.Tests;

public sealed class BehavioralDerivativeTests
{
    [Theory]
    [InlineData("-ddt(v(in))")]
    [InlineData("2m*ddt(v(in,out))")]
    public void Signed_linear_derivative_current_prepares_existing_native_primitives(string law)
    {
        var syntax=DeckParser.Parse("derivative\nV1 in 0 dc=0 ac=1\nV2 out 0 0\nB1 in 0 I={"+law+"}\n.ac lin 1 1000 1000\n.end\n",collectDeclarations:true);
        var plan=RequestedAnalysis.Prepare(syntax);Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        var elements=plan.CircuitPreparation!.Request!.Circuit.Elements;
        Assert.Single(elements.OfType<Capacitor>());Assert.Single(elements.OfType<Cccs>());
        Assert.All(elements.OfType<Capacitor>(),c=>Assert.True(c.Farads>0));
        Assert.Equal(2,plan.CircuitPreparation.RootNodes.Count);
    }

    [Theory]
    [InlineData("I","ddt(v(in)^2)")]
    [InlineData("V","ddt(v(in))")]
    [InlineData("I","ddt(ddt(v(in)))")]
    [InlineData("I","ddt(v(in))+1")]
    [InlineData("I","time*ddt(v(in))")]
    public void Unqualified_stateful_laws_refuse_without_partial_operations(string quantity,string law)
    {
        var syntax=DeckParser.Parse("refuse\nV1 in 0 1\nB1 in 0 "+quantity+"={"+law+"}\n.op\n.end\n",collectDeclarations:true);
        var plan=RequestedAnalysis.Prepare(syntax);Assert.False(plan.Success);Assert.Empty(plan.Operations);
    }

    [Fact]
    public void Derivative_auxiliaries_preserve_node_and_element_budget_atomicity()
    {
        var syntax=DeckParser.Parse("budgets\nV1 in 0 0\nB1 in 0 I={-ddt(v(in))}\n.op\n.end\n",collectDeclarations:true);
        foreach(var limits in new[]{new BridgeLimits(MaxElements:3),new BridgeLimits(MaxNodes:2)})
        {var plan=RequestedAnalysis.Prepare(syntax,limits:limits);Assert.False(plan.Success);Assert.Empty(plan.Operations);Assert.Contains(plan.Diagnostics,d=>d.Code is "element_budget" or "node_budget");}
        var catalog=syntax.Declarations!;var source=Assert.Single(catalog.BehavioralSources);
        Assert.False(BehavioralSourceLowering.Prepare(catalog,source,ParameterEvaluator.Evaluate(catalog)).Success);
    }

    [RequestedNativeFact]
    public async Task Authored_derivative_current_dc_agrees_and_ac_oracle_semantic_gap_is_explicit()
    {
        var parent=Environment.GetEnvironmentVariable("SPICE_REQUESTED_ARTIFACTS")!;
        var folder=Path.Combine(parent,Guid.NewGuid().ToString("N"));Directory.CreateDirectory(folder);
        var input=Path.Combine(folder,"derivative-ac.cir");
        // The DC derivative is zero. Our physical controlled-charge AC law is
        // j*omega, whereas this pinned ngspice B-source DDT returns zero in AC.
        // Keep that semantic difference explicit; it supplies no compatibility gain.
        await File.WriteAllTextAsync(input,"derivative AC contract\nV1 in 0 DC 1 AC 1\nV2 out 0 DC 0\nB1 in 0 I={-2m*ddt(v(in,out))}\n.op\n.ac dec 3 1 1000\n.print op v(in) i(V1)\n.print ac vr(in) vi(in) ir(V1) ii(V1)\n.end\n");
        var inventory=Path.Combine(folder,"inventory.json");
        var hash=Convert.ToHexString(SHA256.HashData(await File.ReadAllBytesAsync(input))).ToLowerInvariant();
        await File.WriteAllTextAsync(inventory,JsonSerializer.Serialize(new{rows=new[]{new{scope="ngspice",path=Path.GetFileName(input),result=new{Sha256=hash}}}}));
        await RequestedCorpus.RunAsync([Repository(),folder,Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE")!,Environment.GetEnvironmentVariable("SPICE_CORPUS_NGSPICE")!,inventory,Path.Combine(folder,"replay"),"120","faer","100000"]);
        using var summary=JsonDocument.Parse(await File.ReadAllTextAsync(Path.Combine(folder,"replay","summary.json")));
        Assert.True(summary.RootElement.GetProperty("provenance_valid").GetBoolean());
        var row=Assert.Single(summary.RootElement.GetProperty("rows").EnumerateArray());
        Assert.True(row.GetProperty("requested_executed").GetBoolean(),row.GetRawText());
        Assert.False(row.GetProperty("native_agreed").GetBoolean());
        var operations=row.GetProperty("operations").EnumerateArray().ToArray();
        Assert.Equal("agreed",operations[0].GetProperty("comparison").GetProperty("status").GetString());
        Assert.Equal("numerical_disagreement",operations[1].GetProperty("comparison").GetProperty("status").GetString());
        Assert.Contains(operations[1].GetProperty("comparison").GetProperty("observables").EnumerateArray(),
            o=>o.GetProperty("native_signal").GetString()=="i(V1)"&&o.GetProperty("failed").GetInt32()==10);
    }

    [DerivativeOriginalFact]
    public async Task Original_ddt_executes_but_retains_the_two_stock_oracle_startup_disagreements()
    {
        var input=Environment.GetEnvironmentVariable("SPICE_DERIVATIVE_DECK")!;Assert.True(File.Exists(input));
        var parent=Environment.GetEnvironmentVariable("SPICE_REQUESTED_ARTIFACTS")!;
        var folder=Path.Combine(parent,Guid.NewGuid().ToString("N"));Directory.CreateDirectory(folder);
        var inventory=Path.Combine(folder,"inventory.json");var hash=Convert.ToHexString(SHA256.HashData(await File.ReadAllBytesAsync(input))).ToLowerInvariant();
        await File.WriteAllTextAsync(inventory,JsonSerializer.Serialize(new{rows=new[]{new{scope="ngspice",path=Path.GetFileName(input),result=new{Sha256=hash}}}}));
        await RequestedCorpus.RunAsync([Repository(),Path.GetDirectoryName(input)!,Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE")!,Environment.GetEnvironmentVariable("SPICE_CORPUS_NGSPICE")!,inventory,Path.Combine(folder,"replay"),"120","faer","100000"]);
        using var summary=JsonDocument.Parse(await File.ReadAllTextAsync(Path.Combine(folder,"replay","summary.json")));
        Assert.True(summary.RootElement.GetProperty("provenance_valid").GetBoolean());
        var row=Assert.Single(summary.RootElement.GetProperty("rows").EnumerateArray());
        Assert.True(row.GetProperty("requested_executed").ValueKind==JsonValueKind.True,row.GetRawText());
        Assert.False(row.GetProperty("native_agreed").GetBoolean());
        var observables=row.GetProperty("operations")[0].GetProperty("comparison").GetProperty("observables").EnumerateArray().ToArray();
        Assert.Equal(0,observables.Single(o=>o.GetProperty("unit").GetString()=="V").GetProperty("failed").GetInt32());
        Assert.Equal(2,observables.Single(o=>o.GetProperty("unit").GetString()=="A").GetProperty("failed").GetInt32());
    }
    private static string Repository([CallerFilePath]string file="")=>Directory.GetParent(Path.GetDirectoryName(file)!)!.Parent!.FullName;

    /// <summary>The frozen external deck is additional evidence, not a generic native-test prerequisite.</summary>
    private sealed class DerivativeOriginalFactAttribute:FactAttribute
    {
        public DerivativeOriginalFactAttribute()
        {
            if(!File.Exists(Environment.GetEnvironmentVariable("SPICE_DERIVATIVE_DECK"))||
               !File.Exists(Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE"))||
               !File.Exists(Environment.GetEnvironmentVariable("SPICE_CORPUS_NGSPICE"))||
               !Directory.Exists(Environment.GetEnvironmentVariable("SPICE_REQUESTED_ARTIFACTS")))
                Skip="Set the frozen derivative input, native executables and existing E: artifact directory.";
        }
    }
}
