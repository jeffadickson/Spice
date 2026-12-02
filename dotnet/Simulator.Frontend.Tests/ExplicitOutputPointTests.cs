using Simulator.Syntax;
using Simulator.Client;
using FsCheck.Xunit;
using System.Text.Json;
using Xunit;
namespace Simulator.Frontend.Tests;

public sealed class ExplicitOutputPointTests
{
    [Fact]
    public void Authored_output_knots_prepare_without_changing_the_transient_program()
    {
        var syntax=DeckParser.Parse("output knots\nV1 in 0 EXP(0 5 0 1m 1)\nR1 in out 1\nC1 out 0 1\n.tran 1m 5m\n.print tran v(in)\n.options output outputtimepoints=1m,2m,3m,4m\n.end\n",collectDeclarations:true);
        var plan=RequestedAnalysis.Prepare(syntax);
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        Assert.Equal("tran",Assert.Single(plan.Operations).Kind);
        Assert.Equal(new[]{.001,.002,.003,.004},plan.Operations[0].OutputTimePointsS);
        var request=Assert.Single(plan.Operations[0].Requests);
        var options=Assert.IsType<TransientConfigured>(request.Analysis).Options;
        Assert.Equal(new[]{.001,.002,.003,.004},options.BreakpointsS);Assert.NotNull(options.Adaptive);
    }

    [Theory]
    [InlineData("1m,1m")]
    [InlineData("2m,1m")]
    [InlineData("-1m,2m")]
    [InlineData("1m,6m")]
    [InlineData("1m,unknown")]
    [InlineData("1m bogus=2")]
    public void Invalid_output_knots_never_publish_partial_operations(string values)
    {
        var syntax=DeckParser.Parse("invalid knots\nV1 in 0 1\nR1 in 0 1k\n.tran 1m 5m\n.options output outputtimepoints="+values+"\n.end\n",collectDeclarations:true);
        var plan=RequestedAnalysis.Prepare(syntax);Assert.False(plan.Success);Assert.Empty(plan.Operations);
    }

