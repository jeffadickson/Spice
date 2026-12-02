using System.Collections.Immutable;
using Simulator.Syntax;
namespace Simulator.Frontend;

// Evaluate seconds once in the same root parameter frame as the analysis.
// Exact event endpoints and the reporting subset are distinct from raw storage.
internal static class RequestedOutputPoints
{
    internal sealed record Settings(ImmutableArray<double> Times,ImmutableHashSet<int> Handled,BridgeDiagnostic? Error);
    internal static Settings Prepare(DeclarationCatalog catalog,bool transientOnly,double temperature)
    {
        var cards=catalog.Cards.Where(c=>!c.OutputTimePoints.IsEmpty).ToArray();
        if(cards.Length==0)return new([],[],null);
        var card=cards[0];Settings Fail(string code,SourceRange range)=>new([],[],new(code,range));
        if(cards.Length!=1||card.ScopeId!=0||!transientOnly)return Fail("unsupported_output_timepoint_scope",card.Range);
        if(card.OutputTimePoints.Length>1024)return Fail("output_timepoint_budget",card.Range);
        var environment=ParameterEvaluator.EvaluateAtTemperature(catalog,temperature);
        var times=ImmutableArray.CreateBuilder<double>();
        foreach(var point in card.OutputTimePoints)
        {
            var result=ParameterEvaluator.EvaluateValue(catalog,environment,point);
            if(result.Value is not {} value||!double.IsFinite(value)||value<0||times.Count>0&&value<=times[^1])
                return Fail("invalid_output_timepoints",point.Range);
            times.Add(value);
        }
        return new(times.ToImmutable(),[card.Range.Start],null);
    }
}
