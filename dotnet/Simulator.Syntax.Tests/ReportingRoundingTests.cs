using System.Numerics;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Syntax.Tests;

public sealed class ReportingRoundingTests
{
    private static ControlCommandSyntax[] Commands(string body)=>DeckParser.Parse(
        "rounding\n.control\n"+body+"\n.endc\n.end\n",collectDeclarations:true).Declarations!.ControlBlocks.Single().Commands.ToArray();

    [Fact]
    public void Rounding_uses_original_numeric_loops_and_dotted_terminal_templates()
    {
        var commands=Commands("op\nlet tests = vector(2)\nforeach n $&tests\nset n_id = \"x{$n}_t.id\"\nlet rounded = nint(v($n_id))\nprint rounded\nend");
        Assert.All(commands,c=>Assert.Null(c.Diagnostic));
        var report=ControlVectorExecution.Execute(commands,new Dictionary<string,double[]>
            {["v(x0_t.id)"]=[1.5],["v(x1_t.id)"]=[-2.5]},activateAtAnalysis:true);
        Assert.Empty(report.Diagnostics);Assert.Equal(new[]{"rounded = 2","rounded = -2"},report.Output);
    }

    [Theory]
    [InlineData("floor",-1.2,-2)]
    [InlineData("ceil",-1.2,-1)]
    [InlineData("nint",2.5,2)]
    [InlineData("nint",1.5,2)]
    [InlineData("nint",-1.5,-2)]
    public void Real_rounding_keeps_distinct_direction_and_half_tie_conventions(string operation,double value,double expected)
    {
        var report=ControlVectorExecution.ExecuteComplex(Commands("let rounded = "+operation+"(sample)"),
            new Dictionary<string,Complex[]>{["sample"]=[value]});
        Assert.Equal(expected,report.Locals["rounded"][0].Real);
    }

    [Fact]
    public void Nearest_even_rounds_each_complex_reporting_component()
    {
        var report=ControlVectorExecution.ExecuteComplex(Commands("let rounded=nint(sample)"),
            new Dictionary<string,Complex[]>{["sample"]=[new(2.5,-1.5)]});
        Assert.Equal(new ControlComplexValue(2,-2),report.Locals["rounded"][0]);
    }
}
