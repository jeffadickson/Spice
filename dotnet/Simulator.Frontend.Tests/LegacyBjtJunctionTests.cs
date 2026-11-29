using Simulator.Client;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;

/// <summary>Berkeley junction aliases must retain physical charge parameters and reject collisions.</summary>
public sealed class LegacyBjtJunctionTests
{
    private static RequestedAnalysisPlan Prepare(string terms,string options="") => RequestedAnalysis.Prepare(
        DeckParser.Parse("junction aliases\nV1 c 0 1\nV2 b 0 0.5\nQ1 c b 0 q\n.model q npn(CJE=2p CJC=3p "+terms+")\n"+options+"\n.op\n.end\n",collectDeclarations:true));

    [Theory]
    [InlineData("PE=0.8 ME=0.4 PC=0.85 MC=0.2")]
    [InlineData("pe=0.8 me=0.4 pc=0.85 mc=0.2")]
    public void Junction_aliases_reach_the_charge_models(string terms)
    {
        var plan=Prepare(terms);
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        var storage=plan.CircuitPreparation!.Request!.Circuit.Elements.OfType<JunctionStorage>().ToArray();
        Assert.Contains(storage,s=>s.Model.JunctionFarads==2e-12&&s.Model.JunctionVolts==0.8&&s.Model.Grading==0.4);
        Assert.Contains(storage,s=>s.Model.JunctionFarads==3e-12&&s.Model.JunctionVolts==0.85&&s.Model.Grading==0.2);
    }

    [Theory]
    [InlineData("PE=0.8 VJE=0.9")]
    [InlineData("ME=0.4 MJE=0.3")]
    [InlineData("PC=0.8 VJC=0.9")]
    [InlineData("MC=0.4 MJC=0.3")]
    [InlineData("PE=-1")]
    [InlineData("ME=1")]
    [InlineData("PC=0")]
    [InlineData("MC=-0.1")]
    public void Duplicate_or_nonphysical_junction_parameters_refuse_atomically(string terms)
    {
        var plan=Prepare(terms);
        Assert.False(plan.Success);Assert.Empty(plan.Operations);
    }

    [Theory]
    [InlineData(".opt list node lvlcod=2 noacct",true)]
    [InlineData(".options LVLCOD=0",true)]
    [InlineData(".options lvlcod=1",true)]
    [InlineData(".options lvlcod=-1",false)]
    [InlineData(".options lvlcod=3",false)]
    [InlineData(".options lvlcod={2}",false)]
    [InlineData(".options lvlcod=2 gmin=1e-8",false)]
    public void Listing_options_cannot_hide_physical_companions(string options,bool accepted)
    {
        var plan=Prepare("",options);
        Assert.Equal(accepted,plan.Success);
        if(accepted)Assert.Contains(plan.Observations,o=>o.Reason=="reporting_options_not_selected");
        else Assert.Empty(plan.Operations);
    }
    [FsCheck.Xunit.Property(MaxTest=64,Replay="3841,20261129")]
    public bool Alias_values_match_canonical_parameters(FsCheck.NonNegativeInt input)
    {
        var n=input.Get%100;
        var voltage=(0.5+n*0.01).ToString("R",System.Globalization.CultureInfo.InvariantCulture);
        var grading=(n*0.009).ToString("R",System.Globalization.CultureInfo.InvariantCulture);
        var alias=Prepare($"PE={voltage} PC={voltage} ME={grading} MC={grading}");
        var canonical=Prepare($"VJE={voltage} VJC={voltage} MJE={grading} MJC={grading}");
        return alias.Success&&canonical.Success&&alias.CircuitPreparation!.Request!.Circuit.Elements
            .SequenceEqual(canonical.CircuitPreparation!.Request!.Circuit.Elements);
    }
}
