using Simulator.Client;
using Simulator.Frontend;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;
/// <summary>Checks parallel-network equivalence without duplicating expansion internals.</summary>
public sealed class SubcircuitMultiplicityTests
{
    private static RequestedAnalysisPlan Prepare(string call,string body,string header="a b")=>
        RequestedAnalysis.Prepare(DeckParser.Parse($"Multiplicity\nV1 in 0 1\nX1 in 0 cell {call}\n.subckt cell {header}\n{body}\n.ends\n.op\n.end\n",collectDeclarations:true));
    [Fact] public void Implicit_M_is_parallel_conductance_not_an_unknown_formal_override()
    {
        var plan=Prepare("M=5","R1 a b .5");var request=Assert.Single(Assert.Single(plan.Operations).Requests);
        Assert.Equal(.1,Assert.Single(request.Circuit.Elements.OfType<Resistor>()).Ohms,12);
    }
    [Fact] public void Nested_factors_compose_and_siblings_do_not_share_a_multiplier()
    {
        var deck="Nested copies\nV1 in 0 1\nX1 in 0 outer M=2\nX3 in 0 leaf M=5\n.subckt outer a b\nX2 a b leaf M=3\n.ends\n.subckt leaf a b\nR1 a b 6k\n.ends\n.op\n.end\n";
        var request=Assert.Single(Assert.Single(RequestedAnalysis.Prepare(DeckParser.Parse(deck,collectDeclarations:true)).Operations).Requests);
        Assert.Equal(new[]{1000.0,1200.0},request.Circuit.Elements.OfType<Resistor>().Select(x=>x.Ohms).Order().ToArray());
    }
    [Fact] public void Declared_formal_M_keeps_ordinary_parameter_semantics()
    {
        var plan=Prepare("M=5","R1 a b {1k*M}","a b params: M=1");
        Assert.Equal(5000,Assert.Single(Assert.Single(Assert.Single(plan.Operations).Requests).Circuit.Elements.OfType<Resistor>()).Ohms);
    }
    [Fact] public void Capacitive_charge_and_inductive_flux_follow_parallel_equivalence()
    {
        var plan=Prepare("M=4","R1 a b 4k\nC1 a b 2u\nL1 a b 8m IC=2m");
        var elements=Assert.Single(Assert.Single(plan.Operations).Requests).Circuit.Elements;
        Assert.Equal(1000,Assert.Single(elements.OfType<Resistor>()).Ohms);
        Assert.Equal(8e-6,Assert.Single(elements.OfType<Capacitor>()).Farads,12);
        Assert.Equal(.002,Assert.Single(elements.OfType<Inductor>()).Henries,12);
    }
    [Theory]
    [InlineData("0")][InlineData("-2")][InlineData("1e999")][InlineData("{missing}")]
    public void Invalid_factors_refuse_the_whole_plan(string factor)=>Assert.Empty(Prepare("M="+factor,"R1 a b 1k").Operations);
    [Theory]
    [InlineData("I1 b a 1m")]
    [InlineData("G1 a b a b 1m")]
    [InlineData("B1 a b I={v(a)}")]
    [InlineData("D1 a b diode\n.model diode d")]
    public void Unqualified_multiplied_families_refuse_instead_of_leaving_unscaled_devices(string body)=>
        Assert.Contains(Prepare("M=3",body).Diagnostics,d=>d.Code=="unsupported_multiplied_subcircuit");
    [FsCheck.Xunit.Property(MaxTest=64,Replay="8105,2026113023")]
    public bool Integer_parallel_copies_preserve_total_passive_admittance(int input)
    {
        var factor=2+(uint)input%31;var p=Prepare("M="+factor,"R1 a b 31k\nC1 a b 1u\nL1 a b 31m");
        if(p.Operations.Length!=1)return false;
        var e=p.Operations[0].Requests[0].Circuit.Elements;
        return Math.Abs(1/Assert.Single(e.OfType<Resistor>()).Ohms-factor/31000.0)<1e-15&&
            Math.Abs(Assert.Single(e.OfType<Capacitor>()).Farads-factor*1e-6)<1e-15&&
            Math.Abs(Assert.Single(e.OfType<Inductor>()).Henries-.031/factor)<1e-15;
    }
    [Fact] public void Authored_total_inductor_IC_is_not_multiplied_a_second_time()
    {
        var deck="Total IC\nR0 a 0 1\nX1 a 0 cell M=4\n.subckt cell a b\nL1 a b 8m IC=2m\n.ends\n.tran 1u 10u uic\n.end\n";
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(deck,collectDeclarations:true));
        Assert.Equal(.002,Assert.Single(Assert.Single(plan.Operations).InductorInitialCurrents).Value,12);
    }
    [Theory]
    [InlineData("R1 a b 1k M=2")]
    [InlineData("C1 a b 1u M=2")]
    [InlineData("L1 a b 1m M=2")]
    [InlineData("L1 a b 1m\nL2 a b 2m\nK1 L1 L2 .5")]
    public void Unqualified_local_multiplier_and_coupling_composition_refuses(string body)=>
        Assert.Contains(Prepare("M=3",body).Diagnostics,d=>d.Code=="unsupported_multiplied_subcircuit");
    [Fact] public void Duplicate_implicit_factor_is_not_silently_last_wins()=>
        Assert.Contains(Prepare("M=2 m=3","R1 a b 1k").Diagnostics,d=>d.Code=="duplicate_subcircuit_multiplier");
    [Fact] public void Body_scalar_M_collision_is_explicit()=>
        Assert.Contains(Prepare("M=2",".param m=3\nR1 a b {m}").Diagnostics,d=>d.Code=="ambiguous_subcircuit_multiplier");
    [Fact] public void Nested_product_overflow_refuses_the_whole_plan()
    {
        var deck="Overflow\nV1 in 0 1\nX1 in 0 outer M=1e200\n.subckt outer a b\nX2 a b inner M=1e200\n.ends\n.subckt inner a b\nR1 a b 1k\n.ends\n.op\n.end\n";
        var p=RequestedAnalysis.Prepare(DeckParser.Parse(deck,collectDeclarations:true));
        Assert.Empty(p.Operations);Assert.Contains(p.Diagnostics,d=>d.Code=="invalid_subcircuit_multiplier");
    }    [Fact] public void Finite_scaled_resistance_with_overflowing_conductance_refuses_atomically()
    {
        var p=Prepare("M=1e110","R1 a b 1e-200");
        Assert.Empty(p.Operations);Assert.Contains(p.Diagnostics,d=>d.Code=="invalid_subcircuit_scaled_law");
    }}
