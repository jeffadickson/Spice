using System.Text.Json;
using Simulator.Client;
using Simulator.Syntax;
using Simulator.RequestedQualification;
using Xunit;

namespace Simulator.Frontend.Tests;

/// <summary>Whole-card RHSTOL admission and final typed execution policy.</summary>
public sealed class NonlinTransientTests
{
    [Fact]
    public void FinalQualificationRetainsTheNormDisclosureAndNoPolicyHasNoNewWireField()
    {
        const string text="Raw disclosure\nV1 a 0 1\nR1 a b 1k\nC1 b 0 1n\n.options nonlin-tran rhstol=1p\n.tran 1n 2n\n.end\n";
        var syntax=DeckParser.Parse(text,collectDeclarations:true);
        var plan=RequestedAnalysis.Prepare(syntax);
        Assert.True(plan.Success);
        var projection=OriginalProjection.Create(text,syntax,plan.Operations[0],plan);
        Assert.Contains(".options nonlin-tran rhstol=1p",projection.Text);
        Assert.DoesNotContain(projection.Omissions,o=>o.Reason=="raw_transient_infinity_residual_cap_with_physical_floors");
        Assert.Contains(plan.Observations,o=>o.Reason=="raw_transient_infinity_residual_cap_with_physical_floors");
        var absent=JsonSerializer.SerializeToElement(new TransientConfiguration(1e-9,1e-10),WireFormat.Options);
        Assert.False(absent.TryGetProperty("raw_residual_inf_tolerance",out _));
    }
    [Theory]
    [InlineData("nonlin-tran")]
    [InlineData("NONLIN-TRAN")]
    [InlineData("nonlin-transient")]
    public void EvaluatedRawBoundReachesOnlyTheTransientRequest(string scope)
    {
        var plan=Prepare($".param cap=2p\n.options {scope} rhstol={{cap}}");
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        var config=Assert.IsType<TransientConfigured>(Assert.Single(Assert.Single(plan.Operations).Requests).Analysis).Options;
        var wire=JsonSerializer.SerializeToElement(config,WireFormat.Options);
        Assert.Equal(2e-12,wire.GetProperty("raw_residual_inf_tolerance").GetDouble());
        Assert.Null(config.InitialNewton);
        Assert.Null(config.CurrentAbsoluteTolerance);
    }
    [Theory]
    [InlineData(".options nonlin-tran rhstol=0")]
    [InlineData(".options nonlin-tran rhstol=-1")]
    [InlineData(".options nonlin-tran rhstol=1e999")]
    [InlineData(".options nonlin-tran rhstol={missing}")]
    [InlineData(".options nonlin-tran rhstol=1p rhstol=2p")]
    [InlineData(".options nonlin-tran rhstol=1p\n.options nonlin-transient rhstol=1p")]
    [InlineData(".options nonlin-tran rhstol=1p maxstep=20")]
    [InlineData(".options nonlin-tran maxstep=20")]
    [InlineData(".subckt unused a b\n.options nonlin-tran rhstol=1p\nR2 a b 1\n.ends")]
    [InlineData(".control\n.options nonlin-tran rhstol=1p\n.endc")]
    public void InvalidOrUnqualifiedCardsPublishNoOperations(string card)
    {
        var plan=Prepare(card);
        Assert.False(plan.Success);
        Assert.Empty(plan.Operations);
    }
    [Fact]
    public void NoTransientProgramDoesNotSilentlyIgnoreTheOption()
    {
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse("No tran\nV1 a 0 1\nR1 a 0 1\n.options nonlin-tran rhstol=1p\n.op\n.end\n",collectDeclarations:true));
        Assert.False(plan.Success);Assert.Empty(plan.Operations);
    }
    [FsCheck.Xunit.Property(MaxTest=32,Replay="3841,2026113003")]
    public void PositiveEvaluatedValuesAreNotReplacedByTheCurrentFloor(FsCheck.PositiveInt input)
    {
        var n=1+input.Get%100;
        var plan=Prepare($".options nonlin-tran rhstol={n}p");
        Assert.True(plan.Success);
        var config=Assert.IsType<TransientConfigured>(plan.Operations[0].Requests[0].Analysis).Options;
        var actual=JsonSerializer.SerializeToElement(config,WireFormat.Options).GetProperty("raw_residual_inf_tolerance").GetDouble();
        Assert.InRange(Math.Abs(actual-n*1e-12),0,1e-24);
    }
    private static RequestedAnalysisPlan Prepare(string card)=>RequestedAnalysis.Prepare(DeckParser.Parse(
        "Raw safety\nV1 a 0 PULSE(0 1 0 1n 1n 10n 25n)\nR1 a b 1k\nC1 b 0 1n\n"+card+"\n.tran 1n 50n\n.end\n",collectDeclarations:true));
}
