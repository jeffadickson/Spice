using Simulator.Client;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;

/// <summary>Process defaults cannot bypass the unqualified Meyer trapezoidal boundary.</summary>
public sealed class Mos1TrapezoidalDispatchTests
{
    [Theory]
    [InlineData(".opt method=trap")]
    [InlineData(".options timeint method=trap")]
    public void IntrinsicChargeKeepsItsExplicitUnqualifiedTrapezoidalRefusal(string option)
    {
        var text=$"Meyer trap\nVd d 0 .5\nVg g 0 PWL(0 1.2 10n 1.3)\nM1 d g 0 0 mm L=2u W=6u\n.model mm NMOS(LEVEL=1 TOX=10n NSUB=1e16 UO=850)\n{option}\n.tran .1n 10n 0 .1n\n.end\n";
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(text,collectDeclarations:true));
        Assert.False(plan.Success);
        Assert.Empty(plan.Operations);
        Assert.Contains(plan.Diagnostics,d=>d.Code=="unsupported_trapezoidal_device");
    }
}
