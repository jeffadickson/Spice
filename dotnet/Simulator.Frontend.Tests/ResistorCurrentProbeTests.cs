using Simulator.Client;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;
/// <summary>Physical P-to-N resistor current reads retain the actual branch law.</summary>
public sealed class ResistorCurrentProbeTests
{
    private static RequestedAnalysisPlan Prepare(string body,string analysis=".op",BridgeLimits? limits=null)=>
        RequestedAnalysis.Prepare(DeckParser.Parse("Resistor probe\nV1 in 0 DC 2 AC 1\n"+body+"\n"+analysis+"\n.end\n",collectDeclarations:true),limits:limits);
    [Theory][InlineData("I")][InlineData("V")]
    public void Forward_reference_inserts_a_zero_voltage_sensor_with_original_current_orientation(string quantity)
    {
        var p=Prepare($"Bcopy out 0 {quantity}={{1000*I(R1)}}\nR1 in 0 1k\nRload out 0 1k");
        Assert.True(p.Success,string.Join(',',p.Diagnostics.Select(d=>d.Code)));
        var c=p.Operations[0].Requests[0].Circuit;var sensed=c.Elements.OfType<Resistor>().Single(r=>r.P!=0&&r.N==0&&r.P!=Array.IndexOf(c.Nodes,p.CircuitPreparation!.RootNodes["out"]));
        var sensor=Assert.Single(c.Elements.OfType<Voltage>(),v=>v.Volts==0);Assert.Equal(sensed.P,sensor.N);
        Assert.Equal(Array.IndexOf(c.Nodes,p.CircuitPreparation!.RootNodes["in"]),sensor.P);
        Assert.Contains(p.CircuitPreparation!.AcSources,s=>s.Id==sensor.Id&&s.Real==0&&s.Imag==0);
        Assert.DoesNotContain(p.CircuitPreparation!.Origins,o=>o.WireId==sensor.Id&&o.NativeBranchName!=null);
    }
    [Fact] public void Repeated_reads_share_one_sensor_and_do_not_rewire_the_resistor_twice()
    {
        var p=Prepare("R1 in 0 1k\nB1 a 0 V={I(R1)}\nB2 b 0 V={2*I(r1)+3}\nR2 a 0 1k\nR3 b 0 1k");
        Assert.True(p.Success,string.Join(',',p.Diagnostics.Select(d=>d.Code)));
        var e=p.Operations[0].Requests[0].Circuit.Elements;var sensor=Assert.Single(e.OfType<Voltage>(),v=>v.Volts==0);
        Assert.All(e.OfType<Ccvs>(),c=>Assert.Equal(sensor.Id,c.ControlId));
    }
    [Fact] public void Probe_name_is_not_a_scalar_parameter_lookup()
    {
        var p=Prepare(".param R1=99\nR1 in 0 1k\nBcopy out 0 V={I(R1)+3}");
        Assert.True(p.Success,string.Join(',',p.Diagnostics.Select(d=>d.Code)));Assert.Single(p.Operations[0].Requests[0].Circuit.Elements.OfType<Ccvs>());
    }
    [Theory][InlineData("R1 0 in 1k")][InlineData("R1 in 0 1k AC=2k")]
    public void Reverse_orientation_and_AC_law_keep_the_same_physical_resistor(string resistor)
    {
        var p=Prepare(resistor+"\nBcopy out 0 V={1000*I(R1)}\nRload out 0 1k",".ac lin 1 100 100");
        Assert.True(p.Success,string.Join(',',p.Diagnostics.Select(d=>d.Code)));
        var c=p.Operations[0].Requests[0].Circuit;var sensor=Assert.Single(c.Elements.OfType<Voltage>(),v=>v.Volts==0);
        var sensed=Assert.Single(c.Elements.OfType<Resistor>(),r=>r.P==sensor.N);
        Assert.Equal(resistor.Contains("AC=")?2000:1000,sensed.Ohms);
        if(resistor.StartsWith("R1 0"))Assert.Equal(0,sensor.P);
    }
    [Theory][InlineData("C1 in 0 1u","C1")][InlineData("R1 in 0 -1k","R1")]
    public void Unqualified_device_profiles_do_not_become_implicit_zero(string device,string reference)
    {
        var p=Prepare(device+"\nBcopy out 0 V={0*I("+reference+")+I(V1)}");Assert.Empty(p.Operations);
    }
    [Fact] public void Sensor_allocation_obeys_the_original_node_budget_atomically()
    {
        var p=Prepare("R1 in 0 1k\nBcopy out 0 V={I(R1)}",limits:new BridgeLimits(MaxNodes:3));
        Assert.Empty(p.Operations);Assert.Contains(p.Diagnostics,d=>d.Code=="node_budget");
    }
    [Fact] public void Nested_instances_with_same_local_name_keep_distinct_current_sensors()
    {
        var text="Local probes\nV1 in 0 2\nX1 in o1 cell rr=1k\nX2 in o2 cell rr=2k\n.subckt cell a o params: rr=1k\nB1 o 0 V={1000*I(R1)}\nR1 a 0 {rr}\nRload o 0 1k\n.ends\n.op\n.end\n";
        var p=RequestedAnalysis.Prepare(DeckParser.Parse(text,collectDeclarations:true));Assert.True(p.Success,string.Join(',',p.Diagnostics.Select(d=>d.Code)));
        var e=p.Operations[0].Requests[0].Circuit.Elements;var sensors=e.OfType<Voltage>().Where(v=>v.Volts==0).ToArray();Assert.Equal(2,sensors.Length);
        Assert.Equal(2,sensors.Select(x=>x.N).Distinct().Count());Assert.Equal(2,e.OfType<Ccvs>().Select(x=>x.ControlId).Distinct().Count());
    }
    [FsCheck.Xunit.Property(MaxTest=64,Replay="8113,2026113025")]
    public bool Arbitrary_positive_resistance_preserves_the_voltage_to_current_to_voltage_identity(int input)
    {
        var ohms=1+(uint)input%10000;
        var p=Prepare($"R1 in 0 {ohms}\nBcopy out 0 V={{{ohms}*I(R1)}}\nRload out 0 1k");
        if(!p.Success)return false;var c=p.Operations[0].Requests[0].Circuit;
        var sensor=c.Elements.OfType<Voltage>().Single(v=>v.Volts==0);var resistor=c.Elements.OfType<Resistor>().Single(v=>v.P==sensor.N);
        var output=c.Elements.OfType<Ccvs>().Single();
        // V(sensor)=0 leaves I=2/R; authored transresistance R must
        // reconstruct the independent2V drive without a sign change.
        return sensor.P==Array.IndexOf(c.Nodes,p.CircuitPreparation!.RootNodes["in"])&&resistor.N==0&&
            output.ControlId==sensor.Id&&Math.Abs(output.Ohms*(2/resistor.Ohms)-2)<1e-12;
    }}
