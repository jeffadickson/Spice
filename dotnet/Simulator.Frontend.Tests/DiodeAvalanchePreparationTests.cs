using System.Text.Json;
using Simulator.Client;
using Simulator.Syntax;
using Xunit;

namespace Simulator.Frontend.Tests;

/// <summary>ngspice calibration merges saturation currents, then scales avalanche separately.</summary>
public sealed class DiodeAvalanchePreparationTests
{
    [Fact]
    public void Equal_emission_sidewall_current_merges_but_charge_stays_distinct()
    {
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(DiodeSidewallTests.Deck("BV=15 NBV=.3"),collectDeclarations:true));
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        var main=Assert.Single(plan.CircuitPreparation!.Request!.Circuit.Elements.OfType<SpiceDiode>());
        Assert.InRange(main.Model.SaturationAmps,Math.BitDecrement(1.5e-15),Math.BitIncrement(1.5e-15));
        Assert.Single(plan.CircuitPreparation.Request.Circuit.Elements.OfType<JunctionStorage>());
        var model=JsonSerializer.SerializeToElement(main.Model,WireFormat.Options);
        var breakdown=model.GetProperty("breakdown");
        var knee=breakdown.GetProperty("knee_volts").GetDouble();
        var thermal=breakdown.GetProperty("thermal_volts").GetDouble();
        Assert.InRange(knee,14.7,15);
        Assert.InRange(breakdown.GetProperty("current_scale").GetDouble(),.66666666666666,.66666666666667);
        // Current ngspice calibrates with total IS; omitted NS avalanches bottom only.
        Assert.InRange(main.Model.SaturationAmps*Math.Exp((15-knee)/thermal),.001-2e-12,.001+2e-12);
        Assert.DoesNotContain(plan.Observations,o=>o.Reason=="diode_nbv_inactive_without_bv");
    }

    [Fact]
    public void Omitted_breakdown_emission_inherits_the_forward_emission()
    {
        var deck="Emission\nV1 a 0 0\nD1 a 0 dm\n.model dm D(N=2 BV=15)\n.dc V1 -16 0 1\n.end\n";
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(deck,collectDeclarations:true));
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        var diode=Assert.Single(plan.CircuitPreparation!.Request!.Circuit.Elements.OfType<SpiceDiode>());
        Assert.Equal(diode.Model.ThermalVolts,diode.Model.Breakdown!.ThermalVolts);
    }
    [Theory]
    [InlineData("BV=-1")][InlineData("BV=15 NBV=0")][InlineData("BV=15 IBV=0")]
    [InlineData("BV=15 NS=1.1")][InlineData("BV=15 TT=1n")]
    [InlineData("BV=15 IBV=1e-20")][InlineData("BV=1e-6")][InlineData("IBV=1m")]
    public void Unsupported_or_unrepresentable_profiles_refuse_the_complete_request(string profile)
    {
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(DiodeSidewallTests.Deck(profile),collectDeclarations:true));
        Assert.False(plan.Success);Assert.Empty(plan.Operations);
    }
}
