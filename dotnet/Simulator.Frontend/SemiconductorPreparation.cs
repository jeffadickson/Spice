using Simulator.Client;
using Simulator.Syntax;
namespace Simulator.Frontend;

/// <summary>Strict binding policy for qualified semiconductor parameter subsets.
/// Unknown assignments refuse before any request is returned; parsing is not qualification.</summary>
internal sealed record PreparedSidewall(SpiceDiodeModel? Conduction,SpiceDiodeModel? Storage,SourceRange? InactiveNbv);
internal static class SemiconductorPreparation
{
    internal static bool DiodeAssignmentsAreSupported(BoundInstance call)
    {
        if(call.Status!=BindingStatus.Bound||call.Target is not {} model||model.ModelFamily!="d"||model.HasOpaqueModelTerms||call.Header.Parameters.Any(p=>!string.Equals(p.Name,"PJ",StringComparison.OrdinalIgnoreCase))||call.Header.Parameters.Length>1)return false;
        var names=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach(var parameter in model.Parameters)
        {
            var name=parameter.Name?.ToUpperInvariant();name=Canonical(name);
            if(!SupportsDiodeAssignment(name)||!names.Add(name))return false;
        }
        return true;
    }
    private static string? Canonical(string? name)=>name switch {"CJ0"=>"CJO","ISW"=>"JSW","CJP"=>"CJSW","VJSW"=>"PHP",_=>name};
    private static bool SupportsDiodeAssignment([System.Diagnostics.CodeAnalysis.NotNullWhen(true)] string? name) =>
        name is "IS" or "N" or "CJO" or "VJ" or "M" or "FC" or "TT" or "TNOM" or "RS" or "JSW" or "CJSW" or "NS" or "PHP" or "MJSW" or "FCS" or "NBV";

    internal static bool TryDiode(DeclarationCatalog catalog,ParameterEvaluation environment,
        BoundInstance call,out SpiceDiodeModel? result,out double seriesOhms,out PreparedSidewall? sidewall,out BridgeDiagnostic? diagnostic,double celsius=27)
    {
        result=null;seriesOhms=0;sidewall=null;diagnostic=null;
        if(call.Status!=BindingStatus.Bound||call.Target is not {} model)
        {diagnostic=new(call.Code,call.Header.Range);return false;}
        if(model.ModelFamily!="d"||model.HasOpaqueModelTerms||call.Header.Parameters.Any(p=>!string.Equals(p.Name,"PJ",StringComparison.OrdinalIgnoreCase))||call.Header.Parameters.Length>1)
        {diagnostic=new("unsupported_diode_profile",call.Header.Range);return false;}
        var values=new Dictionary<string,double>(StringComparer.OrdinalIgnoreCase);
        foreach(var parameter in model.Parameters)
        {
            var name=parameter.Name?.ToUpperInvariant();
            name=Canonical(name);
            if(!SupportsDiodeAssignment(name)||values.ContainsKey(name))
            {diagnostic=new("unsupported_diode_parameter",parameter.Range);return false;}
            var evaluated=ParameterEvaluator.EvaluateValue(catalog,environment,parameter.Value,model.ScopeId);
            if(evaluated.Value is not {} scalar)
            {diagnostic=new(evaluated.Diagnostics[0].Code,evaluated.Diagnostics[0].Range);return false;}
            values.Add(name,scalar);
        }
        double Value(string name,double fallback)=>values.GetValueOrDefault(name,fallback);
        var isat=Value("IS",1e-14);var n=Value("N",1);var c=Value("CJO",0);var vj=Value("VJ",1);
        var m=Value("M",.5);var fc=Value("FC",.5);var tt=Value("TT",0);var rs=Value("RS",0);
        // This first profile evaluates at SPICE's default 27 C. Temperature
        // transformations and non-default TNOM remain an explicit later profile.
        if(rs<0||rs>0&&!double.IsFinite(1/rs)||isat<=0||n<=0||c<0||vj<=0||m<0||m>=1||fc<0||fc>=1||tt<0||Value("TNOM",27)!=27)
        {diagnostic=new("invalid_or_unqualified_diode_parameter",model.Range);return false;}
        const double kOverQ=1.38064852e-23/1.6021766208e-19;
        var kelvin=celsius+273.15;
        var vt=n*kOverQ*kelvin;
        if(celsius!=27)
        {
            if(c!=0||tt!=0||rs!=0)
            {diagnostic=new("unsupported_diode_temperature_profile",model.Range);return false;}
            // Default TLEV=0, EG=1.11 eV and XTI=3, relative to TNOM=27 C.
            // Evaluate the card's IS at the requested temperature before scaling.
            var ratio=kelvin/300.15;
            isat*=Math.Exp((ratio-1)*1.11/vt+(3/n)*Math.Log(ratio));
            if(!double.IsFinite(isat)||isat<=0)
            {diagnostic=new("invalid_diode_temperature_scaling",model.Range);return false;}
        }
        if(!double.IsFinite(vt)||vt<=0)
        {diagnostic=new("invalid_diode_thermal_voltage",model.Range);return false;}
        result=new(isat,vt,c,vj,m,fc,tt);seriesOhms=rs;
        var perimeter=0d;
        if(call.Header.Parameters.Length==1){var evaluated=ParameterEvaluator.EvaluateValue(catalog,environment,call.Header.Parameters[0].Value);
            if(evaluated.Value is not {} value||value<0){result=null;diagnostic=new("invalid_diode_perimeter",call.Header.Range);return false;}perimeter=value;}
        var density=Value("JSW",0);var capacitance=Value("CJSW",0);var emission=Value("NS",n);
        var potential=Value("PHP",1);var grading=Value("MJSW",.33);var forward=Value("FCS",.5);
        if(density<0||capacitance<0||emission<=0||potential<=0||grading<0||grading>=1||forward<0||forward>.95||Value("NBV",1)<=0){result=null;diagnostic=new("invalid_sidewall_parameter",model.Range);return false;}
        var current=perimeter*density;var charge=perimeter*capacitance;
        if(!double.IsFinite(current)||!double.IsFinite(charge)||!double.IsFinite(emission*kOverQ*kelvin)||emission*kOverQ*kelvin<=0){result=null;diagnostic=new("invalid_sidewall_scaling",model.Range);return false;}
        if((current>0||charge>0)&&(tt!=0||celsius!=27)){result=null;diagnostic=new("unsupported_sidewall_transport_or_temperature",model.Range);return false;}
        var nbv=model.Parameters.FirstOrDefault(p=>string.Equals(p.Name,"NBV",StringComparison.OrdinalIgnoreCase));
        if(current>0||charge>0||nbv!=null||call.Header.Parameters.Length>0||values.Keys.Any(k=>k is "JSW" or "CJSW" or "NS" or "PHP" or "MJSW" or "FCS")){
            // Reuse the declared bottom current parameters for the charge-only
            // term: TT=0 makes them mathematically inactive, with no invented IS.
            sidewall=new(current>0?new(current,emission*kOverQ*kelvin,0,1,.5,.5,0):null,
                charge>0?new(isat,vt,charge,potential,grading,forward,0):null,nbv?.Range);
        }
        return true;
    }
}
