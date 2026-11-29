using System.Text.Json;
using Simulator.Client;
using Simulator.Syntax;
using Xunit;

namespace Simulator.Frontend.Tests;

/// <summary>Voltage and current option dimensions must survive generated-tree preparation.</summary>
public sealed class TransientVntolTests
{
    [Theory]
    [InlineData(".opt vntol=10n", 1e-8, null)]
    [InlineData(".options noacct abstol=10n vntol=10n", 1e-8, 1e-8)]
    [InlineData(".param volts=2n\n.option vntol={volts} method=trap", 2e-9, null)]
    public void PreservesVoltageUnitsAndCurrentCompanions(string options, double volts, double? amps)
    {
        var plan = Prepare(options);
        Assert.True(plan.Success, string.Join(",", plan.Diagnostics.Select(d => d.Code)));
        var request = Assert.Single(Assert.Single(plan.Operations).Requests);
        var transient = Assert.IsType<TransientConfigured>(request.Analysis);
        Assert.Equal(amps, transient.Options.CurrentAbsoluteTolerance);
        using var wire = JsonDocument.Parse(JsonSerializer.Serialize(request, WireFormat.Options));
        Assert.Equal(volts, wire.RootElement.GetProperty("analysis").GetProperty("options")
            .GetProperty("voltage_absolute_tolerance").GetDouble());
    }

    [Theory]
    [InlineData(".opt vntol=0", "invalid_transient_vntol")]
    [InlineData(".opt vntol=-1n", "invalid_transient_vntol")]
    [InlineData(".opt vntol=missing", "invalid_transient_vntol")]
    [InlineData(".opt vntol=1n vntol=2n", "unsupported_physical_directive")]
    [InlineData(".opt vntol=1n\n.opt vntol=2n", "ambiguous_transient_vntol")]
    [InlineData(".opt vntol=1n unknown=1", "unsupported_physical_directive")]
    [InlineData(".opt vntol=1n\n.op", "unsupported_mixed_vntol_analyses")]
    public void RefusesInvalidOrUnimplementedWholeCardScopes(string options, string code)
    {
        var plan = Prepare(options);
        Assert.Empty(plan.Operations);
        var diagnostic = Assert.Single(plan.Diagnostics);
        Assert.Equal(code, diagnostic.Code);
        Assert.NotNull(diagnostic.Range);
    }

    [FsCheck.Xunit.Property(MaxTest = 64, Replay = "3841,20261129")]
    public void PositivePicovoltBoundsRemainDistinctFromAmpereBounds(FsCheck.PositiveInt magnitude)
    {
        var plan = Prepare($".options vntol={magnitude.Get}p abstol=3u");
        Assert.True(plan.Success, string.Join(",", plan.Diagnostics.Select(d => d.Code)));
        var options = Assert.IsType<TransientConfigured>(Assert.Single(Assert.Single(plan.Operations).Requests).Analysis).Options;
        Assert.Equal(magnitude.Get * 1e-12, options.VoltageAbsoluteTolerance);
        Assert.Equal(3e-6, options.CurrentAbsoluteTolerance);
    }

    [Fact]
    public void UnusedSubcircuitOptionsCannotBecomeGlobalTransientSettings()
    {
        var plan = Prepare(".subckt unused x y\n.options vntol=1n\nRlocal x y 1k\n.ends unused");
        Assert.Empty(plan.Operations);
        Assert.Equal("unsupported_physical_directive", Assert.Single(plan.Diagnostics).Code);
    }

    [Fact]
    public void OperatingPointOnlyDoesNotAdmitATransientVoltageOption()
    {
        var plan = RequestedAnalysis.Prepare(DeckParser.Parse(
            "OP scope\nV1 a 0 1\nR1 a 0 1k\n.options vntol=1n\n.op\n.end\n", collectDeclarations: true));
        Assert.Empty(plan.Operations);
        Assert.Equal("unsupported_physical_directive", Assert.Single(plan.Diagnostics).Code);
    }

    private static RequestedAnalysisPlan Prepare(string options) => RequestedAnalysis.Prepare(
        DeckParser.Parse($"Voltage tolerance\nV1 a 0 1\nR1 a b 1k\nC1 b 0 1n\n{options}\n.tran 1n 100n\n.end\n",
            collectDeclarations: true));
}
