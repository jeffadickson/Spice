using Simulator.Client;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;

/// <summary>Comma-pair temperature coefficients retain both physical terms and reject ambiguous tails.</summary>
public sealed class StorageTemperaturePairTests
{
    private static RequestedAnalysisPlan Prepare(string card) => RequestedAnalysis.Prepare(DeckParser.Parse(
        "Temperature pair\nV1 a 0 AC 1\nR1 a b 1k\n"+card+"\n.ac lin 2 10 20\n.end\n",collectDeclarations:true));

    [Theory]
    [InlineData("L1 b 0 10m TEMP=37 TC=.01,.002", .013)]
    [InlineData("L1 b 0 10m TEMP=37 TC={.005*2},{.004/2}", .013)]
    [InlineData("C1 b 0 10n TEMP=37 TC=.01,.002", 13e-9)]
    [InlineData("C1 b 0 10n TEMP=37 TC=-.01,.002", 11e-9)]
    public void Both_coefficients_are_resolved_before_each_analysis(string card,double expected)
    {
        var plan=Prepare(card);
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        var element=plan.Operations[0].Requests[0].Circuit.Elements.Single(e=>e is Inductor or Capacitor);
        var actual=element is Inductor l?l.Henries:((Capacitor)element).Farads;
        Assert.True(Math.Abs(actual-expected)<Math.Abs(expected)*1e-12);
    }

    [FsCheck.Xunit.Property(MaxTest=64,Replay="3951,20261129")]
    public bool Pair_and_separate_coefficients_preserve_the_same_positive_storage(FsCheck.PositiveInt first,FsCheck.PositiveInt second)
    {
        // Dyadic coefficients avoid a formatting/rounding oracle that merely
        // repeats the polynomial. Compare independent public spellings instead.
        var tc1=(first.Get%64)/1024.0;var tc2=(second.Get%64)/1048576.0;
        foreach(var prefix in new[]{"L1 b 0 10m TEMP=37 ","C1 b 0 10n TEMP=37 "})
        {
            var pair=Prepare(prefix+FormattableString.Invariant($"TC={tc1:R},{tc2:R}"));
            var separate=Prepare(prefix+FormattableString.Invariant($"TC1={tc1:R} TC2={tc2:R}"));
            if(!pair.Success||!separate.Success)return false;
            var a=pair.Operations[0].Requests[0].Circuit.Elements;
            var b=separate.Operations[0].Requests[0].Circuit.Elements;
            if(!a.SequenceEqual(b))return false;
        }
        return true;
    }
    [Theory]
    [InlineData("TC=.01,")]
    [InlineData("TC=.01,.002,.003")]
    [InlineData("TC=.01,.002 TC1=.04")]
    [InlineData("TC2=.04 TC=.01,.002")]
    [InlineData("TC=.01,.002 tc=.03,.004")]
    public void Malformed_or_duplicate_pairs_refuse_atomically(string tail)
    {
        foreach(var prefix in new[]{"L1 b 0 10m ","C1 b 0 10n "})
        {
            var plan=Prepare(prefix+tail);
            Assert.False(plan.Success);Assert.Empty(plan.Operations);
        }
    }
}