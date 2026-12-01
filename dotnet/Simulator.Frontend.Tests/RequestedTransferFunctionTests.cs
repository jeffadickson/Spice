using System.Collections.Immutable;
using Simulator.Syntax;
using Simulator.Client;
using Xunit;
namespace Simulator.Frontend.Tests;

/// <summary>Requested transfers bind original directives, rather than silently selecting OP.</summary>
public sealed class RequestedTransferFunctionTests
{
    internal static DeckSyntax Deck(string instructions=".tf v(out) V1",string extra="")=>DeckParser.Parse(
        $"Requested transfer\nV1 in 0 DC 2 AC 1\nR1 in out 2k\nR2 out 0 4k\nC1 out 0 1u\n{extra}\n{instructions}\n.end\n",collectDeclarations:true);
    [Fact]
    public void Generated_catalog_retains_root_transfer_identity()
    {
        var syntax=Deck();Assert.Equal("accepted_structure",syntax.Status);
        Assert.Equal("tf",Assert.Single(syntax.Declarations!.Analyses).Kind);
    }
    [Fact]
    public void Every_root_transfer_is_prepared_in_authored_order_with_ordinary_analyses()
    {
        var syntax=Deck(".op\n.tf v(out) V1\n.ac lin 1 100 100\n.tf v(in,out) V1");
        var plan=RequestedAnalysis.Prepare(syntax);Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        Assert.Equal(new[]{"op","tf","ac","tf"},plan.Operations.Select(o=>o.Kind));
        Assert.Empty(plan.Operations[1].Requests);Assert.Empty(plan.Operations[3].Requests);
        Assert.DoesNotContain(plan.Observations,o=>o.Name.Equals(".tf",StringComparison.OrdinalIgnoreCase));
    }
    [Theory]
    [InlineData(".tf i(V1) V1")][InlineData(".tf v(out) I1")]
    [InlineData(".tf v(absent) V1")][InlineData(".tf v(out) V1 extra")]
    public void Unsupported_transfer_contracts_refuse_atomically(string instruction)
    {
        var plan=RequestedAnalysis.Prepare(Deck(instruction));Assert.False(plan.Success);Assert.Empty(plan.Operations);
    }
    [Fact]
    public void Transfers_do_not_make_a_sibling_unimplemented_analysis_disappear()
    {
        var plan=RequestedAnalysis.Prepare(Deck(".tf v(out) V1\n.sens v(out)"));
        Assert.False(plan.Success);Assert.Empty(plan.Operations);
    }
    [Fact]
    public async Task Direct_callers_cannot_relabel_or_attach_native_points_to_a_transfer()
    {
        var plan=RequestedAnalysis.Prepare(Deck(".op\n.tf v(out) V1"));Assert.True(plan.Success);
        var transfer=plan.Operations[1];var ordinary=plan.Operations[0];
        var forged=new[]{transfer with{Kind="op"},transfer with{Requests=ordinary.Requests},ordinary with{Kind="tf"}};
        var client=new SimulationClient(Path.GetFullPath("must-not-launch-a-native-process.exe"));
        var results=await RequestedAnalysis.ExecuteAsync(plan with{Operations=forged.ToImmutableArray()},client);
        Assert.All(results,r=>{Assert.False(r.Success);Assert.Empty(r.Points);Assert.Equal("invalid_tf_operation_contract",r.Diagnostic?.Code);});
    }
}
