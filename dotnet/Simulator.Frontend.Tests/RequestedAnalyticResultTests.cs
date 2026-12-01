using Simulator.Client;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;

/// <summary>Empty native requests cannot fabricate success in the shared execution API.</summary>
public sealed class RequestedAnalyticResultTests
{
    private static RequestedAnalysisPlan Plan()
    {
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse("analytic contract\nV1 in 0 1\nR1 in out 1k\nC1 out 0 1n\n.control\nop\npz in 0 out 0 vol pz\n.endc\n.end\n",collectDeclarations:true));
        Assert.True(plan.Success);return plan;
    }
    // No native process is required for these cases. A real existing host path
    // satisfies the client boundary; launching it would be a regression.
    private static SimulationClient Client()=>new(Environment.ProcessPath!);
    [Fact]
    public async Task An_unbound_empty_operation_is_an_explicit_failure_without_fake_points()
    {
        var plan=Plan();var invalid=plan.Operations[0] with{Requests=[]};
        var result=Assert.Single(await RequestedAnalysis.ExecuteAsync(plan with{Operations=[invalid]},Client()));
        Assert.False(result.Success);Assert.Equal(invalid.Id,result.Id);Assert.Empty(result.Points);Assert.Null(result.PoleZero);
        Assert.Equal("unbound_analytic_operation",result.Diagnostic?.Code);
    }
    [Fact]
    public async Task Cancellation_is_observed_even_when_an_unbound_operation_has_no_points()
    {
        var plan=Plan();var invalid=plan.Operations[0] with{Requests=[]};
        await Assert.ThrowsAnyAsync<OperationCanceledException>(()=>RequestedAnalysis.ExecuteAsync(plan with{Operations=[invalid]},Client(),new CancellationToken(true)));
    }
    [Fact]
    public async Task A_later_bound_analytic_operation_still_returns_its_real_roots()
    {
        var plan=Plan();var invalid=plan.Operations[0] with{Requests=[]};
        var result=await RequestedAnalysis.ExecuteAsync(plan with{Operations=[invalid,plan.Operations[1]]},Client());
        Assert.False(result[0].Success);Assert.True(result[1].Success);
        Assert.Equal(-1000000,Assert.Single(result[1].PoleZero!.Poles),6);Assert.Empty(result[1].Points);
    }
}
