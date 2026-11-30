using Simulator.Client;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;

/// <summary>Qualified Meyer trapezoidal execution must retain the requested method.</summary>
public sealed class Mos1TrapezoidalDispatchTests
{
    [Theory]
    [InlineData("")]
    [InlineData(".opt method=trap")]
    [InlineData(".options timeint method=trap")]
    public void IntrinsicChargeRetainsRequestedTrapezoidalMethod(string option)
    {
        var text=$"Meyer trap\nVd d 0 .5\nVg g 0 PWL(0 1.2 10n 1.3)\nM1 d g 0 0 mm L=2u W=6u\n.model mm NMOS(LEVEL=1 TOX=10n NSUB=1e16 UO=850)\n{option}\n.tran .1n 10n 0 .1n\n.end\n";
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(text,collectDeclarations:true));
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        var request=Assert.Single(Assert.Single(plan.Operations).Requests);
        var config=Assert.IsType<TransientConfigured>(request.Analysis).Options;
        Assert.Equal("trapezoidal",config.Method);
        Assert.NotNull(config.InitialNewton);
        Assert.True(Assert.Single(request.Circuit.Elements.OfType<Mos1Channel>()).Model.OxideFarads>0);
    }
    [Fact]
    public void NativeBsimTrapezoidalProfileRemainsExplicitlyRefused()
    {
        const string text="Native trap\nVd d 0 .5\nVg g 0 1.2\nM1 d g 0 0 mm L=.35u W=1u\n.model mm NMOS(LEVEL=49 VERSION=3.3.0 TOX=3.5n NCH=2.4e17 NSUB=5e16 VTH0=.15)\n.options method=trap\n.tran 1n 10n\n.end\n";
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(text,collectDeclarations:true));
        Assert.False(plan.Success);Assert.Empty(plan.Operations);
        Assert.Contains(plan.Diagnostics,d=>d.Code=="unsupported_trapezoidal_device");
    }
}
