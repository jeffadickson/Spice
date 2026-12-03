using System.Collections.Immutable;
using Simulator.Syntax;
namespace Simulator.Frontend;

// Generated whole-card metadata is evaluated once in the root parameter frame.
// This adapter owns numerical policy only; it does not scan netlist text.
internal static class RequestedTimeintPreparation
{
    internal sealed record Settings(double? Amps,double? Relative,double? MaxStep,bool Fixed,string? Method,
        ImmutableHashSet<int> Handled,BridgeDiagnostic? Error)
    {
        internal bool InactiveMethod {get;init;}
        internal int? ErrorOption {get;init;}
        internal ImmutableArray<double> Breakpoints {get;init;} = [];
    }
    internal static Settings Prepare(DeclarationCatalog catalog,bool transientOnly,bool hasLegacyAbstol,double temperatureCelsius,bool hasTransient)
    {
        var cards=catalog.Cards.Where(c=>!c.TimeintOptions.IsEmpty).ToArray();
        Settings Fail(string code,SourceRange range)=>new(null,null,null,false,null,[],new(code,range));
        if(cards.Length==0)return new(null,null,null,false,null,[],null);
        // A method-only declaration cannot affect a DC/AC-only program. Keep
        // that fact explicit; mixed programs, other dormant numerical settings
        // and unused subcircuit settings retain their conservative refusal.
        var inactive=!hasTransient&&cards.All(c=>c.ScopeId==0&&c.TimeintOptions.Length==1&&
            c.TimeintOptions[0].Name!.Equals("method",StringComparison.OrdinalIgnoreCase));
        if((!transientOnly&&!inactive)||cards.Any(c=>c.ScopeId!=0))return Fail("unsupported_timeint_scope",cards[0].Range);
        var environment=ParameterEvaluator.EvaluateAtTemperature(catalog,temperatureCelsius);
        var values=new Dictionary<string,double>(StringComparer.OrdinalIgnoreCase);
        var seen=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        string? method=null;
        foreach(var card in cards)foreach(var item in card.TimeintOptions)
        {
            var name=item.Name!;
            if(!seen.Add(name)||hasLegacyAbstol&&name.Equals("abstol",StringComparison.OrdinalIgnoreCase))
                return Fail("ambiguous_timeint_option",item.Range);
            if(name.Equals("method",StringComparison.OrdinalIgnoreCase))
            {
                // METHOD is a dialect selector, not a scalar expression. The
                // supported names reuse our existing BE-started trapezoidal
                // integrator; Gear, order and alternate error controllers do
                // not become implemented by recognizing this namespace.
                method=item.Value.Text.ToLowerInvariant() switch
                {
                    "trap" or "trapezoidal" or "7"=>"trapezoidal",
                    _=>null
                };
                if(method==null)return Fail("unsupported_timeint_method",item.Range);
                continue;
            }
            if(name.Equals("breakpoints",StringComparison.OrdinalIgnoreCase))continue;
            var evaluated=ParameterEvaluator.EvaluateValue(catalog,environment,item.Value);
            if(evaluated.Value is not {} value||!double.IsFinite(value)||(name.Equals("erroption",StringComparison.OrdinalIgnoreCase)?value is not (0 or 1):value<=0)
                ||name.Equals("conststep",StringComparison.OrdinalIgnoreCase)&&value!=1)
                return Fail("invalid_timeint_option",item.Range);
            values.Add(name,value);
        }
        double? Get(string key)=>values.TryGetValue(key,out var value)?value:null;
        if(Get("erroption")==1 && values.ContainsKey("conststep"))return Fail("conflicting_timeint_controllers",cards[0].Range);
        var points=ImmutableArray.CreateBuilder<double>();
        foreach(var point in cards.SelectMany(c=>c.TimeintBreakpoints))
        {
            var evaluated=ParameterEvaluator.EvaluateValue(catalog,environment,point);
            if(points.Count>=1024||evaluated.Value is not {} value||!double.IsFinite(value)||value<0||points.Count>0&&value<=points[^1])
                return Fail("invalid_timeint_breakpoints",point.Range);
            points.Add(value);
        }
        return new(Get("abstol"),Get("reltol"),Get("delmax"),values.ContainsKey("conststep"),inactive?null:method,
            cards.Select(c=>c.Range.Start).ToImmutableHashSet(),null){InactiveMethod=inactive,ErrorOption=Get("erroption") is {} errorOption?(int)errorOption:null,Breakpoints=points.ToImmutable()};
    }
}
