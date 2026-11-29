using Simulator.Client;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;

/// <summary>Requested sine sources need a resolved output curve, even without stored state.</summary>
public sealed class MemorylessSourceResolutionTests
{
    [Fact]
    public void GroundedBehavioralVoltageHasTheSameMidpointOutputPolicy()
    {
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse("behavior\nV1 in 0 PWL(0 0.3 1u 1.2)\nB1 out 0 V={exp(V(in))}\nR1 out 0 1k\n.tran 100n 1u\n.end\n",collectDeclarations:true));
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        var adaptive=Assert.IsType<TransientConfigured>(Assert.Single(Assert.Single(plan.Operations).Requests).Analysis).Options.Adaptive;
        Assert.NotNull(adaptive);
        Assert.Equal(double.Epsilon,adaptive.MinStepS);
    }
    [Theory]
    [InlineData("SIN(0 1 100MEG 1n 0)")]
    [InlineData("SIN(0 1 100MEG)")]
    public void CurvedMemorylessSourcesHaveAdaptiveOutputAndAnAntialiasStepCeiling(string source)
    {
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse($"curve\nV1 out 0 DC 1 {source}\nR1 out 0 1k\n.tran 10n 1u\n.end\n",collectDeclarations:true));
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        var options=Assert.IsType<TransientConfigured>(Assert.Single(Assert.Single(plan.Operations).Requests).Analysis).Options;
        Assert.NotNull(options.Adaptive);
        Assert.True(options.RetainAdaptiveMidpoints);
        Assert.True(options.MaxStepS<=1.25e-9);
    }

    [Theory]
    [InlineData(".options timeint conststep=1")]
    [InlineData(".options TIMEINT CONSTSTEP=1")]
    public void ExplicitFixedTimeControlRemainsAuthoritative(string option)
    {
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse($"fixed\nV1 out 0 SIN(0 1 100MEG)\nR1 out 0 1k\n{option}\n.tran 10n 1u\n.end\n",collectDeclarations:true));
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        var options=Assert.IsType<TransientConfigured>(Assert.Single(Assert.Single(plan.Operations).Requests).Analysis).Options;
        Assert.Null(options.Adaptive);
        Assert.Equal(1e-8,options.MaxStepS);
    }

    [FsCheck.Xunit.Property(MaxTest=64,Replay="3841,2026112921")]
    public void PositiveFrequencyRequestsRemainWithinTheAuthoredAndSourceStepCeilings(FsCheck.NonNegativeInt input)
    {
        var frequency=100000000+input.Get%100000000;
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse($"frequency\nV1 out 0 SIN(0 1 {frequency})\nR1 out 0 1k\n.tran 10n 1u\n.end\n",collectDeclarations:true));
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        var options=Assert.IsType<TransientConfigured>(Assert.Single(Assert.Single(plan.Operations).Requests).Analysis).Options;
        Assert.NotNull(options.Adaptive);
        Assert.InRange(options.MaxStepS,double.Epsilon,Math.Min(1e-8,1.0/frequency/8));
    }
}

