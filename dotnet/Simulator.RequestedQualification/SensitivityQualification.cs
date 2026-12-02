using System.Collections.Immutable;
using System.Numerics;
using Simulator.Frontend;
namespace Simulator.RequestedQualification;

// Compare the complete declared population, not just the original script's
// selected assertions. Native RAW voltage tags are not derivative SI units.
internal static class SensitivityQualification
{
    internal static ComparisonResult Compare(LinearSensitivityPlan plan,LinearSensitivityResult result,NativeRaw raw)
    {
        ComparisonResult Fail(string code)=>new(code,[],[code]);
        if(!result.Success||result.PlanFingerprint!=plan.Fingerprint||!result.Vectors.Select(v=>v.Name).SequenceEqual(plan.Parameters.Select(p=>p.Name)))return Fail("incomplete_sensitivity_population");
        if(result.Vectors.Zip(plan.Parameters).Any(p=>p.First.Unit!=p.Second.Unit||p.First.InactiveReason!=p.Second.InactiveReason))return Fail("sensitivity_result_metadata_gap");
        var ac=plan.FrequencyHz.HasValue;
        if(raw.Complex!=ac||!raw.PlotName.Equals("Sensitivity Analysis",StringComparison.OrdinalIgnoreCase)||raw.Points.Length!=1||raw.Points[0].Length!=raw.Variables.Length||raw.Variables.Length!=result.Vectors.Length+(ac?1:0))return Fail("invalid_sensitivity_native_shape");
        var native=new Dictionary<string,Complex>(StringComparer.OrdinalIgnoreCase);
        for(var i=0;i<raw.Variables.Length;i++)
        {
            var field=raw.Variables[i];var value=raw.Points[0][i];
            if(!double.IsFinite(value.Real)||!double.IsFinite(value.Imag))return Fail("nonfinite_sensitivity_native_value");
            if(ac&&field.Name=="frequency")
            {if(field.Dimension!="frequency"||value.Real!=plan.FrequencyHz||value.Imag!=0)return Fail("sensitivity_native_frequency");continue;}
            if(field.Dimension!="voltage"||!field.Name.StartsWith("v(",StringComparison.OrdinalIgnoreCase)||!field.Name.EndsWith(')')||!native.TryAdd(field.Name[2..^1],new(value.Real,value.Imag)))return Fail("invalid_sensitivity_native_identity");
        }
        if(native.Count!=result.Vectors.Length||result.Vectors.Any(v=>!native.ContainsKey(v.Name)))return Fail("sensitivity_population_identity_gap");
        const double absolute=1e-8,relative=1e-3;
        var observations=ImmutableArray.CreateBuilder<ObservableComparison>();
        foreach(var vector in result.Vectors)
        {
            if(!double.IsFinite(vector.Value.Real)||!double.IsFinite(vector.Value.Imaginary))return Fail("nonfinite_sensitivity_value");
            var reference=native[vector.Name];var error=Complex.Abs(vector.Value-reference);
            observations.Add(new(vector.Name,"v("+vector.Name+")",vector.Unit??"derivative_unit_unqualified",1,error>absolute+relative*Complex.Abs(reference)?1:0,error,absolute,relative));
        }
        return new(observations.Any(o=>o.Failed!=0)?"numerical_disagreement":"agreed",observations.ToImmutable(),[]);
    }
}
