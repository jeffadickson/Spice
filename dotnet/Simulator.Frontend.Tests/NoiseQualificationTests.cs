using Simulator.Client;
using Simulator.Frontend;
using Simulator.RequestedQualification;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;
public sealed class NoiseQualificationTests
{
    private static (RequestedOperation Operation,SimulationResponse Response,NativeRaw[] Plots) Fixture()
    {
        var syntax=DeckParser.Parse("qualification\nI1 out 0 .01\nR1 out 0 50\n.control\nnoise v(out) I1 lin 2 1 10\n.endc\n.end",collectDeclarations:true);
        var plan=RequestedAnalysis.Prepare(syntax);Assert.True(plan.Success);var op=plan.Operations.Single();
        var manifest=new ResultManifest("1",op.Requests[0].CaseId,"succeeded",true,[new("v(x)","voltage","V")],[new(0,[.5])],[],[],[],null,new("nalgebra_dense_lu_reference","cpu",256,false,false,true,false,"test"),"hash")
            {Noise=new([new(1,2e-9,4e-11),new(10,2e-9,4e-11)],6e-9,1.2e-10,"V","A","amplitude_density",[.5],4)};
        var response=new SimulationResponse("1","succeeded",true,System.Text.Json.JsonSerializer.SerializeToElement(manifest,WireFormat.Options));
        NativeRaw[] plots=[new(false,[new("frequency","frequency"),new("onoise_spectrum","voltage-density"),new("inoise_spectrum","current-density")],[[new(1,0),new(2e-9,0),new(4e-11,0)],[new(10,0),new(2e-9,0),new(4e-11,0)]]){PlotName="Noise Spectral Density Curves"},
            new(false,[new("v(onoise_total)","voltage"),new("i(inoise_total)","current")],[[new(6e-9,0),new(1.2e-10,0)]]){PlotName="Integrated Noise"}];
        return(op,response,plots);
    }
    [Fact]
    public void Actual_native_RMS_header_wrappers_bind_to_the_declared_scalar_units()
    {
        // Exact observed stock RAW header spelling from the preserved first
        // original run; values are independent small synthetic test quantities.
        const string actualHeader="Title: compare a m=2 resistor with two parallel instances\nPlotname: Integrated Noise\nFlags: real\nNo. Variables: 2\nNo. Points: 1\nVariables:\n0 v(onoise_total) voltage\n1 i(inoise_total) current\nValues:\n0 6e-9\n1.2e-10\n";
        var f=Fixture();f.Plots[1]=AsciiRaw.Read(actualHeader);
        var result=NoiseQualification.Compare(f.Operation,[f.Response],f.Plots);
        Assert.True(result.Agreed,string.Join(',',result.Gaps));
    }
    [Theory]
    [InlineData("i(onoise_total)","i(inoise_total)")]
    [InlineData("v(onoise_total)","v(inoise_total)")]
    [InlineData("onoise_total","inoise_total")]
    public void Wrong_or_unqualified_RMS_wrapper_never_changes_the_declared_dimension(string output,string input)
    {
        var f=Fixture();f.Plots[1]=f.Plots[1] with{Variables=[new(output,"voltage"),new(input,"current")]};
        Assert.False(NoiseQualification.Compare(f.Operation,[f.Response],f.Plots).Agreed);
    }
    [Fact]
    public void Voltage_input_uses_voltage_density_and_voltage_wrapped_RMS_total()
    {
        var f=Fixture();var request=f.Operation.Requests.Single();var current=request.Circuit.Elements.OfType<Current>().Single();
        request=request with{Circuit=request.Circuit with{Elements=request.Circuit.Elements.Select(e=>e.Id==current.Id?(Element)new Voltage(e.Id,e.P,e.N,current.Amps):e).ToArray()}};
        var operation=f.Operation with{Requests=[request]};var manifest=f.Response.ReadManifest();
        var response=f.Response with{Payload=System.Text.Json.JsonSerializer.SerializeToElement(manifest with{Noise=manifest.Noise! with{InputUnit="V"}},WireFormat.Options)};
        f.Plots[0]=f.Plots[0] with{Variables=[new("frequency","frequency"),new("onoise_spectrum","voltage-density"),new("inoise_spectrum","voltage-density")]};
        f.Plots[1]=f.Plots[1] with{Variables=[new("v(onoise_total)","voltage"),new("v(inoise_total)","voltage")]};
        var result=NoiseQualification.Compare(operation,[response],f.Plots);
        Assert.True(result.Agreed,string.Join(',',result.Gaps));Assert.Equal("V/sqrt(Hz)",result.Observables[1].Unit);Assert.Equal("v(inoise_total)",result.Observables[3].NativeSignal);
    }
    [Fact] public void Complete_pair_checks_every_density_and_total_with_declared_units()
    {
        var f=Fixture();var result=NoiseQualification.Compare(f.Operation,[f.Response],f.Plots);
        Assert.True(result.Agreed,string.Join(',',result.Gaps));Assert.Equal(new[]{2,2,1,1},result.Observables.Select(o=>o.Points));
        Assert.Equal(new[]{"V/sqrt(Hz)","A/sqrt(Hz)","V","A"},result.Observables.Select(o=>o.Unit));
        Assert.Equal(1e-12,result.Observables[0].AbsoluteTolerance);Assert.Equal(1e-15,result.Observables[1].AbsoluteTolerance);
    }
    [Theory][InlineData("power")][InlineData("missing")][InlineData("reordered")][InlineData("rows")][InlineData("extra")]
    public void Partial_or_mislabeled_pairs_never_agree(string corruption)
    {
        var f=Fixture();var plots=f.Plots;
        switch(corruption)
        {
            case "power":plots[0]=plots[0] with{Variables=[new("frequency","frequency"),new("onoise_spectrum","voltage^2-density"),new("inoise_spectrum","current-density")]};break;
            case "missing":plots=[plots[0]];break;
            case "reordered":plots=[plots[1],plots[0]];break;
            case "rows":plots[0]=plots[0] with{Points=[plots[0].Points[0]]};break;
            case "extra":plots=[..plots,plots[1]];break;
        }
        Assert.False(NoiseQualification.Compare(f.Operation,[f.Response],plots).Agreed);
    }
    [Theory][InlineData(false)][InlineData(true)]
    public void Squared_density_or_integrated_variance_cannot_pass_amplitude_comparison(bool total)
    {
        var f=Fixture();var manifest=f.Response.ReadManifest();var n=manifest.Noise!;
        n=total?n with{OutputTotal=n.OutputTotal*n.OutputTotal}:n with{Samples=n.Samples.Select(s=>s with{OutputDensity=s.OutputDensity*s.OutputDensity}).ToArray()};
        var response=f.Response with{Payload=System.Text.Json.JsonSerializer.SerializeToElement(manifest with{Noise=n},WireFormat.Options)};
        Assert.False(NoiseQualification.Compare(f.Operation,[response],f.Plots).Agreed);
    }
    [Fact] public void Raw_bundle_reader_preserves_both_plots_and_rejects_unexpected_tail()
    {
        const string raw="Title: pair\nPlotname: Integrated Noise\nFlags: real\nNo. Variables: 2\nNo. Points: 1\nVariables:\n0 onoise_total voltage\n1 inoise_total current\nValues:\n0 6e-9\n1.2e-10\n";
        Assert.Equal(2,AsciiRaw.ReadPlots(raw+raw,2).Length);
        Assert.Throws<InvalidDataException>(()=>AsciiRaw.Read(raw+raw));
        Assert.Throws<InvalidDataException>(()=>AsciiRaw.ReadPlots(raw+raw+raw,2));
        Assert.Throws<InvalidDataException>(()=>AsciiRaw.ReadPlots(raw+raw.Replace("1 inoise_total current","1 onoise_total current"),2));
    }
}
