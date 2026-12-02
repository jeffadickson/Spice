using System.Numerics;
using Simulator.Client;
using Simulator.Syntax;
using Simulator.RequestedQualification;
using System.Diagnostics;
using System.Text.Json;
using Xunit;
namespace Simulator.Frontend.Tests;

public sealed class LinearSensitivityDriverTests
{
    [Theory]
    [InlineData(false,26)]
    [InlineData(true,51)]
    public void Complete_default_parameter_population_is_explicit(bool ac,int count)
    {
        var deck=DeckParser.Parse("inventory\nI1 0 out dc=42m ac=42m\nR1 out 0 1k\n"+(ac?"C1 out 0 100p\n":"")+".end\n",collectDeclarations:true);
        var plan=LinearSensitivitySelection.Prepare(deck,"out",frequencyHz:ac?1e6:null);
        Assert.True(plan.Success,plan.Diagnostic?.Code);Assert.Equal(count,plan.Parameters.Length);
        Assert.Equal(count,plan.Parameters.Select(p=>p.Name).Distinct(StringComparer.OrdinalIgnoreCase).Count());
        Assert.Contains(plan.Parameters,p=>p.Name=="r1_m"&&p.ChainFactor==-1000);
        Assert.All(plan.Parameters.Where(p=>p.InactiveReason!=null),p=>Assert.False(string.IsNullOrWhiteSpace(p.InactiveReason)));
    }

    [Theory]
    [InlineData("R1 out 0 1k tc1=1m")]
    [InlineData("R1 out 0 mod\n.model mod R(r=1k)")]
    [InlineData("D1 out 0 dm\n.model dm D")]
    public void Outside_default_linear_profile_refuses_all_columns(string component)
    {
        var plan=LinearSensitivitySelection.Prepare(DeckParser.Parse("refuse\nV1 out 0 1\n"+component+"\n.end\n",collectDeclarations:true),"out");
        Assert.False(plan.Success);Assert.Empty(plan.Parameters);
    }

    [Fact]
    public void Signed_AC_magnitude_refuses_instead_of_losing_its_phase_sign()
    {
        var syntax=DeckParser.Parse("negative\nI1 0 out ac=-1\nR1 out 0 1k\n.end\n",collectDeclarations:true);
        var plan=LinearSensitivitySelection.Prepare(syntax,"out",frequencyHz:1e6);
        Assert.False(plan.Success);Assert.Empty(plan.Parameters);Assert.Equal("unsupported_signed_sensitivity_ac_magnitude",plan.Diagnostic?.Code);
    }

    [Fact]
    public void Public_archive_snapshot_cannot_modify_the_owned_plan()
    {
        var syntax=DeckParser.Parse("owned\nI1 0 out 1m\nR1 out 0 1k\n.end\n",collectDeclarations:true);
        var plan=LinearSensitivitySelection.Prepare(syntax,"out");Assert.True(plan.Success);
        var copy=plan.BaseRequest!;var before=plan.Fingerprint;copy.Circuit.Elements[0]=new Current("foreign",0,1,99);
        Assert.NotEqual("foreign",plan.BaseRequest!.Circuit.Elements[0].Id);Assert.Equal(before,plan.Fingerprint);
    }

    [Fact]
    public void Bare_sensitivity_dispatch_uses_typed_ordered_reporting_without_golden_plots()
    {
        var syntax=DeckParser.Parse("bare sens\nI1 0 out 1m\nR1 out 0 1k\n.control\nsens v(out) dc\nprint r1\nquit 0\n.endc\n.end\n",collectDeclarations:true);
        var plan=RequestedAnalysis.Prepare(syntax);Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        Assert.Equal("ordered_direct_commands",plan.ControlProfile);Assert.NotNull(Assert.Single(plan.Operations).Sensitivity);Assert.Empty(plan.Operations[0].Requests);
    }

