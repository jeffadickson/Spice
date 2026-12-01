using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;
public sealed class ExpandedElementTests
{
    private static string Deck(int count,bool voltage=false)=>"Elements\n"+string.Join('\n',Enumerable.Range(0,count).Select(i=>voltage?$"V{i} in 0 1":$"R{i} in 0 1k"))+"\n.op\n.end\n";
    [Theory][InlineData(1025)][InlineData(2048)]
    public void Larger_element_cardinality_does_not_require_more_nodes(int count)
    {var result=OperatingPointBridge.Lower(DeckParser.Parse(Deck(count),collectDeclarations:true));Assert.True(result.Success,string.Join(',',result.Diagnostics.Select(d=>d.Code)));Assert.Equal(2,result.Request!.Circuit.Nodes.Length);Assert.Equal(count,result.Request.Circuit.Elements.Length);}
    [Fact]
    public void Element_and_joint_matrix_limits_still_refuse_atomically()
    {
        var result=OperatingPointBridge.Lower(DeckParser.Parse(Deck(2049),collectDeclarations:true));Assert.False(result.Success);Assert.Null(result.Request);
        result=OperatingPointBridge.Lower(DeckParser.Parse(Deck(1535,true),collectDeclarations:true));Assert.False(result.Success);Assert.Contains(result.Diagnostics,d=>d.Code=="matrix_budget");Assert.Null(result.Request);
    }
}
