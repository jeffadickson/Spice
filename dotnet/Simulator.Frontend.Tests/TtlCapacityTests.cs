using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;
/// <summary>Measured composition exceeds the old envelope while still fitting the established CPU matrix size.</summary>
public sealed class TtlCapacityTests
{
    [Theory][InlineData(1024,1023)][InlineData(2,4096)]
    public void Independently_admitted_counts_do_not_require_a_larger_matrix(int nodes,int elements)
    {
        var text="Capacity\n"+string.Join('\n',Enumerable.Range(0,elements).Select(i=>$"R{i} n{(i%(nodes-1))+1} 0 1k"))+"\n.op\n.end\n";
        var result=OperatingPointBridge.Lower(DeckParser.Parse(text,collectDeclarations:true));
        Assert.True(result.Success,string.Join(',',result.Diagnostics.Select(d=>d.Code)));Assert.Equal(nodes,result.Request!.Circuit.Nodes.Length);Assert.Equal(elements,result.Request.Circuit.Elements.Length);
    }
}
