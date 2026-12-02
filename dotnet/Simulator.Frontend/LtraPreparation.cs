using Simulator.Client;
using Simulator.Syntax;
namespace Simulator.Frontend;

/// <summary>Exact positive-R/C, nonnegative-L uniform line profile with no leakage; configured RLC history controls are explicitly qualified.</summary>
internal static class LtraPreparation
{
    internal static bool TryBind(DeclarationCatalog catalog,ParameterEvaluation environment,BoundInstance call,out LtraModel? result,out LtraHistoryControls? controls)
    {
        result=null;controls=null;
        if(call.Status!=BindingStatus.Bound||call.Header.Family!="O"||call.Ports.Length!=4||call.Target is not {ModelFamily:"ltra",HasNonFlagModelTerms:false} model||!call.Header.Parameters.IsEmpty)return false;
        var values=new Dictionary<string,double>(StringComparer.OrdinalIgnoreCase);
        foreach(var parameter in model.Parameters)
        {
            if(parameter.Name is not {} name||name.ToLowerInvariant() is not ("r" or "l" or "c" or "len" or "g" or "rel" or "abs" or "compactrel" or "compactabs")||
                ParameterEvaluator.EvaluateValue(catalog,environment,parameter.Value,model.ScopeId).Value is not {} value||
                !double.IsFinite(value)||!values.TryAdd(name,value))return false;
        }
        var flags=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach(var flag in model.ModelFlags)
            if(!flag.Text.Equals("steplimit",StringComparison.OrdinalIgnoreCase)||!flags.Add(flag.Text))return false;
        // This first profile qualifies native defaults plus the exact original-deck
        // compact absolute tolerance. Other policies require independent evidence.
        var rel=values.GetValueOrDefault("rel",1);var abs=values.GetValueOrDefault("abs",1);
        var compactRel=values.GetValueOrDefault("compactrel",1e-3);var compactAbs=values.GetValueOrDefault("compactabs",1e-12);
        if(rel!=1||abs!=1||compactRel!=1e-3||compactAbs is not (1e-12 or 1e-14))return false;
        if(flags.Count!=0||values.Keys.Any(k=>k.Equals("rel",StringComparison.OrdinalIgnoreCase)||k.Equals("abs",StringComparison.OrdinalIgnoreCase)||k.StartsWith("compact",StringComparison.OrdinalIgnoreCase)))
            controls=new(rel,abs,compactRel,compactAbs);
        // Missing required physics is unknown, never silently replaced by zero.
        if(!values.TryGetValue("r",out var r)||!values.TryGetValue("c",out var c)||!values.TryGetValue("len",out var length))return false;
        var l=values.GetValueOrDefault("l");
        if(r<=0||c<=0||length<=0||l<0||values.GetValueOrDefault("g")!=0||
            !double.IsFinite(r*length)||!double.IsFinite(l*length)||!double.IsFinite(c*length)||
            !double.IsFinite(1/(r*length))||r*length==0||c*length==0)return false;
        result=new(r,l,c,length);return true;
    }
}
