using Simulator.Client;
using Simulator.RequestedQualification;
using Simulator.Syntax;
using Xunit;

namespace Simulator.Frontend.Tests;

/// <summary>Namespaced methods must reach the integrator without hiding companion options.</summary>
public sealed class TimeintMethodTests
{
    [Theory]
    [InlineData("trap")]
    [InlineData("TRAP")]
    [InlineData("trapezoidal")]
    [InlineData("7")]
    public void DispatchesTrapezoidalAndPreservesTheOtherNumericalSettings(string method)
    {
        var plan = Prepare($".options timeint method={method} reltol=2e-5 abstol=3n delmax=0.2n conststep=1");
        Assert.True(plan.Success, string.Join(',', plan.Diagnostics.Select(d => d.Code)));
        var options = Assert.IsType<TransientConfigured>(Assert.Single(Assert.Single(plan.Operations).Requests).Analysis).Options;
        Assert.Equal("trapezoidal", options.Method);
        Assert.Equal(2e-5, options.RelativeTolerance);
        Assert.InRange(Math.Abs(options.CurrentAbsoluteTolerance!.Value - 3e-9), 0, 1e-23);
        Assert.InRange(Math.Abs(options.MaxStepS - 2e-10), 0, 1e-25);
        Assert.Null(options.Adaptive);
    }

    [Theory]
    [InlineData(".options timeint method=trap method=trap")]
    [InlineData(".options timeint method=trap\n.options timeint method=7")]
    [InlineData(".options timeint method=trap\n.opt method=trap")]
    [InlineData(".options timeint method=trap reltol=0")]
    [InlineData(".options timeint method=trap unknown=1")]
    [InlineData(".options timeint method=trap erroption=1")]
    [InlineData(".options timeint method=gear")]
    [InlineData(".options timeint method=8")]
    [InlineData(".options timeint method={7}")]
    [InlineData(".options timeint method=trap\n.op")]
    [InlineData(".subckt unused a b\n.options timeint method=trap\nR2 a b 1k\n.ends")]
    public void RejectsUnqualifiedOrAmbiguousPolicyWithoutPublishingOperations(string card)
    {
        var plan = Prepare(card);
        Assert.False(plan.Success);
        Assert.Empty(plan.Operations);
        Assert.NotEmpty(plan.Diagnostics);
    }

    [FsCheck.Xunit.Property(MaxTest = 64, Replay = "3841,2026112933")]
    public void MethodSelectionCannotLoseAnEvaluatedStepCeiling(FsCheck.PositiveInt input)
    {
        // Keep the independent work-budget contract admitted while varying
        // the ceiling; this property tests units/dispatch, not budget removal.
        var picoseconds = 100 + (input.Get % 100);
        var plan = Prepare($".param ceiling={picoseconds}p\n.options timeint method=7 delmax={{ceiling}} conststep=1");
        Assert.True(plan.Success, string.Join(',', plan.Diagnostics.Select(d => d.Code)));
        var options = Assert.IsType<TransientConfigured>(plan.Operations[0].Requests[0].Analysis).Options;
        Assert.Equal("trapezoidal", options.Method);
        Assert.InRange(Math.Abs(options.MaxStepS - picoseconds * 1e-12), 0, 1e-25);
    }

    [Theory]
    [InlineData("lu")]
    [InlineData("faer")]
    public void DcOnlyRetainsTheSelectedBackendAndReportsInactiveTransientMethod(string backend)
    {
        const string text = "Inactive method\n.options linsol type=klu\n.options timeint method=trap\n" +
            "V1 a 0 1\nR1 a b 1\nR2 b 0 1\n.dc V1 1 5 1\n.end\n";
        var syntax = DeckParser.Parse(text, collectDeclarations: true);
        var plan = RequestedAnalysis.Prepare(syntax, backend: backend);
        Assert.True(plan.Success, string.Join(',', plan.Diagnostics.Select(d => d.Code)));
        Assert.Equal(5, Assert.Single(plan.Operations).Requests.Length);
        Assert.All(plan.Operations[0].Requests, request => Assert.Equal(backend, request.Backend));
        Assert.Contains(plan.Observations, o => o.Reason == "transient_method_inactive_without_transient_analysis");
        Assert.Contains(plan.Observations, o => o.Reason == "deck_klu_preference_overridden_by_selected_" + backend);
        // Qualification reports are a consumer too: generic reporting labels
        // must not hide a backend override from readers of the evidence JSON.
        var projection = OriginalProjection.Create(text, syntax, plan.Operations[0], plan);
        Assert.Contains(projection.Omissions, o => o.Reason == "deck_klu_preference_overridden_by_selected_" + backend);
        Assert.Contains(projection.Omissions, o => o.Reason == "transient_method_inactive_without_transient_analysis");
        Assert.Contains("V1 a 0 1", projection.Text);
        Assert.Contains(".dc V1 1 5 1", projection.Text);
    }

    [Theory]
    [InlineData(".options linsol type=unknown")]
    [InlineData(".options linsol type=klu unknown=1")]
    [InlineData(".options linsol type=klu\n.options linsol type=klu")]
    [InlineData(".subckt unused a b\n.options linsol type=klu\nRlocal a b 1\n.ends unused")]
    [InlineData(".options timeint method=gear")]
    [InlineData(".options timeint method=trap reltol=1e-3")]
    public void DcOnlyDoesNotDiscardUnqualifiedDormantOrBackendOptions(string card)
    {
        var plan = RequestedAnalysis.Prepare(DeckParser.Parse(
            "DC policy\n" + card + "\nV1 a 0 1\nR1 a 0 1k\n.dc V1 1 2 1\n.end\n", collectDeclarations: true));
        Assert.False(plan.Success);
        Assert.Empty(plan.Operations);
    }

    private static RequestedAnalysisPlan Prepare(string card) => RequestedAnalysis.Prepare(DeckParser.Parse(
        "Namespaced method\nV1 a 0 PULSE(0 1 0 1n 1n 10n 25n)\nR1 a b 1k\nC1 b 0 1n\n" +
        card + "\n.tran 1n 50n\n.end\n", collectDeclarations: true));
}
