using System.Collections.Immutable;
using System.Text.Json;
using Simulator.Client;
using Simulator.Frontend;
using Simulator.RequestedQualification;
using Simulator.Syntax;
using Xunit;

namespace Simulator.Frontend.Tests;

/// <summary>Finite reference-coordinate conformance, not a continuous-waveform proof.</summary>
public sealed class TransientReferenceGridTests
{
    private static (RequestedOperation Operation,BridgeResult Circuit,SimulationResponse[] Responses,NativeRaw Raw) Fixture(
        double[] actualTimes,double[] referenceTimes,double[]? actualVolts=null,double[]? referenceVolts=null,double start=0)
    {
        var text="Grid\nI1 0 a PWL(0 0 1 10)\nL1 a 0 10m\n.tran .1 1 "+start.ToString("R",System.Globalization.CultureInfo.InvariantCulture)+" 1\n.end\n";
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(text,collectDeclarations:true));Assert.True(plan.Success);
        var operation=Assert.Single(plan.Operations);var circuit=plan.CircuitPreparation!;
        var node=circuit.RootNodes["a"];var coil=circuit.Origins.Single(o=>o.LocalName=="L1").WireId;
        double V(double t)=>t==0?0:.1;
        var manifest=new ResultManifest("1",operation.Requests[0].CaseId,"succeeded",true,
            [new("v("+node+")","voltage","V"),new("i("+coil+")","current","A")],
            actualTimes.Select((t,i)=>new RealSample(t,[actualVolts?[i]??V(t),10*t])).ToArray(),[],[],[],null,
            new("nalgebra_dense_lu_reference","cpu",128,false,false,true,false,"test"),"hash");
        var response=new SimulationResponse("1","succeeded",true,JsonSerializer.SerializeToElement(manifest,WireFormat.Options));
        var raw=new NativeRaw(false,[new("time","time"),new("v(a)","voltage"),new("i(l1)","current")],
            referenceTimes.Select((t,i)=>new[]{new ComplexValue(t,0),new(referenceVolts?[i]??V(t),0),new(10*t,0)}).ToImmutableArray())
            {PlotName="Transient Analysis"};
        return(operation,circuit,[response],raw);
    }

    [Fact]
    public void Reference_samples_straddling_a_startup_derivative_jump_do_not_invent_oracle_values()
    {
        // The initial OP is zero; the current ramp implies L*dI/dt=.1V
        // immediately afterward. Both recorded trajectories satisfy that law.
        var f=Fixture([0,1e-8,1e-6,1],[0,1e-6,1]);
        var result=RequestedComparison.Compare(f.Operation,f.Circuit,f.Responses,f.Raw);
        Assert.True(result.Agreed,result.Status);
        Assert.All(result.Observables,o=>Assert.Equal(f.Raw.Points.Length,o.Points));
    }

    [Fact]
    public void Every_native_coordinate_is_checked_even_if_the_engine_has_no_matching_sample()
    {
        var f=Fixture([0,1],[0,.5,1],[0,.1],[0,1,.1]);
        var result=RequestedComparison.Compare(f.Operation,f.Circuit,f.Responses,f.Raw);
        Assert.False(result.Agreed);
        Assert.Contains(result.Observables,o=>o.Unit=="V"&&o.Failed==1&&o.Points==3);
    }

    [Fact]
    public void Reporting_start_uses_retained_pre_window_states_for_brackets_without_synthesizing_a_start_point()
    {
        var f=Fixture([0,.4,.8,1],[.5,.75,1],start:.5);
        var result=RequestedComparison.Compare(f.Operation,f.Circuit,f.Responses,f.Raw);
        Assert.True(result.Agreed,result.Status);
        Assert.All(result.Observables,o=>Assert.Equal(3,o.Points));
        Assert.Equal(4,f.Responses[0].ReadManifest().Samples.Length);
    }

    [Fact]
    public void Missing_history_or_malformed_unpaired_states_cannot_be_hidden_by_the_reference_grid()
    {
        var missing=Fixture([.8,1],[.5,.75,1],start:.5);
        Assert.False(RequestedComparison.Compare(missing.Operation,missing.Circuit,missing.Responses,missing.Raw).Agreed);
        var malformed=Fixture([0,.25,.5,1],[0,1]);
        var manifest=malformed.Responses[0].ReadManifest();
        var samples=(RealSample[])manifest.Samples.Clone();samples[1]=samples[1] with{Values=[]};
        malformed.Responses[0]=malformed.Responses[0] with{Payload=JsonSerializer.SerializeToElement(manifest with{Samples=samples},WireFormat.Options)};
        Assert.False(RequestedComparison.Compare(malformed.Operation,malformed.Circuit,malformed.Responses,malformed.Raw).Agreed);
        var nonfinite=Fixture([0,1],[0,.5,1],referenceVolts:[0,double.NaN,.1]);
        Assert.False(RequestedComparison.Compare(nonfinite.Operation,nonfinite.Circuit,nonfinite.Responses,nonfinite.Raw).Agreed);
    }

    [Fact]
    public void A_late_first_reference_sample_cannot_hide_the_beginning_of_the_reporting_window()
    {
        // A retained engine bracket does not establish native coverage of the
        // requested reporting window: the first native row is .3s late here,
        // beyond the authored .1s reporting interval.
        var f=Fixture([0,.4,.8,1],[.8,1],start:.5);
        var result=RequestedComparison.Compare(f.Operation,f.Circuit,f.Responses,f.Raw);
        Assert.False(result.Agreed);
    }
}
