using System.Globalization;
using Simulator.Client;
using Simulator.Syntax;
namespace Simulator.Frontend;
/// <summary>Bounded LEVEL4 VBIC preparation; internal layout follows the pinned native setup.</summary>
internal static class VbicPreparation
{
    internal static bool IsSelector(BoundInstance call)=>call.Target is {ModelFamily:"npn" or "pnp"} model&&
        model.Parameters.Count(p=>string.Equals(p.Name,"level",StringComparison.OrdinalIgnoreCase))==1&&
        double.TryParse(model.Parameters.Single(p=>string.Equals(p.Name,"level",StringComparison.OrdinalIgnoreCase)).Value.Text,NumberStyles.Float,CultureInfo.InvariantCulture,out var level)&&level==4;
    internal static bool TryBind(DeclarationCatalog catalog,ParameterEvaluation environment,BoundInstance call,double temperature,out VbicModel? result)
    {
        result=null;if(!IsSelector(call)||call.Status!=BindingStatus.Bound||call.Target is not {} model||model.HasOpaqueModelTerms||call.Ports.Length is not(3 or 4))return false;
        var modelValues=new Dictionary<string,double>(StringComparer.Ordinal);var instanceValues=new Dictionary<string,double>(StringComparer.Ordinal);
        foreach(var parameter in model.Parameters){if(parameter.Name is not {} name)return false;if(name.Equals("level",StringComparison.OrdinalIgnoreCase))continue;
            if(ParameterEvaluator.EvaluateValue(catalog,environment,parameter.Value,model.ScopeId).Value is not {} value||!double.IsFinite(value)||!modelValues.TryAdd(name.ToLowerInvariant(),value))return false;}
        foreach(var parameter in call.Header.Parameters){if(parameter.Name is not {} name||name.Equals("off",StringComparison.OrdinalIgnoreCase)||name.Equals("ic",StringComparison.OrdinalIgnoreCase))return false;
            if(ParameterEvaluator.EvaluateValue(catalog,environment,parameter.Value,call.Header.ScopeId).Value is not {} value||!double.IsFinite(value)||!instanceValues.TryAdd(name.ToLowerInvariant(),value))return false;}
        // The native owner validates the complete scalar catalog and exact topology.
        // These selectors mirror upstream setup, not an electrical model approximation.
        var internals=new List<string>();foreach(var (parameter,node) in new[]{("rcx","collector"),("rbx","base"),("re","emitter"),("rs","substrate")}){
            var resistance=modelValues.GetValueOrDefault(parameter);if(resistance<0)return false;if(resistance!=0)internals.Add(node);}
        internals.AddRange(["collCI","baseBP","baseBI"]);
        var delay=modelValues.GetValueOrDefault("td");if(delay<0)return false;if(delay>0)internals.AddRange(["xf1","xf2"]);
        result=new(model.ModelFamily=="pnp"?-1:1,temperature,1e-12,modelValues,instanceValues,internals.ToArray());return true;
    }
}
