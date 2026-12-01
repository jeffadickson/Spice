using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;
/// <summary>The managed preparation boundary must match the native serialized node contract.</summary>
public sealed class NodeCapacityTests
{
    private static string Deck(int count)=>"Node capacity\n"+string.Join('\n',Enumerable.Range(1,count-1).Select(i=>$"R{i} n{i} 0 1k"))+"\n.op\n.end\n";
    [Theory]
    [InlineData(129)][InlineData(256)][InlineData(511)][InlineData(512)][InlineData(1023)][InlineData(1024)]
    public void Default_preparation_admits_every_node_through_inclusive_limit(int count)
    {
        var result=OperatingPointBridge.Lower(DeckParser.Parse(Deck(count),collectDeclarations:true));
        Assert.True(result.Success,string.Join(',',result.Diagnostics.Select(d=>d.Code)));
        Assert.Equal(count,result.Request!.Circuit.Nodes.Length);
    }
    [Fact]
    public void Extra_node_refuses_atomically_and_caller_may_keep_a_tighter_limit()
    {
        var syntax=DeckParser.Parse(Deck(1025),collectDeclarations:true);
        var result=OperatingPointBridge.Lower(syntax);
        Assert.False(result.Success);Assert.Null(result.Request);Assert.Contains(result.Diagnostics,d=>d.Code=="node_budget");
        result=OperatingPointBridge.Lower(DeckParser.Parse(Deck(129),collectDeclarations:true),new(MaxNodes:128));
        Assert.False(result.Success);Assert.Contains(result.Diagnostics,d=>d.Code=="node_budget");
    }
    [Fact]
    public void Limits_above_the_native_contract_are_invalid_before_lowering()
        =>Assert.Throws<ArgumentOutOfRangeException>(()=>OperatingPointBridge.Lower(DeckParser.Parse(Deck(2),collectDeclarations:true),new(MaxNodes:1025)));
}
