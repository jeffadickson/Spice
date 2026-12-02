using System.Globalization;
using Simulator.Client;
using Simulator.Syntax;
namespace Simulator.Frontend;

/// <summary>Pinned level4 scalar preparation. Native micrometre model units are
/// preserved; instance W/L are metres. Series resistance retains private nodes.</summary>
internal static class Bsim1Preparation
{
    // Scalar input catalog of pinned ngspice e8285746 b1.c; native owner validates
    // these names/kinds again. Vector IC and dynamic analysis are not admitted.
    private static readonly HashSet<string> ModelNames=new("vfb lvfb wvfb phi lphi wphi k1 lk1 wk1 k2 lk2 wk2 eta leta weta x2e lx2e wx2e x3e lx3e wx3e dl dw muz x2mz lx2mz wx2mz mus lmus wmus x2ms lx2ms wx2ms x3ms lx3ms wx3ms u0 lu0 wu0 x2u0 lx2u0 wx2u0 u1 lu1 wu1 x2u1 lx2u1 wx2u1 x3u1 lx3u1 wx3u1 n0 ln0 wn0 nb lnb wnb nd lnd wnd tox temp vdd cgso cgdo cgbo xpart rsh js pb mj pbsw mjsw cj cjsw wdf dell kf af".Split(' '),StringComparer.Ordinal);
    private static readonly HashSet<string> InstanceNames=new("l w m ad as pd ps nrd nrs off vds vgs vbs".Split(' '),StringComparer.Ordinal);
    internal static bool IsSelector(BoundInstance call)=>call.Target is {ModelFamily:"nmos" or "pmos"} model &&
        model.Parameters.Count(p=>string.Equals(p.Name,"level",StringComparison.OrdinalIgnoreCase))==1 &&
        double.TryParse(model.Parameters.Single(p=>string.Equals(p.Name,"level",StringComparison.OrdinalIgnoreCase)).Value.Text,NumberStyles.Float,CultureInfo.InvariantCulture,out var level)&&level==4;
    internal static bool TryBind(DeclarationCatalog catalog,ParameterEvaluation environment,BoundInstance call,double temperature,out Bsim1Model? result)
    {
        result=null;
        if(!IsSelector(call)||call.Status!=BindingStatus.Bound||call.Target is not {} model||model.HasOpaqueModelTerms||call.Ports.Length!=4)return false;
        var models=new Dictionary<string,double>(StringComparer.Ordinal);var instances=new Dictionary<string,double>(StringComparer.Ordinal);
        foreach(var parameter in model.Parameters)
        {
            if(parameter.Name is not {} name)return false;name=name.ToLowerInvariant();
            if(name=="level")continue;
            if(!ModelNames.Contains(name)||ParameterEvaluator.EvaluateValue(catalog,environment,parameter.Value,model.ScopeId).Value is not {} value||!double.IsFinite(value)||!models.TryAdd(name,value))return false;
        }
        foreach(var parameter in call.Header.Parameters)
        {
            if(parameter.Name is not {} name)return false;name=name.ToLowerInvariant();
            if(!InstanceNames.Contains(name)||ParameterEvaluator.EvaluateValue(catalog,environment,parameter.Value,call.Header.ScopeId).Value is not {} value||!double.IsFinite(value)||!instances.TryAdd(name,value))return false;
        }
        if(models.TryGetValue("xpart",out var xpart)&&xpart is not (0 or 1)||instances.TryGetValue("off",out var off)&&off is not (0 or 1))return false;
        if(models.GetValueOrDefault("rsh")<0||instances.GetValueOrDefault("nrd",1)<0||instances.GetValueOrDefault("nrs",1)<0||instances.GetValueOrDefault("l",5e-6)<=0||instances.GetValueOrDefault("w",5e-6)<=0||instances.GetValueOrDefault("m",1)<=0)return false;
        var internals=new List<string>();
        // b1set.c creates drain before source, default NRD=NRS=1. Do not replace
        // these native resistive voltage unknowns with terminal aliases.
        if(models.GetValueOrDefault("rsh")!=0){if(instances.GetValueOrDefault("nrd",1)!=0)internals.Add("drain");if(instances.GetValueOrDefault("nrs",1)!=0)internals.Add("source");}
        result=new(model.ModelFamily=="pmos"?-1:1,temperature,1e-12,models,instances,internals.ToArray());return true;
    }
}
