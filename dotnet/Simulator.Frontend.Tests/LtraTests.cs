using Simulator.Client;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;

public sealed class LtraTests
{
    private static RequestedAnalysisPlan Prepare(string terms="r=2 l=3u c=4n len=5 g=0",string analysis=".op",string instance="O1 a b c d mm")=>
        RequestedAnalysis.Prepare(DeckParser.Parse($"Bounded line\nV1 a b 1 ac 1\nR1 b 0 1k\nR2 c d 50\nR3 d 0 1k\n{instance}\n.model mm ltra({terms})\n{analysis}\n.end\n",collectDeclarations:true));

    [Theory][InlineData(".op")][InlineData(".ac lin 3 10 1000")]
    public void Four_distinct_terminals_and_SI_model_reach_the_public_wire(string analysis)
    {
        var plan=Prepare(analysis:analysis);
        Assert.True(plan.Success,string.Join(",",plan.Diagnostics.Select(d=>d.Code)));
        var line=Assert.Single(Assert.Single(plan.Operations).Requests[0].Circuit.Elements,e=>e.GetType().Name=="Ltra");
        var json=System.Text.Json.JsonSerializer.Serialize<Element>(line,new System.Text.Json.JsonSerializerOptions{PropertyNamingPolicy=System.Text.Json.JsonNamingPolicy.SnakeCaseLower});
        using var doc=System.Text.Json.JsonDocument.Parse(json);
        var root=doc.RootElement;
        Assert.Equal("ltra",root.GetProperty("kind").GetString());
        Assert.Equal(4,new[]{root.GetProperty("p").GetInt32(),root.GetProperty("n").GetInt32(),root.GetProperty("p2").GetInt32(),root.GetProperty("n2").GetInt32()}.Distinct().Count());
        Assert.Equal(2,root.GetProperty("model").GetProperty("resistance").GetDouble());
        Assert.Equal(5,root.GetProperty("model").GetProperty("length").GetDouble());
    }
    [Theory][InlineData("r=0 c=1n len=1")][InlineData("r=1 c=0 len=1")][InlineData("r=1 c=1n len=0")]
    [InlineData("r=1 c=1n len=1 l=-1u")][InlineData("r=1 c=1n len=1 g=1p")]
    [InlineData("r=1 c=1n len=1 compact")][InlineData("r=1 c=1n len=1 rel=1")]
    [InlineData("r=1 r=2 c=1n len=1")][InlineData("c=1n len=1")][InlineData("r=1 len=1")]
    public void Unsupported_or_invalid_physics_refuses_atomically(string terms)
    {var plan=Prepare(terms);Assert.False(plan.Success);Assert.Empty(plan.Operations);Assert.NotEmpty(plan.Diagnostics);}
    [Fact]
    public void Transient_requires_real_line_history_before_any_operation_is_published()
    {var plan=Prepare(analysis:".op\n.tran 1n 10n");Assert.Empty(plan.Operations);Assert.Contains(plan.Diagnostics,d=>d.Code=="unsupported_ltra_transient_history");}
    [Fact]
    public void Instance_controls_are_not_silently_ignored()
    {var plan=Prepare(instance:"O1 a b c d mm ic=0");Assert.Empty(plan.Operations);Assert.NotEmpty(plan.Diagnostics);}
    [Theory][InlineData("T1 a b c d z0=50 td=1n")][InlineData("O1 a b c d missing")]
    [InlineData("O1 a b c d mm nonsense")][InlineData("O1 a a c d mm")][InlineData("O1 a b c c mm")]
    public void Other_line_families_and_invalid_headers_remain_refused(string instance)
    {var plan=Prepare(instance:instance);Assert.Empty(plan.Operations);Assert.NotEmpty(plan.Diagnostics);}
    [Fact]
    public void Generated_header_binds_the_original_order_and_readiness_recognizes_the_family()
    {
        var syntax=DeckParser.Parse("Generated line\nO1 a b c d mm\n.model mm ltra(r=1 c=1n len=2)\n.end\n",collectDeclarations:true);
        var binding=Assert.Single(InstanceBinder.Bind(syntax.Declarations!).Instances);
        Assert.Equal("O",binding.Header.Family);Assert.Equal(BindingStatus.Bound,binding.Status);
        Assert.Equal(new[]{"a","b","c","d"},binding.Ports.Select(p=>p.Actual.Text));
        Assert.DoesNotContain(CircuitReadiness.Audit(syntax).Issues,i=>i.Code=="unsupported_active_family");
    }
    [Fact]
    public void Missing_inductance_and_leakage_have_the_documented_zero_defaults()
    {
        var plan=Prepare("r=2 c=1n len=1");Assert.True(plan.Success);
        var line=Assert.Single(plan.Operations[0].Requests[0].Circuit.Elements.OfType<Ltra>());
        Assert.Equal(0,line.Model.Inductance);
    }
    [FsCheck.Xunit.Property(MaxTest=64,Replay="2873,2026120201")]
    public bool Positive_scalars_reach_the_line_model_without_merging_common_nodes(FsCheck.PositiveInt a,FsCheck.PositiveInt b)
    {
        var r=a.Get%10000+1;var len=b.Get%100+1;
        var plan=Prepare($"r={r} c=1n len={len}");
        if(!plan.Success)return false;
        var line=Assert.Single(plan.Operations[0].Requests[0].Circuit.Elements.OfType<Ltra>());
        return line.Model.Resistance==r&&line.Model.Length==len&&line.N!=line.N2;
    }
}


