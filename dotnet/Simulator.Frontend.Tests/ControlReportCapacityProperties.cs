using FsCheck;
using FsCheck.Xunit;
using Simulator.Syntax;
namespace Simulator.Frontend.Tests;
/// <summary>Changing admitted input and loop cardinalities cannot drop iterations or mutate physical data.</summary>
public sealed class ControlReportCapacityProperties
{
    [Property(MaxTest=32,Replay="8131,2026120103")]
    public bool Larger_reports_preserve_each_iteration_and_borrowed_input(PositiveInt sample)
    {
        var loops=65+sample.Get%192;var count=257+sample.Get%768;
        var syntax=DeckParser.Parse($"Report\n.control\nlet total_count=0\nlet items=vector({loops})\nforeach n $&items\nlet total_count=total_count+1\nend\n.endc\n.end\n",collectDeclarations:true);
        var inputs=Enumerable.Range(0,count).ToDictionary(i=>$"v(n{i})",i=>new[]{42d});
        var report=ControlVectorExecution.Execute(syntax.Declarations!.ControlBlocks[0].Commands,inputs);
        return report.Locals["total_count"].SequenceEqual(new[]{(double)loops})&&inputs.Values.All(v=>v.SequenceEqual(new[]{42d}));
    }
}
