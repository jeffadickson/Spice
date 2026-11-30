using System.Collections.Immutable;
using Simulator.Syntax;
namespace Simulator.Frontend;

// Whole-card admission deliberately refuses unimplemented companions. The
// generated tree owns syntax; this adapter owns only a scoped numeric policy.
internal static class RequestedNonlinTransientPreparation
{
    internal sealed record Settings(double? Bound,ImmutableHashSet<int> Handled,BridgeDiagnostic? Error);
    internal static Settings Prepare(DeclarationCatalog catalog,bool hasTransient,double temperature)
    {
        var cards=catalog.Cards.Where(c=>!c.NonlinTransientOptions.IsEmpty).ToArray();
        Settings Fail(string code,SourceRange range)=>new(null,[],new(code,range));
        if(cards.Length==0)return new(null,[],null);
        if(!hasTransient||cards.Any(c=>c.ScopeId!=0||catalog.ControlBlocks.Any(b=>
            c.Range.Start>=b.Range.Start&&(long)c.Range.Start<(long)b.Range.Start+b.Range.Length)))
            return Fail("unsupported_nonlin_tran_scope",cards[0].Range);
        var environment=ParameterEvaluator.EvaluateAtTemperature(catalog,temperature);
        double? bound=null;
        foreach(var card in cards)foreach(var item in card.NonlinTransientOptions)
        {
            if(!string.Equals(item.Name,"rhstol",StringComparison.OrdinalIgnoreCase))
                return Fail("unsupported_nonlin_tran_option",item.Range);
            if(bound!=null)return Fail("ambiguous_nonlin_tran_rhstol",item.Range);
            var evaluated=ParameterEvaluator.EvaluateValue(catalog,environment,item.Value);
            if(evaluated.Value is not {} value||!double.IsFinite(value)||value<=0)
                return Fail("invalid_nonlin_tran_rhstol",item.Range);
            bound=value;
        }
        return new(bound,cards.Select(c=>c.Range.Start).ToImmutableHashSet(),null);
    }
}
