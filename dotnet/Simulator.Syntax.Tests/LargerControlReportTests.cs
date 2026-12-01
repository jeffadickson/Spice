using System.Numerics;
using Xunit;
namespace Simulator.Syntax.Tests;
/// <summary>Reporting cardinality is independently bounded from physical circuit size and loop length.</summary>
public sealed class LargerControlReportTests
{
    private static IReadOnlyList<ControlCommandSyntax> Commands(string body)=>Assert.Single(DeckParser.Parse("Report\nV1 a 0 1\n.control\n"+body+"\n.endc\n.end\n",collectDeclarations:true).Declarations!.ControlBlocks).Commands;
    private static Dictionary<string,double[]> Inputs(int count)=>Enumerable.Range(0,count).ToDictionary(i=>$"v(n{i})",i=>new[]{42d});
    [Theory]
    [InlineData(257)][InlineData(512)][InlineData(1024)][InlineData(1090)][InlineData(2048)]
    public void Real_reporting_retains_more_than_256_physical_vectors(int count)
    {
        var inputs=Inputs(count);var result=ControlVectorExecution.Execute(Commands("print v(n0)"),inputs);
        Assert.Equal("v(n0) = 42",Assert.Single(result.Output));Assert.All(inputs.Values,v=>Assert.Equal(42,v[0]));
    }
    [Fact]
    public void Real_and_complex_input_cardinality_above_2048_refuses()
    {
        var inputs=Inputs(2049);var commands=Commands("print v(n0)");
        Assert.Throws<InvalidDataException>(()=>ControlVectorExecution.Execute(commands,inputs));
        Assert.Throws<InvalidDataException>(()=>ControlVectorExecution.ExecuteComplex(commands,inputs.ToDictionary(p=>p.Key,p=>new[]{new Complex(42,0)})));
    }
    [Fact]
    public void Immutable_plot_snapshot_admits_2048_vectors_without_changing_values()
    {
        var commands=Commands("op\nprint v(n0)");
        var data=Inputs(2048).ToDictionary(p=>p.Key,p=>new[]{new Complex(42,0)});
        var plots=new Dictionary<int,IReadOnlyDictionary<string,Complex[]>>{[commands[0].Range.Start]=data};
        Assert.Equal("v(n0) = 42",Assert.Single(ControlVectorExecution.ExecutePlots(commands,plots).Output));
        Assert.All(data.Values,v=>Assert.Equal(new Complex(42,0),v[0]));
    }
    [Theory]
    [InlineData(65)][InlineData(118)][InlineData(256)]
    public void Foreach_visits_every_admitted_item_once(int count)
    {
        var result=ControlVectorExecution.Execute(Commands($"let tests=vector({count})\nlet total_count=0\nforeach n $&tests\nlet total_count=total_count+1\nend"),new Dictionary<string,double[]>());
        Assert.Equal((double)count,Assert.Single(result.Locals["total_count"]));
    }
    [Fact]
    public void Extra_loop_item_and_original_program_length_guard_still_refuse()
    {
        Assert.Throws<InvalidDataException>(()=>ControlVectorExecution.Execute(Commands("let tests=vector(257)\nforeach n $&tests\necho item\nend"),new Dictionary<string,double[]>()));
        var command=Commands("let a=1")[0];
        Assert.Throws<InvalidDataException>(()=>ControlVectorExecution.Execute(Enumerable.Repeat(command,257),new Dictionary<string,double[]>()));
    }
}
