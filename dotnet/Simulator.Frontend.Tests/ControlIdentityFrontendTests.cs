using Simulator.Syntax;
using Simulator.Client;
using System.Diagnostics;
using System.Text.Json;
using Xunit;
namespace Simulator.Frontend.Tests;

public sealed class ControlIdentityFrontendTests
{
    internal const string Deck="""
        identity template qualification
        V1 first 0 1
        V2 second 0 2
        R1 first 0 1k
        R2 second 0 1k
        .control
        setplot new
        set gold=$curplot
        let g_first=1
        let g_second=2
        op
        let total=0
        let failures=0
        foreach n first second
          set n_test="$n"
          set n_gold="{$gold}.g_$n"
          let difference=abs($n_test - $n_gold)
          if difference > 1e-12
            let failures=failures+1
          end
          let total=total+$n_test
        end
        if failures > 0
          quit 1
        end
        if total ne 3
          quit 1
        end
        echo template_success
        quit 0
        .endc
        .end
        """;

    [Fact]
    public void Generated_identity_templates_prepare_one_original_dispatch()
    {
        var syntax=DeckParser.Parse(Deck,collectDeclarations:true);
        Assert.All(syntax.Declarations!.ControlBlocks.Single().Commands,c=>Assert.Null(c.Diagnostic));
        var plan=RequestedAnalysis.Prepare(syntax);
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        Assert.Equal("ordered_direct_commands",plan.ControlProfile);Assert.Single(plan.Operations);
    }

    [Theory]
    [InlineData("foreach n first\nset n_test=\"$missing\"\nend","unknown_control_identity_variable:missing")]
    [InlineData("set n_test=\"first\"","unsupported_control_identity_assignment")]
    [InlineData("foreach n first\nif 1\nset n_test=\"$n\"\nend\nend","unsupported_control_identity_assignment")]
    [InlineData("foreach n_test first\nset n_test=\"$n_test\"\nend","control_loop_variable_assignment")]
    public void Unqualified_identity_binding_refuses_before_dispatch(string body,string code)
    {
        var syntax=DeckParser.Parse("refuse\nV1 first 0 1\n.control\nsetplot new\nop\n"+body+"\n.endc\n.end\n",collectDeclarations:true);
        var plan=RequestedAnalysis.Prepare(syntax);Assert.False(plan.Success);Assert.Empty(plan.Operations);
        Assert.Contains(plan.Diagnostics,d=>d.Code==code);
    }

    [RequestedNativeFact]
    public async Task Templates_and_bare_vector_references_run_on_actual_backends_and_native_console()
    {
        var parent=Environment.GetEnvironmentVariable("SPICE_REQUESTED_ARTIFACTS")!;
        if(!Directory.Exists(parent))throw new DirectoryNotFoundException(parent);
        var folder=Path.Combine(parent,Guid.NewGuid().ToString("N"));Directory.CreateDirectory(folder);
        var syntax=DeckParser.Parse(Deck,collectDeclarations:true);
        foreach(var backend in File.Exists(Environment.GetEnvironmentVariable("SPICE_INTEL_HOST"))?new[]{"lu","faer","intel"}:new[]{"lu","faer"})
        {
            var plan=RequestedAnalysis.Prepare(syntax,backend:backend);Assert.True(plan.Success);
            var results=await RequestedAnalysis.ExecuteAsync(plan,new SimulationClient(Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE")!));
            Assert.All(results,r=>Assert.True(r.Success));
            var report=RequestedAnalysis.ExecuteOrderedReporting(syntax,plan,results);
            Assert.Empty(report.Diagnostics);Assert.Equal(0,report.ExitCode);Assert.Equal("template_success",Assert.Single(report.Output));
            await File.WriteAllTextAsync(Path.Combine(folder,backend+".json"),JsonSerializer.Serialize(new{report.Output,responses=results.SelectMany(r=>r.Points).Select(p=>p.Response!.Payload).ToArray()}));
        }
        var input=Path.Combine(folder,"identity.cir");var log=Path.Combine(folder,"ngspice.log");await File.WriteAllTextAsync(input,Deck+"\n");
        var start=new ProcessStartInfo(Environment.GetEnvironmentVariable("SPICE_CORPUS_NGSPICE")!){UseShellExecute=false,CreateNoWindow=true,WorkingDirectory=folder};
        foreach(var arg in new[]{"-b","-o",log,input})start.ArgumentList.Add(arg);
        using var process=Process.Start(start)!;
        try
        {
            using var timeout=new CancellationTokenSource(TimeSpan.FromSeconds(30));await process.WaitForExitAsync(timeout.Token);
            Assert.Equal(0,process.ExitCode);var text=await File.ReadAllTextAsync(log);
            Assert.Contains("template_success",text);Assert.DoesNotContain("Error:",text,StringComparison.OrdinalIgnoreCase);
            Assert.DoesNotContain("not available",text,StringComparison.OrdinalIgnoreCase);
        }
        finally{if(!process.HasExited){process.Kill(true);await process.WaitForExitAsync();}}
    }
}
