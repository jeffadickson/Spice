using Simulator.Frontend;
using Simulator.Syntax;
using Simulator.Client;
using Xunit;
namespace Simulator.Frontend.Tests;
public sealed class ModelBinningTests
{
    private static DeckSyntax Parse(string width,string extra="",string bounds="lmin=1u lmax=10u wmin=4.5u wmax=5.5u")=>DeckParser.Parse($"Binning\n.param ww={width}\nI1 0 d 5u\nM1 d d 0 0 mm l=5u w={{ww}} {extra}\n.model mm.1 nmos(level=54 version=4.8 vth0=.7 {bounds})\n.op\n.end\n",collectDeclarations:true);
    [Theory]
    [InlineData("5u",true)]
    [InlineData("5.5u",true)]
    [InlineData("5.5005u",true)]
    [InlineData("5.502u",false)]
    public void Deferred_geometry_uses_evaluated_SI_width_and_native_endpoint_nearness(string width,bool matches)
    {
        var deck=Parse(width);var catalog=deck.Declarations!;
        var call=Assert.Single(InstanceBinder.Bind(catalog).Instances);
        Assert.Equal("model_geometry_required",call.Code);
        var bound=InstanceBinder.ResolveGeometry(catalog,call,ParameterEvaluator.Evaluate(catalog));
        Assert.Equal(matches?BindingStatus.Bound:BindingStatus.Missing,bound.Status);
        Assert.Equal(matches?"mm.1":null,bound.Target?.Name);
        Assert.Equal("model_geometry_required",call.Code); // immutable lexical result
    }
    [Fact] public void Overlap_and_malformed_windows_do_not_publish_a_selected_model()
    {
        var deck=DeckParser.Parse("Overlap\nM1 d d 0 0 mm l=5u w=5u\n.model mm.1 nmos(level=54 version=4.8 lmin=1u lmax=10u wmin=4u wmax=6u)\n.model mm.2 nmos(level=54 version=4.8 lmin=1u lmax=10u wmin=4u wmax=6u)\n.end\n",collectDeclarations:true);
        var c=deck.Declarations!;var call=Assert.Single(InstanceBinder.Bind(c).Instances);
        var result=InstanceBinder.ResolveGeometry(c,call,ParameterEvaluator.Evaluate(c));Assert.Equal(BindingStatus.Ambiguous,result.Status);Assert.Null(result.Target);
        var malformed=Parse("5u",bounds:"lmin=10u lmax=1u wmin=4u wmax=6u").Declarations!;
        result=InstanceBinder.ResolveGeometry(malformed,Assert.Single(InstanceBinder.Bind(malformed).Instances),ParameterEvaluator.Evaluate(malformed));Assert.Equal("invalid_model_bin",result.Code);Assert.Null(result.Target);
    }
    // The endpoint rule is strict at exactly one nanometre. Nano-scale windows
    // make that boundary representable without subtractive cancellation.
    [Theory]
    [InlineData("1n","lmin=1u lmax=10u wmin=2n wmax=3n",false)]
    [InlineData("2n","lmin=1u lmax=10u wmin=0 wmax=1n",false)]
    [InlineData("4.4995u","lmin=1u lmax=10u wmin=4.5u wmax=5.5u",true)]
    public void Endpoint_nearness_is_strict_and_applies_below_the_lower_bound(string width,string bounds,bool accepted)
    {
        var c=Parse(width,bounds:bounds).Declarations!;
        var result=InstanceBinder.ResolveGeometry(c,Assert.Single(InstanceBinder.Bind(c).Instances),ParameterEvaluator.Evaluate(c));
        Assert.Equal(accepted?BindingStatus.Bound:BindingStatus.Missing,result.Status);
    }
    [Fact] public void A_foreign_parameter_frame_cannot_choose_a_model()
    {
        var a=Parse("5u").Declarations!;var b=Parse("6u").Declarations!;
        var result=InstanceBinder.ResolveGeometry(a,Assert.Single(InstanceBinder.Bind(a).Instances),ParameterEvaluator.Evaluate(b));
        Assert.Equal(BindingStatus.Invalid,result.Status);Assert.Null(result.Target);
    }
    [Fact] public void Native_model_permission_does_not_request_simplification()
    {
        var text="Native policy\n.options allow_simplified_mos=1\nI1 0 d 5u\nM1 d d 0 0 mm l=5u w=5u\n.model mm nmos(level=54 version=4.8 vth0=.7)\n.op\n.end\n";
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(text,collectDeclarations:true));Assert.Single(plan.Operations);
        var request=Assert.Single(plan.Operations[0].Requests);Assert.Single(request.Circuit.Elements.OfType<Bsim482>());Assert.Empty(request.Circuit.Elements.OfType<Mos1Channel>());
        Assert.Contains(plan.Observations,o=>o.Reason=="native_model_selected_without_simplification");
    }
    [FsCheck.Xunit.Property(MaxTest=64,Replay="7095,2026113021")]
    public bool SI_and_micrometre_spellings_choose_the_same_unique_model(int generated)
    {
        var micrometres=4.6+((uint)generated%800)/1000.0;
        var invariant=System.Globalization.CultureInfo.InvariantCulture;
        string Resolve(string width){var c=Parse(width).Declarations!;return InstanceBinder.ResolveGeometry(c,Assert.Single(InstanceBinder.Bind(c).Instances),ParameterEvaluator.Evaluate(c)).Target?.Name??"missing";}
        return Resolve((micrometres*1e-6).ToString("R",invariant))=="mm.1"&&Resolve(micrometres.ToString("R",invariant)+"u")=="mm.1";
    }
    [Theory]
    [InlineData("0")][InlineData("-1u")][InlineData("{unknown}")][InlineData("1e999")]
    public void Invalid_geometry_never_yields_a_target(string width)
    {
        var c=Parse(width).Declarations!;var result=InstanceBinder.ResolveGeometry(c,Assert.Single(InstanceBinder.Bind(c).Instances),ParameterEvaluator.Evaluate(c));Assert.NotEqual(BindingStatus.Bound,result.Status);Assert.Null(result.Target);
    }
    [Fact] public void Nested_frame_override_selects_local_bins()
    {
        var text="Nested bins\n.subckt cell d params: ww=5u\nM1 d d 0 0 mm l=5u w={ww}\n.model mm.1 nmos(level=54 version=4.8 vth0=.7 lmin=1u lmax=10u wmin=4.5u wmax=5.5u)\n.model mm.2 nmos(level=54 version=4.8 vth0=.9 lmin=1u lmax=10u wmin=5.5u wmax=6.5u)\n.ends\nI1 0 d 6u\nX1 d cell ww=6u\n.op\n.end\n";
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(text,collectDeclarations:true));Assert.Single(plan.Operations);
        var device=Assert.Single(Assert.Single(plan.Operations[0].Requests).Circuit.Elements.OfType<Bsim482>());Assert.Equal(.9,device.Model.ModelParameters["vth0"]);Assert.Equal(6e-6,device.Model.InstanceParameters["w"],12);
    }
    [Theory]
    [InlineData("2")][InlineData("-1")][InlineData("1 foo=1")]
    public void Invalid_or_mixed_permission_does_not_hide_unknown_options(string option)
    {
        var text=$"Bad option\n.options allow_simplified_mos={option}\nV1 d 0 1\nR1 d 0 1k\n.op\n.end\n";
        Assert.Empty(RequestedAnalysis.Prepare(DeckParser.Parse(text,collectDeclarations:true)).Operations);
    }    [Fact] public void Duplicate_bin_identity_is_ambiguous_even_with_disjoint_windows()
    {
        var text="Duplicate bin\nM1 d d 0 0 mm l=5u w=5u\n.model mm.1 nmos(level=54 version=4.8 lmin=1u lmax=10u wmin=4u wmax=6u)\n.model mm.1 nmos(level=54 version=4.8 lmin=1u lmax=10u wmin=7u wmax=8u)\n.end\n";
        var c=DeckParser.Parse(text,collectDeclarations:true).Declarations!;
        var result=InstanceBinder.ResolveGeometry(c,Assert.Single(InstanceBinder.Bind(c).Instances),ParameterEvaluator.Evaluate(c));
        Assert.Equal(BindingStatus.Ambiguous,result.Status);Assert.Null(result.Target);
    }}
