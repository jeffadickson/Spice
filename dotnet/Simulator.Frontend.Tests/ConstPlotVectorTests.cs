using System.Globalization;
using System.Numerics;
using System.Text.Json;
using Simulator.Client;
using Simulator.Frontend;
using Simulator.Syntax;
using Xunit;

namespace Simulator.Frontend.Tests;

/// <summary>Pre-analysis reporting vectors are const-plot data, never physical dispatch inputs.</summary>
public sealed class ConstPlotVectorTests
{
    private static string Deck(string prefix,string tail="") =>
        "const vectors\nV1 out 0 dc 1 ac 1\nR1 out 0 100\n.control\n"+prefix+
        "\nnoise v(out) V1 lin 2 1 10\n"+tail+"\n.endc\n.end";

    [Fact]
    public void Compose_and_derived_vector_prefix_prepare_without_changing_physical_requests()
    {
        var text=Deck("compose wanted values 2 4\nlet doubled = wanted * 2",
            "setplot noise2\nsetplot noise1\nlet error = vecmax(abs(onoise_spectrum / doubled - 1))\nif error > 1e-12\nquit 1\nelse\nquit 0\nend");
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(text,collectDeclarations:true));
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        var request=Assert.Single(Assert.Single(plan.Operations).Requests);
        var baseline=RequestedAnalysis.Prepare(DeckParser.Parse(Deck(""),collectDeclarations:true));
        Assert.True(baseline.Success);
        var original=Assert.Single(Assert.Single(baseline.Operations).Requests);
        Assert.Equal(JsonSerializer.Serialize(original.Circuit,WireFormat.Options),JsonSerializer.Serialize(request.Circuit,WireFormat.Options));
        Assert.Equal(Assert.IsType<Noise>(original.Analysis).FrequenciesHz,Assert.IsType<Noise>(request.Analysis).FrequenciesHz);
        Assert.Equal("ordered_direct_commands",plan.ControlProfile);
    }

    [FsCheck.Xunit.Property(MaxTest=32,Replay="7139,2026120301")]
    public void Const_vectors_survive_both_plot_publications_and_selection(FsCheck.PositiveInt first,FsCheck.PositiveInt second)
    {
        var a=1+first.Get%1000;var b=1+second.Get%1000;
        var text=Deck("compose wanted values "+a.ToString(CultureInfo.InvariantCulture)+" "+b.ToString(CultureInfo.InvariantCulture)+
            "\nlet doubled = wanted * 2","setplot noise2\nsetplot noise1\nlet error = vecmax(abs(onoise_spectrum / doubled - 1))\nif error > 1e-12\nquit 1\nelse\nquit 0\nend");
        var syntax=DeckParser.Parse(text,collectDeclarations:true);
        var plan=RequestedAnalysis.Prepare(syntax);
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        var commands=syntax.Declarations!.ControlBlocks.Single().Commands;
        var offset=commands.Single(c=>c.Kind=="analysis").Range.Start;
        var input=new Complex[]{2*a,2*b};
        ControlPlot[] pair=[new("noise",new Dictionary<string,Complex[]>{{"onoise_spectrum",input}}),
            new("noise",new Dictionary<string,Complex[]>{{"onoise_total",[3]}})];
        var report=ControlVectorExecution.ExecutePlotBundles(commands,new Dictionary<int,IReadOnlyList<ControlPlot>>{{offset,pair}});
        Assert.Empty(report.Diagnostics);Assert.Equal(0,report.ExitCode);
        Assert.Equal(0,Assert.Single(report.Locals["error"]).Real);
        Assert.Equal(new Complex[]{2*a,2*b},input);
    }

    [Theory]
    [InlineData("compose wanted values 1 missing")]
    [InlineData("compose frequency values 1 2")]
    [InlineData("let wanted = 1 / 0")]
    [InlineData("setplot unknown")]
    public void Invalid_prefix_refuses_atomically(string prefix)
    {
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(Deck(prefix),collectDeclarations:true));
        Assert.False(plan.Success);Assert.Empty(plan.Operations);
    }

    [Fact]
    public void Reporting_vector_cannot_supply_a_physical_frequency_argument()
    {
        var text=Deck("compose wanted values 1 10").Replace("lin 2 1 10","lin 2 1 wanted");
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(text,collectDeclarations:true));
        Assert.False(plan.Success);Assert.Empty(plan.Operations);
    }

    [Fact]
    public void Compose_prefix_retains_existing_vector_length_limit()
    {
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(
            Deck("compose wanted values "+string.Join(' ',Enumerable.Repeat("1",4097))),collectDeclarations:true));
        Assert.False(plan.Success);Assert.Empty(plan.Operations);
    }
}