    [Fact]
    public async Task Precancelled_execution_propagates_without_launching_transport()
    {
        var syntax=DeckParser.Parse("cancel\nI1 0 out 1m\nR1 out 0 1k\n.end\n",collectDeclarations:true);
        var plan=LinearSensitivitySelection.Prepare(syntax,"out");Assert.True(plan.Success);
        await Assert.ThrowsAnyAsync<OperationCanceledException>(()=>LinearSensitivitySelection.ExecuteAsync(plan,new SimulationClient("must-not-launch"),new CancellationToken(true)));
    }

    [RequestedNativeFact]
    public async Task Actual_linear_DC_and_complex_AC_derivatives_match_independent_equations()
    {
        var deck=DeckParser.Parse("sensitivity\nI1 0 out dc=42m ac=42m\nR1 out 0 1k\nC1 out 0 100p\n.end\n",collectDeclarations:true);
        var client=new SimulationClient(Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE")!);
        foreach(var backend in new[]{"lu","faer"})
        {
            var plan=LinearSensitivitySelection.Prepare(deck,"out",frequencyHz:1e6,backend:backend);
            Assert.True(plan.Success,plan.Diagnostic?.Code);
            var result=await LinearSensitivitySelection.ExecuteAsync(plan,client);
            Assert.True(result.Success,result.Diagnostic?.Code);Assert.Equal(51,result.Vectors.Length);
            var s=new Complex(0,2*Math.PI*1e6);var admittance=1/1000d+s*100e-12;
            Check("i1_acmag",1/admittance);Check("r1",.042/Complex.Pow(1+s*100e-12*1000,2));
            Check("c1",-.042*s/(admittance*admittance));
            foreach(var vector in result.Vectors.Where(v=>v.InactiveReason!=null))Assert.Equal(Complex.Zero,vector.Value);
            void Check(string name,Complex expected){var actual=result.Vectors.Single(v=>v.Name==name).Value;Assert.True(Complex.Abs(actual-expected)<=1e-8+1e-5*Complex.Abs(expected),$"{backend}:{name}:{actual} != {expected}");}
        }
    }

    [RequestedNativeFact]
    public async Task Zero_magnitude_source_preserves_declared_phase_for_magnitude_derivative()
    {
        var syntax=DeckParser.Parse("zero phasor\nI1 0 out dc=0 ac=0 90\nR1 out 0 1k\n.end\n",collectDeclarations:true);
        var plan=LinearSensitivitySelection.Prepare(syntax,"out",frequencyHz:1e6);
        Assert.True(plan.Success,plan.Diagnostic?.Code);
        var result=await LinearSensitivitySelection.ExecuteAsync(plan,new SimulationClient(Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE")!));
        Assert.True(result.Success,result.Diagnostic?.Code);
        Assert.True(Complex.Abs(result.Vectors.Single(v=>v.Name=="i1_acmag").Value-new Complex(0,1000))<1e-6);
        Assert.Equal(Complex.Zero,result.Vectors.Single(v=>v.Name=="i1_acphase").Value);
        Assert.Equal(Complex.Zero,result.Vectors.Single(v=>v.Name=="i1_m").Value);
    }

    [RequestedNativeFact]
    public async Task Differential_output_orientation_reverses_every_active_derivative()
    {
        var syntax=DeckParser.Parse("polarity\nI1 0 out 1m\nR1 out 0 1k\n.end\n",collectDeclarations:true);
        var plan=LinearSensitivitySelection.Prepare(syntax,"0","out");Assert.True(plan.Success);
        var result=await LinearSensitivitySelection.ExecuteAsync(plan,new SimulationClient(Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE")!));
        Assert.True(result.Success,result.Diagnostic?.Code);
        Assert.True(Complex.Abs(result.Vectors.Single(v=>v.Name=="i1").Value+1000)<1e-5);
        Assert.True(Complex.Abs(result.Vectors.Single(v=>v.Name=="r1").Value+.001)<1e-9);
        Assert.True(Complex.Abs(result.Vectors.Single(v=>v.Name=="r1_m").Value-1)<1e-6);
    }

    [RequestedNativeFact]
    public async Task Selected_driver_matches_all_declared_columns_of_four_original_circuits()
    {
        var corpus=Environment.GetEnvironmentVariable("SPICE_SENSITIVITY_CORPUS");
        Assert.True(Directory.Exists(corpus),"Explicit corpus directory required");
        var parent=Environment.GetEnvironmentVariable("SPICE_REQUESTED_ARTIFACTS")!;
        Assert.True(Directory.Exists(parent));var folder=Path.Combine(parent,Guid.NewGuid().ToString("N"));Directory.CreateDirectory(folder);
        var client=new SimulationClient(Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE")!);
        foreach(var (name,output,count,frequency) in new[]{("sens-dc-1","1",26,(double?)null),("sens-dc-2","4",149,null),("sens-ac-1","1",51,1e6),("sens-ac-2","3",118,1e6)})
        {
            var input=Path.Combine(corpus!,name+".cir");var original=await File.ReadAllTextAsync(input);
            var syntax=DeckParser.Parse(original,collectDeclarations:true);
            var plan=LinearSensitivitySelection.Prepare(syntax,output,frequencyHz:frequency,backend:"faer");
            Assert.True(plan.Success,plan.Diagnostic?.Code);Assert.Equal(count,plan.Parameters.Length);
            var result=await LinearSensitivitySelection.ExecuteAsync(plan,client);Assert.True(result.Success,result.Diagnostic?.Code);
            await File.WriteAllTextAsync(Path.Combine(folder,name+".selected.json"),JsonSerializer.Serialize(result));
            // The selected driver does not execute original controls. Run the
            // original oracle separately; the RAW copy changes reporting only.
            await Run(input,name+"-original");
            var rawPath=Path.Combine(folder,name+".raw").Replace('\\','/');
            var diagnostic=original.Replace(".control",".control\nset filetype=ascii",StringComparison.OrdinalIgnoreCase)
                .Replace("quit 0","write "+rawPath+" all\n  quit 0",StringComparison.Ordinal);
            Assert.NotEqual(original,diagnostic);var copy=Path.Combine(folder,name+"-diagnostic.cir");await File.WriteAllTextAsync(copy,diagnostic);
            await Run(copy,name+"-diagnostic");var raw=AsciiRaw.Read(await File.ReadAllTextAsync(rawPath));
            var columns=raw.Variables.Select((v,index)=>(v,index)).Where(p=>p.v.Name.StartsWith("v(",StringComparison.Ordinal)).ToArray();
            Assert.Equal(count,columns.Length);Assert.Single(raw.Points);
            foreach(var (variable,index) in columns)
            {
                var expected=raw.Points[0][index];var actual=result.Vectors.Single(v=>v.Name==variable.Name[2..^1]).Value;
                var reference=new Complex(expected.Real,expected.Imag);
                Assert.True(Complex.Abs(actual-reference)<=1e-6+1e-3*Complex.Abs(reference),$"{name}:{variable.Name}: {actual} != {reference}");
            }
        }
        async Task Run(string input,string label)
        {
            var log=Path.Combine(folder,label+".log");var start=new ProcessStartInfo(Environment.GetEnvironmentVariable("SPICE_CORPUS_NGSPICE")!){UseShellExecute=false,CreateNoWindow=true,WorkingDirectory=folder};
            foreach(var arg in new[]{"-b","-o",log,input})start.ArgumentList.Add(arg);
            using var process=Process.Start(start)!;
            try{using var timeout=new CancellationTokenSource(TimeSpan.FromSeconds(30));await process.WaitForExitAsync(timeout.Token);Assert.Equal(0,process.ExitCode);var text=await File.ReadAllTextAsync(log);Assert.DoesNotContain("ERROR",text,StringComparison.OrdinalIgnoreCase);}
            finally{if(!process.HasExited){process.Kill(true);await process.WaitForExitAsync();}}
        }
    }

    [RequestedNativeFact]
    public async Task Four_original_programs_dispatch_sensitivity_and_preserve_every_check_and_exit()
    {
        var corpus=Environment.GetEnvironmentVariable("SPICE_SENSITIVITY_CORPUS")!;
        var client=new SimulationClient(Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE")!);
        foreach(var name in new[]{"sens-dc-1","sens-dc-2","sens-ac-1","sens-ac-2"})
        {
            var text=await File.ReadAllTextAsync(Path.Combine(corpus,name+".cir"));
            var syntax=DeckParser.Parse(text,collectDeclarations:true);var plan=RequestedAnalysis.Prepare(syntax,backend:"faer");
            Assert.True(plan.Success,name+":"+string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
            var results=await RequestedAnalysis.ExecuteAsync(plan,client);Assert.All(results,r=>Assert.True(r.Success,r.Diagnostic?.Code));
            var report=RequestedAnalysis.ExecuteOrderedReporting(syntax,plan,results);
            Assert.Empty(report.Diagnostics);Assert.Equal(0,report.ExitCode);
            Assert.Contains(report.Output,s=>s.Contains("INFO:",StringComparison.Ordinal));
            Assert.DoesNotContain(report.Output,s=>s.Contains("ERROR",StringComparison.Ordinal));
            var stale=results.Select(r=>r with{Sensitivity=r.Sensitivity! with{PlanFingerprint="stale"}}).ToArray();
            Assert.Throws<InvalidDataException>(()=>RequestedAnalysis.ExecuteOrderedReporting(syntax,plan,stale));
            var wrongUnit=results.Select(r=>r with{Sensitivity=r.Sensitivity! with{Vectors=r.Sensitivity.Vectors.SetItem(0,r.Sensitivity.Vectors[0] with{Unit="wrong"})}}).ToArray();
            Assert.Throws<InvalidDataException>(()=>RequestedAnalysis.ExecuteOrderedReporting(syntax,plan,wrongUnit));
        }
    }

    [SensitivityFaultFact]
    public async Task Replayed_stencil_result_cannot_publish_stable_zero_derivatives()
    {
        var parent=Environment.GetEnvironmentVariable("SPICE_REQUESTED_ARTIFACTS")!;
        Assert.True(Directory.Exists(parent));var cache=Path.Combine(parent,"stale-"+Guid.NewGuid().ToString("N")+".json");
        var oldMode=Environment.GetEnvironmentVariable("SPICE_FRONTEND_TEST_FAULT");var oldCache=Environment.GetEnvironmentVariable("SPICE_FRONTEND_STALE_CACHE");
        try
        {
            Environment.SetEnvironmentVariable("SPICE_FRONTEND_TEST_FAULT","stale-stencil");Environment.SetEnvironmentVariable("SPICE_FRONTEND_STALE_CACHE",cache);
            var syntax=DeckParser.Parse("stale\nI1 0 out 1m\nR1 out 0 1k\n.end\n",collectDeclarations:true);
            var plan=LinearSensitivitySelection.Prepare(syntax,"out");Assert.True(plan.Success);
            var result=await LinearSensitivitySelection.ExecuteAsync(plan,new SimulationClient(Environment.GetEnvironmentVariable("SPICE_FRONTEND_FAULT_ENGINE")!));
            Assert.False(result.Success);Assert.Empty(result.Vectors);Assert.Empty(result.Measurements);Assert.Equal("sensitivity_incomplete_result",result.Diagnostic?.Code);Assert.True(File.Exists(cache));
            var calls=await File.ReadAllLinesAsync(cache+".calls");Assert.Equal(2,calls.Length);Assert.Equal(2,calls.Distinct(StringComparer.Ordinal).Count());
        }
        finally{Environment.SetEnvironmentVariable("SPICE_FRONTEND_TEST_FAULT",oldMode);Environment.SetEnvironmentVariable("SPICE_FRONTEND_STALE_CACHE",oldCache);}
    }
}

public sealed class SensitivityFaultFactAttribute:FactAttribute
{
    public SensitivityFaultFactAttribute(){if(!File.Exists(Environment.GetEnvironmentVariable("SPICE_FRONTEND_FAULT_ENGINE"))||!Directory.Exists(Environment.GetEnvironmentVariable("SPICE_REQUESTED_ARTIFACTS")))Skip="Explicit synthetic fault executable and artifact directory required.";}
}
