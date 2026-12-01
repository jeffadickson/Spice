using System.Diagnostics;
using Simulator.Client;
using Simulator.Syntax;
using Xunit;

namespace Simulator.Frontend.Tests;

public sealed class NamedControlFrontendTests
{
    internal const string Deck="""
        named plot qualification
        V1 out 0 1
        R1 out 0 1k
        .control
        setplot new
        set gold = $curplot
        let golden = 42
        op
        set local_op = $curplot
        let saved = v(out)
        dc V1 2 2 1
        let saved = v(out)
        if saved ne 2
          quit 1
        end
        strcmp __different $curplot $local_op
        if $__different = 0
          quit 1
        end
        setplot $local_op
        strcmp __same $curplot $local_op
        if $__same ne 0
          quit 1
        end
        if saved ne 1
          quit 1
        end
        if unknown1.golden ne 42
          quit 1
        end
        echo $curplot
        unlet saved
        setplot dc1
        if saved ne 2
          quit 1
        end
        unlet saved
        echo $curplot
        echo named_success
        quit 0
        .endc
        .end
        """;

    [Fact]
    public void Named_reporting_prepares_every_original_dispatch_without_omissions()
    {
        var syntax=DeckParser.Parse(Deck,collectDeclarations:true);
        var plan=RequestedAnalysis.Prepare(syntax,backend:"faer");
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        Assert.Equal("ordered_direct_commands",plan.ControlProfile);
        Assert.Equal(new[]{"op","dc"},plan.Operations.Select(o=>o.Kind));
        Assert.All(plan.Operations,o=>Assert.NotNull(o.ControlOrigin));
    }

    [Fact]
    public void Bookmark_without_explicit_setplot_still_uses_source_identified_ordered_execution()
    {
        var syntax=DeckParser.Parse("implicit const\nV1 out 0 1\nR1 out 0 1k\n.control\nset gold = $curplot\nop\nstrcmp __flag $curplot $gold\n.endc\n.end\n",collectDeclarations:true);
        var plan=RequestedAnalysis.Prepare(syntax);
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        Assert.Equal("ordered_direct_commands",plan.ControlProfile);
        Assert.Single(plan.Operations);
    }

    [Theory]
    [InlineData("setplot new\nset gold = $missing\nop","unknown_control_variable:missing")]
    [InlineData("op\nif 1\nset gold = $curplot\nend","unsupported_conditional_plot_bookmark")]
    public void Unresolved_or_path_dependent_bookmarks_refuse_the_whole_plan(string body,string code)
    {
        var syntax=DeckParser.Parse("refuse\nV1 out 0 1\n.control\n"+body+"\n.endc\n.end\n",collectDeclarations:true);
        var plan=RequestedAnalysis.Prepare(syntax);
        Assert.False(plan.Success);Assert.Empty(plan.Operations);
        Assert.Contains(plan.Diagnostics,d=>d.Code==code);
    }

    [Theory]
    [InlineData("op\nsetplot missing","unknown_control_plot:missing")]
    [InlineData("op\nsetplot $missing","unsupported_plot_selection_variable")]
    [InlineData("op\nif 1\nsetplot new\nend","unsupported_conditional_plot_creation")]
    [InlineData("op\nif 1\nsetplot op1\nend","unsupported_conditional_plot_selection")]
    public void Unqualified_selection_has_no_partial_physical_plan(string body,string error)
    {
        var syntax=DeckParser.Parse("refuse\nV1 out 0 1\n.control\n"+body+"\n.endc\n.end\n",collectDeclarations:true);
        var plan=RequestedAnalysis.Prepare(syntax);
        Assert.False(plan.Success);Assert.Empty(plan.Operations);
        Assert.Contains(plan.Diagnostics,d=>d.Code==error);
    }

    [Fact]
    public void Identical_local_names_can_be_unlet_independently_in_distinct_plots()
    {
        var syntax=DeckParser.Parse("locals\nV1 out 0 1\n.control\nop\nlet x=1\nop\nlet x=2\nsetplot op1\nunlet x\nsetplot op2\nunlet x\n.endc\n.end\n",collectDeclarations:true);
        var plan=RequestedAnalysis.Prepare(syntax);
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        var plots=plan.Operations.ToDictionary(o=>o.ControlOrigin!.CommandRange.Start,
            _=>(IReadOnlyDictionary<string,System.Numerics.Complex[]>)new Dictionary<string,System.Numerics.Complex[]>());
        var report=ControlVectorExecution.ExecutePlots(syntax.Declarations!.ControlBlocks.Single().Commands,plots);
        Assert.Empty(report.Diagnostics);Assert.DoesNotContain("x",report.Locals.Keys);
    }

    [RequestedNativeFact]
    public async Task Named_reporting_runs_on_real_solvers_and_the_unmodified_ngspice_control_program()
    {
        var parent=Environment.GetEnvironmentVariable("SPICE_REQUESTED_ARTIFACTS")!;
        if(!Directory.Exists(parent))throw new DirectoryNotFoundException(parent);
        var folder=Path.Combine(parent,Guid.NewGuid().ToString("N"));Directory.CreateDirectory(folder);
        var input=Path.Combine(folder,"named.cir");var log=Path.Combine(folder,"ngspice.log");
        await File.WriteAllTextAsync(input,Deck+"\n");
        var syntax=DeckParser.Parse(Deck,collectDeclarations:true);
        var backends=File.Exists(Environment.GetEnvironmentVariable("SPICE_INTEL_HOST"))?new[]{"faer","intel"}:new[]{"faer"};
        foreach(var backend in backends)
        {
            var plan=RequestedAnalysis.Prepare(syntax,backend:backend);
            Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
            var results=await RequestedAnalysis.ExecuteAsync(plan,new SimulationClient(Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE")!));
            Assert.Equal(2,results.Length);Assert.All(results,r=>Assert.True(r.Success));
            var report=RequestedAnalysis.ExecuteOrderedReporting(syntax,plan,results);
            Assert.Empty(report.Diagnostics);Assert.Equal(0,report.ExitCode);
            Assert.Equal(new[]{"op1","dc1","named_success"},report.Output);
            // Retain the native manifests, rather than treating a passing test
            // name as evidence of the actual provider and physical results.
            await File.WriteAllTextAsync(Path.Combine(folder,backend+".json"),System.Text.Json.JsonSerializer.Serialize(new
            {
                backend,output=report.Output,exit_code=report.ExitCode,diagnostics=report.Diagnostics,
                responses=results.SelectMany(r=>r.Points).Select(p=>p.Response!.Payload).ToArray()
            }));
        }
        var start=new ProcessStartInfo(Environment.GetEnvironmentVariable("SPICE_CORPUS_NGSPICE")!){UseShellExecute=false,CreateNoWindow=true,WorkingDirectory=folder};
        foreach(var argument in new[]{"-b","-o",log,input})start.ArgumentList.Add(argument);
        using var process=Process.Start(start)!;
        try
        {
            using var timeout=new CancellationTokenSource(TimeSpan.FromSeconds(30));
            await process.WaitForExitAsync(timeout.Token);Assert.Equal(0,process.ExitCode);
            var text=await File.ReadAllTextAsync(log);
            Assert.Contains("op1",text);Assert.Contains("dc1",text);
            Assert.Contains("named_success",text);
            Assert.DoesNotContain("Error:",text,StringComparison.OrdinalIgnoreCase);
            Assert.DoesNotContain("not available",text,StringComparison.OrdinalIgnoreCase);
        }
        finally {if(!process.HasExited)process.Kill(entireProcessTree:true);}
    }
}