    [Theory]
    [InlineData(".op\n.options output outputtimepoints=1m")]
    [InlineData(".tran 1m 5m\n.options output outputtimepoints=1m\n.options output outputtimepoints=2m")]
    [InlineData(".subckt cell a\n.options output outputtimepoints=1m\nR2 a 0 1k\n.ends\n.tran 1m 5m")]
    public void Dormant_ambiguous_or_nested_output_controls_refuse(string cards)
    {
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse("scope\nV1 in 0 1\nR1 in 0 1k\n"+cards+"\n.end\n",collectDeclarations:true));
        Assert.False(plan.Success);Assert.Empty(plan.Operations);
    }

    [Fact]
    public void Output_count_budget_is_independent_of_order_and_window_validation()
    {
        foreach(var count in new[]{1024,1025}){
            var points=string.Join(',',Enumerable.Range(1,count).Select(i=>i+"u"));
            var plan=RequestedAnalysis.Prepare(DeckParser.Parse("budget\nV1 in 0 1\nR1 in 0 1k\n.tran 1m 5m\n.options output outputtimepoints="+points+"\n.end\n",collectDeclarations:true));
            Assert.Equal(count==1024,plan.Success);
            if(count==1025)Assert.Contains(plan.Diagnostics,d=>d.Code=="output_timepoint_budget");
        }
    }

    [Property(MaxTest=32,Replay="413,20261203")]
    public void Root_parameter_seconds_retain_order_and_do_not_change_the_requested_stop(byte seed)
    {
        var first=seed+1;
        var syntax=DeckParser.Parse($"parameter knots\n.param t={first}m\nV1 in 0 1\nR1 in 0 1k\n.tran 1m 1\n.options output outputtimepoints={{t}},{{t+1m}}\n.end\n",collectDeclarations:true);
        var plan=RequestedAnalysis.Prepare(syntax);Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        var operation=Assert.Single(plan.Operations);
        Assert.Equal(first*.001,operation.OutputTimePointsS[0],12);Assert.Equal((first+1)*.001,operation.OutputTimePointsS[1],12);
        Assert.Equal(1,Assert.IsType<TransientConfigured>(Assert.Single(operation.Requests).Analysis).Options.StopS);
    }

    [Fact]
    public void Reporting_selects_only_exact_rows_and_preserves_raw_arrays_on_failure()
    {
        var operation=new RequestedOperation("test","tran",new(0,0,1,1),[],[]){OutputTimePointsS=[.001,.002]};
        RealSample[] raw=[new(0,[0]),new(.001,[1]),new(.0015,[1.5]),new(.002,[2]),new(.003,[3])];
        var response=Response(raw);var reported=RequestedAnalysis.ReportedManifest(operation,response);
        Assert.Equal(new[]{.001,.002},reported.Samples.Select(s=>s.TimeS));
        Assert.Equal(5,response.ReadManifest().Samples.Length);
        Assert.Throws<InvalidDataException>(()=>RequestedAnalysis.ReportedManifest(operation,Response(raw.Where(s=>s.TimeS!=.002).ToArray())));
        Assert.Throws<InvalidDataException>(()=>RequestedAnalysis.ReportedManifest(operation,Response([..raw,raw[1]])));
        Assert.Throws<InvalidDataException>(()=>RequestedAnalysis.ReportedManifest(operation,Response([null!])));
    }

    private static SimulationResponse Response(RealSample[] samples)
    {
        var manifest=new ResultManifest("1","test","succeeded",true,[new("v(n1)","voltage","V")],samples,[],[],[],null,
            new("nalgebra_dense_lu_reference","cpu",128,false,false,true,false,"test"),"test");
        return new("1","succeeded",true,JsonSerializer.SerializeToElement(manifest,new JsonSerializerOptions{PropertyNamingPolicy=JsonNamingPolicy.SnakeCaseLower}));
    }

    [RequestedNativeFact]
    public Task Authored_RC_computes_exact_selected_values_and_agrees_with_stock_ngspice()=>VerifyAuthoredRc("faer");
    [OutputIntelFact]
    public Task Authored_RC_uses_actual_Intel_for_exact_outputs_and_the_stock_ngspice_comparison()=>VerifyAuthoredRc("intel");

    private static async Task VerifyAuthoredRc(string backend)
    {
        var authoredFolder=Path.Combine(Environment.GetEnvironmentVariable("SPICE_REQUESTED_ARTIFACTS")!,"authored-"+Guid.NewGuid().ToString("N"));Directory.CreateDirectory(authoredFolder);
        var input=Path.Combine(authoredFolder,"authored-output-points.cir");
        await File.WriteAllTextAsync(input,"Authored driven RC output points\nV1 1 0 PWL(0 0 5m 5)\nR1 1 0 1k\nC1 1 0 1u\n.tran 1m 5m\n.print tran v(1) i(V1)\n.options output outputtimepoints=1m,2m,3m,4m\n.end\n");
        var clock=System.Diagnostics.Stopwatch.StartNew();
        var syntax=DeckParser.Parse(await File.ReadAllTextAsync(input),collectDeclarations:true);
        var plan=RequestedAnalysis.Prepare(syntax,maxPoints:100000,backend:backend);Assert.True(plan.Success);
        var prepareSeconds=clock.Elapsed.TotalSeconds;clock.Restart();
        var result=await RequestedAnalysis.ExecuteAsync(plan,new(Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE")!));
        var executeSeconds=clock.Elapsed.TotalSeconds;
        var operationResult=Assert.Single(result);Assert.True(operationResult.Success,JsonSerializer.Serialize(operationResult));
        var point=Assert.Single(operationResult.Points);Assert.True(point.Response!.Succeeded);
        Assert.Equal(backend=="intel",point.Response.ReadManifest().Backend.Gpu);
        var reported=point.ReportedManifest!;Assert.Equal(new[]{.001,.002,.003,.004},reported.Samples.Select(s=>s.TimeS));
        var circuit=plan.CircuitPreparation!;var signal="v("+circuit.RootNodes["1"]+")";
        var column=Array.FindIndex(reported.Signals,s=>s.Id==signal);Assert.True(column>=0);
        var source=circuit.Origins.Single(o=>o.LocalName=="V1");
        var current=Array.FindIndex(reported.Signals,s=>s.Id=="i("+source.WireId+")");Assert.True(current>=0);
        foreach(var sample in reported.Samples){
            Assert.InRange(Math.Abs(sample.Values[column]-1000*sample.TimeS),0,1e-11);
            Assert.InRange(Math.Abs(sample.Values[current]+.001+sample.TimeS),0,1e-9);
        }
        Assert.True(point.Response!.ReadManifest().Samples.Length>reported.Samples.Length);
        await File.WriteAllTextAsync(Path.Combine(authoredFolder,"timing.json"),JsonSerializer.Serialize(new{backend,prepare_seconds=prepareSeconds,execute_seconds=executeSeconds,
            scope="One-shot managed preparation and separate native process/solve/transport; not a steady benchmark or speedup claim",input,
            engine_sha256=Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(await File.ReadAllBytesAsync(Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE")!))).ToLowerInvariant()}));
        var parent=Environment.GetEnvironmentVariable("SPICE_REQUESTED_ARTIFACTS")!;
        var folder=Path.Combine(parent,Guid.NewGuid().ToString("N"));Directory.CreateDirectory(folder);
        var hash=Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(await File.ReadAllBytesAsync(input))).ToLowerInvariant();
        var inventory=Path.Combine(folder,"inventory.json");
        await File.WriteAllTextAsync(inventory,JsonSerializer.Serialize(new{rows=new[]{new{scope="ngspice",path=Path.GetFileName(input),result=new{Sha256=hash}}}}));
        await Simulator.RequestedQualification.RequestedCorpus.RunAsync([Repository(),Path.GetDirectoryName(input)!,Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE")!,Environment.GetEnvironmentVariable("SPICE_CORPUS_NGSPICE")!,inventory,Path.Combine(folder,"replay"),"120",backend,"100000"]);
        using var summary=JsonDocument.Parse(await File.ReadAllTextAsync(Path.Combine(folder,"replay","summary.json")));
        Assert.True(summary.RootElement.GetProperty("provenance_valid").GetBoolean());
        var row=Assert.Single(summary.RootElement.GetProperty("rows").EnumerateArray());
        Assert.True(row.GetProperty("native_agreed").GetBoolean(),row.GetRawText());
    }

    [OutputOriginalFact]
    public async Task Frozen_high_bias_one_farad_deck_retains_its_unresolved_physical_audit_failure()
    {
        var syntax=DeckParser.Parse(await File.ReadAllTextAsync(Environment.GetEnvironmentVariable("SPICE_OUTPUT_POINTS_DECK")!),collectDeclarations:true);
        var plan=RequestedAnalysis.Prepare(syntax,maxPoints:100000,backend:"faer");Assert.True(plan.Success);
        var results=await RequestedAnalysis.ExecuteAsync(plan,new(Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE")!));
        var operation=Assert.Single(results);Assert.False(operation.Success);
        var point=Assert.Single(operation.Points);Assert.Equal("numerical_failure",point.Response!.Error!.Code);
        Assert.Contains("independent audit failed kcl",point.Response.Error.Message);
    }
    private static string Repository([System.Runtime.CompilerServices.CallerFilePath]string file="")=>Directory.GetParent(Path.GetDirectoryName(file)!)!.Parent!.FullName;
    private sealed class OutputOriginalFactAttribute:FactAttribute
    {
        public OutputOriginalFactAttribute()
        {
            if(!File.Exists(Environment.GetEnvironmentVariable("SPICE_OUTPUT_POINTS_DECK"))||
               !File.Exists(Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE"))||
               !File.Exists(Environment.GetEnvironmentVariable("SPICE_CORPUS_NGSPICE"))||
               !Directory.Exists(Environment.GetEnvironmentVariable("SPICE_REQUESTED_ARTIFACTS")))
                Skip="Set the frozen output-points deck, native executables and existing E: artifacts.";
        }
    }
    private sealed class OutputIntelFactAttribute:FactAttribute
    {
        public OutputIntelFactAttribute()
        {
            if(!File.Exists(Environment.GetEnvironmentVariable("SPICE_INTEL_HOST"))||
               !File.Exists(Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE"))||
               !File.Exists(Environment.GetEnvironmentVariable("SPICE_CORPUS_NGSPICE"))||
               !Directory.Exists(Environment.GetEnvironmentVariable("SPICE_REQUESTED_ARTIFACTS")))
                Skip="Set existing trusted Intel provider, native executables and E: artifacts.";
        }
    }
}
