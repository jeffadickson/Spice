using System.Numerics;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Syntax.Tests;
public sealed class OrderedPlotBundleTests
{
    [Fact]
    public void Paired_results_keep_order_and_historical_scalar_identity()
    {
        var commands=DeckParser.Parse("bundle\n.control\nop\nop\nlet relative = op4.total / op2.total - 1\nif abs(relative) > 1e-6\nquit 1\nend\necho $curplot\n.endc\n.end",collectDeclarations:true).Declarations!.ControlBlocks.Single().Commands;
        var offsets=commands.Where(c=>c.Kind=="analysis").Select(c=>c.Range.Start).ToArray();
        ControlPlot[] Pair(double value)=>[new("op",new Dictionary<string,Complex[]>{{"density",[value,value]}}),new("op",new Dictionary<string,Complex[]>{{"total",[value]}})];
        var report=ControlVectorExecution.ExecutePlotBundles(commands,new Dictionary<int,IReadOnlyList<ControlPlot>>{{offsets[0],Pair(2)},{offsets[1],Pair(2)}});
        Assert.Equal("op4",Assert.Single(report.Output));
        Assert.Equal(0,Assert.Single(report.Locals["relative"]).Real);
        Assert.Null(report.ExitCode);
    }
    [Fact]
    public void Malformed_second_plot_refuses_before_any_borrowed_vector_changes()
    {
        var commands=DeckParser.Parse("bundle\n.control\nop\n.endc\n.end",collectDeclarations:true).Declarations!.ControlBlocks.Single().Commands;
        var at=commands.Single(c=>c.Kind=="analysis").Range.Start;var input=new Complex[]{2};
        var bundle=new ControlPlot[]{new("noise",new Dictionary<string,Complex[]>{{"density",input}}),new("noise",new Dictionary<string,Complex[]>{{"total",[double.NaN]}})};
        Assert.Throws<InvalidDataException>(()=>ControlVectorExecution.ExecutePlotBundles(commands,new Dictionary<int,IReadOnlyList<ControlPlot>>{{at,bundle}}));
        Assert.Equal(new Complex(2,0),input.Single());
    }}
