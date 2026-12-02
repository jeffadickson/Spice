using Simulator.Client;
using Simulator.Syntax;
namespace Simulator.Frontend;

/// <summary>Exact positive-R/C, nonnegative-L uniform line profile with no leakage; dynamic history remains unavailable.</summary>
internal static class LtraPreparation
{
    internal static bool TryBind(DeclarationCatalog catalog,ParameterEvaluation environment,BoundInstance call,out LtraModel? result)
    {
        result=null;
        if(call.Status!=BindingStatus.Bound||call.Header.Family!="O"||call.Ports.Length!=4||call.Target is not {ModelFamily:"ltra",HasOpaqueModelTerms:false} model||!call.Header.Parameters.IsEmpty)return false;
        var values=new Dictionary<string,double>(StringComparer.OrdinalIgnoreCase);
        foreach(var parameter in model.Parameters)
        {
            if(parameter.Name is not {} name||name.ToLowerInvariant() is not ("r" or "l" or "c" or "len" or "g")||
                ParameterEvaluator.EvaluateValue(catalog,environment,parameter.Value,model.ScopeId).Value is not {} value||
                !double.IsFinite(value)||!values.TryAdd(name,value))return false;
        }
        // Missing required physics is unknown, never silently replaced by zero.
        if(!values.TryGetValue("r",out var r)||!values.TryGetValue("c",out var c)||!values.TryGetValue("len",out var length))return false;
        var l=values.GetValueOrDefault("l");
        if(r<=0||c<=0||length<=0||l<0||values.GetValueOrDefault("g")!=0||
            !double.IsFinite(r*length)||!double.IsFinite(l*length)||!double.IsFinite(c*length)||
            !double.IsFinite(1/(r*length))||r*length==0||c*length==0)return false;
        result=new(r,l,c,length);return true;
    }
}
