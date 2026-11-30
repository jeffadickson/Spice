using System.Globalization;
using Simulator.Client;
using Simulator.Syntax;
namespace Simulator.Frontend;

/// <summary>Bounded DC preparation retaining raw upstream model units and a distinct internal gate.</summary>
internal static class Bsim482Preparation
{
    internal static bool IsSelector(BoundInstance call)=>call.Target is {ModelFamily:"nmos" or "pmos"} model &&
        model.Parameters.Count(p=>string.Equals(p.Name,"level",StringComparison.OrdinalIgnoreCase))==1 &&
        double.TryParse(model.Parameters.Single(p=>string.Equals(p.Name,"level",StringComparison.OrdinalIgnoreCase)).Value.Text,NumberStyles.Float,CultureInfo.InvariantCulture,out var level)&&level is 14 or 54;

    internal static bool TryBind(DeclarationCatalog catalog,ParameterEvaluation environment,BoundInstance call,double temperature,out Bsim482Model? result)
    {
        result=null;
        if(!IsSelector(call)||call.Status!=BindingStatus.Bound||call.Target is not {} model||model.HasOpaqueModelTerms||call.Ports.Length!=4)return false;
        var modelValues=new Dictionary<string,double>(StringComparer.Ordinal);
        var instanceValues=new Dictionary<string,double>(StringComparer.Ordinal);
        foreach(var parameter in model.Parameters)
        {
            if(parameter.Name is not {} name)return false;
            if(name.Equals("level",StringComparison.OrdinalIgnoreCase))continue;
            if(ParameterEvaluator.EvaluateValue(catalog,environment,parameter.Value,model.ScopeId).Value is not {} value||!double.IsFinite(value)||!modelValues.TryAdd(name.ToLowerInvariant(),value))return false;
        }
        foreach(var parameter in call.Header.Parameters)
        {
            if(parameter.Name is not {} name||ParameterEvaluator.EvaluateValue(catalog,environment,parameter.Value,call.Header.ScopeId).Value is not {} value||!double.IsFinite(value)||!instanceValues.TryAdd(name.ToLowerInvariant(),value))return false;
        }
        if(!modelValues.TryGetValue("version",out var version)||version is not (4.8 or 4.82 or 4.83))return false;
        double Effective(string name,double fallback=0)=>instanceValues.GetValueOrDefault(name,modelValues.GetValueOrDefault(name,fallback));
        // Full ABI supports more nodes; this frontend slice deliberately admits
        // only no-series/no-body resistance and zero/one internal gate profiles.
        if(Effective("rdsmod")!=0||Effective("rbodymod")!=0||Effective("rsh")!=0||Effective("trnqsmod")!=0||Effective("acnqsmod")!=0||Effective("rgatemod") is not (0 or 1))return false;
        result=new(model.ModelFamily=="pmos"?-1:1,temperature,1e-12,modelValues,instanceValues,Effective("rgatemod")==1?["gate"]:[]);
        return true;
    }
}
