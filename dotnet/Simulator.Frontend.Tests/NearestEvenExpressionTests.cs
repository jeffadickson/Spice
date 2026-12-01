using Simulator.Client;
using Simulator.Syntax;
using System.Text.Json;
using Xunit;
namespace Simulator.Frontend.Tests;

public sealed class NearestEvenExpressionTests
{
    [Fact]
    public void Nearest_even_is_a_typed_dynamic_source_not_an_input_constant()
    {
        var syntax=DeckParser.Parse("rounding\nV1 input 0 2.5\nB1 out 0 V=nint(v(input))\nR1 out 0 1k\n.op\n.end\n",collectDeclarations:true);
        var plan=RequestedAnalysis.Prepare(syntax);
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        var source=Assert.Single(plan.Operations[0].Requests[0].Circuit.Elements.OfType<BehavioralVoltage>());
        Assert.NotEqual(source.Cp,source.Cn);
        using var json=JsonDocument.Parse(JsonSerializer.Serialize(source.Expression,WireFormat.Options));
        Assert.Equal("nearest_even",json.RootElement.GetProperty("op").GetString());
        Assert.Equal(source.Expression,JsonSerializer.Deserialize<BoundedExpression>(json.RootElement.GetRawText(),WireFormat.Options));
    }

    [Fact]
    public void Pure_time_rounding_remains_refused_without_a_breakpoint_contract()
    {
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse("time corner\nB1 out 0 V=nint(time)\nR1 out 0 1k\n.tran .1 1\n.end\n",collectDeclarations:true));
        Assert.False(plan.Success);Assert.Empty(plan.Operations);
    }

    [RequestedNativeFact]
    public async Task Hierarchical_rounding_reports_real_internal_nodes_on_CPU_and_actual_Intel()
    {
        var parent=Environment.GetEnvironmentVariable("SPICE_REQUESTED_ARTIFACTS")!;
        if(!Directory.Exists(parent))throw new DirectoryNotFoundException(parent);
        var directory=Path.Combine(parent,Guid.NewGuid().ToString("N"));Directory.CreateDirectory(directory);
        foreach(var named in new[]{false,true})
        foreach(var backend in File.Exists(Environment.GetEnvironmentVariable("SPICE_INTEL_HOST"))?new[]{"lu","faer","intel"}:new[]{"lu","faer"})
        {
            var text="hierarchy\n.subckt rounded out\nV1 input 0 2.5\nB1 out 0 V=nint(v(input))\n.ends\nX1 out rounded\nR1 out 0 1k\n.control\n"+
                (named?"setplot new\n":"")+"op\nif v(x1.input) ne 2.5\nquit 1\nend\nif v(out) ne 2\nquit 1\nend\necho rounded_success\nquit 0\n.endc\n.end\n";
            var syntax=DeckParser.Parse(text,collectDeclarations:true);
            var plan=RequestedAnalysis.Prepare(syntax,backend:backend);
            Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
            var results=await RequestedAnalysis.ExecuteAsync(plan,new SimulationClient(Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE")!));
            Assert.All(results,r=>Assert.True(r.Success));
            var responses=results.SelectMany(r=>r.Points).Select(p=>p.Response!).ToArray();
            var report=named?RequestedAnalysis.ExecuteOrderedReporting(syntax,plan,results):null;
            var real=named?null:RequestedAnalysis.ExecuteTerminalReporting(syntax,plan,responses);
            Assert.Empty(named?report!.Diagnostics:real!.Diagnostics);
            Assert.Equal(0,named?report!.ExitCode:real!.ExitCode);
            Assert.Equal("rounded_success",Assert.Single(named?report!.Output:real!.Output));
            await File.WriteAllTextAsync(Path.Combine(directory,backend+"-"+named+".json"),JsonSerializer.Serialize(
                responses.Select(p=>p.Payload).ToArray()));
        }
    }
}
