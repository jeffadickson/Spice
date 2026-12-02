using Simulator.Client;
using Simulator.Frontend;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;
public sealed class ResistorNoiseFrontendTests
{
    private const string Deck="noise\n.temp 25\nI1 1 0 dc 10m ac=1\nR1 1 0 100 rmodel l=1u w=10u m=2\nI2 2 0 dc 10m ac=1\nR2a 2 0 100 rmodel l=1u w=10u\nR2b 2 0 100 rmodel l=1u w=10u\n.model rmodel r kf=100e-18 af=1.1\n+ dlr=.01u dw=.01u\n.control\nnoise v(1) i1 dec 5 1k 100k\nprint all\nnoise v(2) i2 dec 5 1k 100k\nprint all\nlet relerr = noise4.onoise_total / noise2.onoise_total - 1\nif abs(relerr) > 1e-6\nquit 1\nelse\nquit 0\nend\n.endc\n.end\n";
    [Fact]
    public void Original_shape_preserves_bias_geometry_and_copy_multiplicity()
    {
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(Deck,collectDeclarations:true));
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        Assert.Equal(2,plan.Operations.Length);
        var request=Assert.Single(plan.Operations[0].Requests);var noise=Assert.IsType<Noise>(request.Analysis);
        Assert.Equal(11,noise.FrequenciesHz.Length);Assert.Equal(1000,noise.FrequenciesHz[0]);Assert.Equal(100000,noise.FrequenciesHz[^1]);
        Assert.All(request.Circuit.Elements.OfType<Current>(),i=>Assert.Equal(.01,i.Amps));
        Assert.Equal(3,noise.Resistors.Length);var r=noise.Resistors[0];Assert.Equal(2,r.Multiplicity);Assert.Equal(100,r.PerCopyOhms);
        Assert.Equal(298.15,r.TemperatureKelvin);Assert.Equal(1e-6,r.LengthM);Assert.Equal(10e-6,r.WidthM,15);
        Assert.Equal(1e-8,r.ShortM);Assert.Equal(1e-8,r.NarrowM);Assert.Equal(1e-16,r.FlickerCoefficient);Assert.Equal(1.1,r.CurrentExponent);
    }
    [FsCheck.Xunit.Property(MaxTest=32,Replay="12345,20261203")]
    public void Scalar_thermal_defaults_preserve_per_copy_resistance_and_kelvin(FsCheck.PositiveInt resistance,FsCheck.PositiveInt copies,FsCheck.PositiveInt temperature)
    {
        var r=1+resistance.Get%1000;var m=1+copies.Get%10;var t=-20+temperature.Get%100;
        var deck=$"defaults\n.temp {t}\nI1 out 0 .01\nR1 out 0 {r} m={m}\n.control\nnoise v(out) I1 lin 2 1 10\n.endc\n.end";
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(deck,collectDeclarations:true));Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        var request=plan.Operations.Single().Requests.Single();var n=Assert.IsType<Noise>(request.Analysis).Resistors.Single();
        Assert.Equal(r,n.PerCopyOhms);Assert.Equal(m,n.Multiplicity);Assert.Equal(t+273.15,n.TemperatureKelvin);
        Assert.Equal((double)r/m,Assert.Single(request.Circuit.Elements.OfType<Resistor>()).Ohms);
        Assert.Equal(10e-6,n.LengthM);Assert.Equal(10e-6,n.WidthM);Assert.Equal(0,n.FlickerCoefficient);
    }
    [Fact]
    public void Scalar_parameter_precedence_never_borrows_same_named_model_flicker()
    {
        const string deck="precedence\n.param rmodel=100\nI1 out 0 .01\nR1 out 0 rmodel m=2\n.model rmodel r rsh=999 kf=1 af=2\n.control\nnoise v(out) I1 lin 2 1 10\n.endc\n.end";
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(deck,collectDeclarations:true));Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        var request=plan.Operations.Single().Requests.Single();var n=Assert.IsType<Noise>(request.Analysis).Resistors.Single();
        Assert.Equal(100,n.PerCopyOhms);Assert.Equal(2,n.Multiplicity);Assert.Equal(0,n.FlickerCoefficient);
    }
    [Fact]
    public void Explicit_resistance_overrides_sheet_value_but_keeps_model_noise_and_geometry()
    {
        var deck=Deck.Replace("kf=100e-18 af=1.1","rsh=99999 kf=100e-18 af=1.1");
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(deck,collectDeclarations:true));Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        var request=plan.Operations[0].Requests.Single();var n=Assert.IsType<Noise>(request.Analysis).Resistors[0];
        Assert.Equal(100,n.PerCopyOhms);Assert.Equal(1e-16,n.FlickerCoefficient);Assert.Equal(1e-6,n.LengthM);
        Assert.Equal(50,request.Circuit.Elements.OfType<Resistor>().First().Ohms);
    }
    private static RequestedOperationResult Synthetic(RequestedOperation operation,double total)
    {
        var request=operation.Requests.Single();var analysis=(Noise)request.Analysis;
        var manifest=new ResultManifest("1",request.CaseId,"succeeded",true,[new("v(x)","voltage","V")],[new(0,[.5])],[],[],[],null,
            new("nalgebra_dense_lu_reference","cpu",256,false,false,true,false,"test"),"hash")
            {Noise=new(analysis.FrequenciesHz.Select(f=>new NoiseSample(f,2e-9,4e-11)).ToArray(),total,total/50,"V","A","amplitude_density",[.5],44)};
        var response=new SimulationResponse("1","succeeded",true,System.Text.Json.JsonSerializer.SerializeToElement(manifest,WireFormat.Options));
        return new(operation.Id,true,[new(0,response,null)]);
    }
    [Theory]
    [InlineData(6e-9,0)][InlineData(7e-9,1)]
    public void Both_plot_pairs_and_original_condition_execute_from_actual_totals(double second,int expectedExit)
    {
        var syntax=DeckParser.Parse(Deck,collectDeclarations:true);var plan=RequestedAnalysis.Prepare(syntax);
        var report=RequestedAnalysis.ExecuteOrderedReporting(syntax,plan,[Synthetic(plan.Operations[0],6e-9),Synthetic(plan.Operations[1],second)]);
        Assert.Equal(expectedExit,report.ExitCode);Assert.Empty(report.Diagnostics);
        Assert.Equal(second/6e-9-1,report.Locals["relerr"].Single().Real,14);
    }
    [Theory]
    [InlineData("unit")][InlineData("backend")][InlineData("placement")][InlineData("gpu")]
    public void Protocol_valid_forged_noise_identity_refuses_before_reporting_publication(string fault)
    {
        var syntax=DeckParser.Parse(Deck,collectDeclarations:true);var plan=RequestedAnalysis.Prepare(syntax);
        var first=Synthetic(plan.Operations[0],6e-9);var second=Synthetic(plan.Operations[1],6e-9);
        var response=second.Points[0].Response!;var manifest=response.ReadManifest();
        manifest=fault switch{
            "unit"=>manifest with{Noise=manifest.Noise! with{InputUnit="V"}},
            "backend"=>manifest with{Backend=manifest.Backend with{Id="faer_sparse_lu"}},
            "placement"=>manifest with{Backend=manifest.Backend with{Placement="gpu"}},
            _=>manifest with{Backend=manifest.Backend with{Gpu=true}}
        };
        var forged=response with{Payload=System.Text.Json.JsonSerializer.SerializeToElement(manifest,WireFormat.Options)};
        Assert.NotNull(forged.ReadManifest().Noise); // The wire record itself is valid.
        second=second with{Points=[new(0,forged,null)]};
        Assert.Throws<InvalidDataException>(()=>RequestedAnalysis.ExecuteOrderedReporting(syntax,plan,[first,second]));
    }
    [Theory]
    [InlineData("missing")][InlineData("duplicate")][InlineData("family")][InlineData("analysis")][InlineData("index")]
    public void Malformed_typed_noise_operation_returns_structured_identity_failure(string fault)
    {
        var syntax=DeckParser.Parse(Deck,collectDeclarations:true);var plan=RequestedAnalysis.Prepare(syntax);
        var results=plan.Operations.Select(o=>Synthetic(o,6e-9)).ToArray();var operation=plan.Operations[1];var request=operation.Requests.Single();var analysis=(Noise)request.Analysis;
        if(fault=="missing")request=request with{Analysis=analysis with{InputSource="missing"}};
        else if(fault=="analysis")request=request with{Analysis=new OperatingPoint()};
        else if(fault is "duplicate" or "family"){
            var selected=request.Circuit.Elements.Single(e=>e.Id==analysis.InputSource);
            var replacement=new Resistor(selected.Id,selected.P,selected.N,100);
            request=request with{Circuit=request.Circuit with{Elements=fault=="duplicate"?[..request.Circuit.Elements,replacement]:request.Circuit.Elements.Select(e=>e.Id==selected.Id?(Element)replacement:e).ToArray()}};
        }
        operation=operation with{Requests=[request]};plan=plan with{Operations=[plan.Operations[0],operation]};
        if(fault=="index")results[1]=results[1] with{Points=[results[1].Points[0] with{Index=17}]};
        Assert.Throws<InvalidDataException>(()=>RequestedAnalysis.ExecuteOrderedReporting(syntax,plan,results));
    }
    [Fact]
    public void Incomplete_second_response_refuses_entire_reporting_program()
    {
        var syntax=DeckParser.Parse(Deck,collectDeclarations:true);var plan=RequestedAnalysis.Prepare(syntax);
        Assert.Throws<InvalidDataException>(()=>RequestedAnalysis.ExecuteOrderedReporting(syntax,plan,[Synthetic(plan.Operations[0],6e-9),new(plan.Operations[1].Id,false,[])]));
    }
    [Fact]
    public void Native_projection_preserves_full_original_program_and_all_physical_bytes()
    {
        var syntax=DeckParser.Parse(Deck,collectDeclarations:true);var plan=RequestedAnalysis.Prepare(syntax);
        foreach(var operation in plan.Operations)
        {
            var projection=Simulator.RequestedQualification.OriginalProjection.Create(Deck,syntax,operation,plan);
            Assert.Empty(projection.Omissions);Assert.True(projection.RequiresControlWrite);
            Assert.Contains("let relerr = noise4.onoise_total / noise2.onoise_total - 1",projection.Text);
            Assert.Contains("if abs(relerr) > 1e-6",projection.Text);Assert.Contains("quit 1",projection.Text);
            Assert.Contains("R1 1 0 100 rmodel l=1u w=10u m=2",projection.Text);
        }
    }
    [Theory]
    [InlineData("kf=100e-18 af=1.1","kf=1 kf=2")]
    [InlineData("dlr=.01u dw=.01u","dlr=1u dw=.01u")]
    [InlineData("l=1u w=10u m=2","l=1u w=10u m=0")]
    public void Invalid_metadata_refuses_atomically(string old,string replacement)
    {
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(Deck.Replace(old,replacement),collectDeclarations:true));
        Assert.False(plan.Success);Assert.Empty(plan.Operations);
    }
}
