using Simulator.Syntax;
using Simulator.Client;
using System.Diagnostics;
using System.Text.Json;
using Xunit;
namespace Simulator.Frontend.Tests;

public sealed class LiteralControlFrontendTests
{
    internal const string Deck="""
        literal-name circuit loop
        V1 first 0 1
        V2 second 0 2
        R1 first 0 1k
        R2 second 0 1k
        .control
        setplot new
        op
        let count=0
        foreach n first second first
          if v($n) > 0
            let count=count+1
          end
          echo $n
        end
        if count ne 3
          quit 1
        end
        echo literal_success
        quit 0
        .endc
        .end
        """;

    [Fact]
    public void Ordered_literal_reporting_prepares_the_original_OP_once()
    {
        var syntax=DeckParser.Parse(Deck,collectDeclarations:true);
        Assert.All(syntax.Declarations!.ControlBlocks.Single().Commands,c=>Assert.Null(c.Diagnostic));
        var plan=RequestedAnalysis.Prepare(syntax);
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        Assert.Equal("ordered_direct_commands",plan.ControlProfile);
        Assert.Equal("op",Assert.Single(plan.Operations).Kind);
    }

    [Theory]
    [InlineData("op\nforeach n first\nforeach m second\nend\nend","unsupported_reporting_loop_shape")]
    [InlineData("foreach n first\nop\nend","unsupported_control_prefix_effect")]
    [InlineData("op\nforeach n first\nsetplot new\nend","unsupported_reporting_loop_plot_selection")]
    [InlineData("op\nforeach n first\nquit 0\nend","unsupported_reporting_loop_exit")]
    [InlineData("op\nforeach n first\necho $n","unclosed_reporting_conditional")]
    [InlineData("op\nforeach __item first second\nstrcmp __item $curplot $curplot\nend","control_loop_variable_assignment")]
    public void Unqualified_loop_shape_publishes_no_physical_operations(string body,string code)
    {
        var syntax=DeckParser.Parse("refuse\nV1 first 0 1\n.control\nsetplot new\n"+body+"\n.endc\n.end\n",collectDeclarations:true);
        var plan=RequestedAnalysis.Prepare(syntax);
        Assert.False(plan.Success);Assert.Empty(plan.Operations);
        Assert.Contains(plan.Diagnostics,d=>d.Code==code);
    }

    [RequestedNativeFact]
    public async Task Literal_loop_observes_actual_circuit_results_and_the_same_native_program()
    {
        var parent=Environment.GetEnvironmentVariable("SPICE_REQUESTED_ARTIFACTS")!;
        if(!Directory.Exists(parent))throw new DirectoryNotFoundException(parent);
        var folder=Path.Combine(parent,Guid.NewGuid().ToString("N"));Directory.CreateDirectory(folder);
        var syntax=DeckParser.Parse(Deck,collectDeclarations:true);
        foreach(var backend in File.Exists(Environment.GetEnvironmentVariable("SPICE_INTEL_HOST"))?new[]{"faer","intel"}:new[]{"faer"})
        {
            var plan=RequestedAnalysis.Prepare(syntax,backend:backend);
            Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
            var results=await RequestedAnalysis.ExecuteAsync(plan,new SimulationClient(Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE")!));
            Assert.All(results,r=>Assert.True(r.Success));
            var report=RequestedAnalysis.ExecuteOrderedReporting(syntax,plan,results);
            Assert.Empty(report.Diagnostics);Assert.Equal(0,report.ExitCode);
            Assert.Equal(new[]{"first","second","first","literal_success"},report.Output);
            await File.WriteAllTextAsync(Path.Combine(folder,backend+".json"),JsonSerializer.Serialize(new
                {output=report.Output,responses=results.SelectMany(r=>r.Points).Select(p=>p.Response!.Payload).ToArray()}));
        }
        var input=Path.Combine(folder,"literal.cir");var log=Path.Combine(folder,"ngspice.log");
        await File.WriteAllTextAsync(input,Deck+"\n");
        var start=new ProcessStartInfo(Environment.GetEnvironmentVariable("SPICE_CORPUS_NGSPICE")!){UseShellExecute=false,CreateNoWindow=true,WorkingDirectory=folder};
        foreach(var arg in new[]{"-b","-o",log,input})start.ArgumentList.Add(arg);
        using var process=Process.Start(start)!;
        try
        {
            using var timeout=new CancellationTokenSource(TimeSpan.FromSeconds(30));
            await process.WaitForExitAsync(timeout.Token);Assert.Equal(0,process.ExitCode);
            var text=await File.ReadAllTextAsync(log);
            Assert.Contains("literal_success",text);Assert.DoesNotContain("Error:",text,StringComparison.OrdinalIgnoreCase);
            Assert.DoesNotContain("not available",text,StringComparison.OrdinalIgnoreCase);
            Assert.Contains("first\nsecond\nfirst\nliteral_success",text.Replace("\r\n","\n"));
        }
        finally{if(!process.HasExited){process.Kill(true);await process.WaitForExitAsync();}}
    }
}
