using Simulator.Client;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;
public sealed class TimeintErrorOptionTests
{
    private static RequestedAnalysisPlan Prepare(string options)=>RequestedAnalysis.Prepare(DeckParser.Parse("error policy\nVOFF A 0 2\nVEXP 1 A exp(0 5 0 1ms 1s)\nR1 1 2 1\nC1 2 0 1\n.tran 1ms 5ms\n.print tran v(1)\n"+options+"\n.end\n",collectDeclarations:true));
    [Fact]
    public void OriginalErrorOptionAndBreakpointsReachDistinctTypedControllerAndEvents()
    {
        var result=Prepare(".options timeint erroption=1 breakpoints=1ms,2ms,3ms,4ms");
        Assert.True(result.Success,string.Join(',',result.Diagnostics.Select(d=>d.Code)));
        var operation=Assert.Single(result.Operations);var request=Assert.Single(operation.Requests);var options=Assert.IsType<TransientConfigured>(request.Analysis).Options;
        Assert.Null(options.Adaptive);Assert.Equal(new[]{.001,.002,.003,.004},options.BreakpointsS);
        Assert.Empty(operation.OutputTimePointsS);
        var json=System.Text.Json.JsonSerializer.Serialize(request,WireFormat.Options);
        Assert.Contains("\"iteration_control\":\"xyce710_linear\"",json);
    }
    [Theory]
    [InlineData("erroption=2")][InlineData("erroption=-1")][InlineData("erroption=.5")]
    [InlineData("erroption=1 erroption=0")][InlineData("erroption=1 unknown=1")]
    [InlineData("erroption=1 conststep=1")][InlineData("erroption=1 breakpoints=1ms,,2ms")]
    [InlineData("erroption=1 breakpoints=2ms,1ms")][InlineData("erroption=1 breakpoints=1ms,1ms")]
    [InlineData("erroption=1 breakpoints=-1ms,2ms")][InlineData("erroption=1 breakpoints=1ms,6ms")]
    public void InvalidOrConflictingPolicyCannotPublishPartialOperations(string option)
    {
        var result=Prepare(".options timeint "+option);Assert.False(result.Success);Assert.Empty(result.Operations);
    }
    [FsCheck.Xunit.Property(MaxTest=64,Replay="9861,2026120301")]
    public void RootParameterSecondsAndCompanionOrderDoNotChangeEvents(FsCheck.PositiveInt value)
    {
        var ms=1+value.Get%100;var stop=5*ms;var text=$"evaluated events\n.param tick={ms}ms\nV1 in 0 2\nR1 in out 1\nC1 out 0 1\n.options timeint breakpoints={{tick}},{{2*tick}},{{3*tick}},{{4*tick}} erroption=1\n.tran {ms}ms {stop}ms\n.end\n";
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(text,collectDeclarations:true));Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));var options=Assert.IsType<TransientConfigured>(Assert.Single(Assert.Single(plan.Operations).Requests).Analysis).Options;
        Assert.Equal(4,options.BreakpointsS!.Length);for(var i=0;i<4;i++)Assert.InRange(Math.Abs(options.BreakpointsS[i]-(i+1)*ms*0.001),0,1e-15);
    }}