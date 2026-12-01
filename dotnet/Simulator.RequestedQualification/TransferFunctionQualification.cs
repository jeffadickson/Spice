using System.Collections.Immutable;
using Simulator.Frontend;
namespace Simulator.RequestedQualification;

/// <summary>Compares all three original voltage-transfer port quantities, never selected OP probes.</summary>
internal static class TransferFunctionQualification
{
    internal static ComparisonResult Compare(VoltageTransfer operation,TransferFunctionResult result,NativeRaw raw)
    {
        ComparisonResult Refuse(string code)=>new(code,[],[code]);
        if(!result.Success||result.Gain is not {} gain||result.InputOhms is not {} input||result.OutputOhms is not {} output)
            return Refuse("tf_value_unavailable_or_open_input_unqualified");
        // ngspice labels TF RAW fields as voltage vectors even for resistance.
        // Dimensions here follow the transfer contract, not that container tag.
        if(raw.Complex||!raw.PlotName.Equals("Transfer Function",StringComparison.OrdinalIgnoreCase)||raw.Points.Length!=1||raw.Variables.Length!=3||raw.Points[0].Length!=3)
            return Refuse("invalid_tf_native_shape");
        var expected=new[]{("gain","transfer_function","V/V",gain),
            ("input_impedance",operation.InputSource+"#input_impedance","ohm",input),
            ("output_impedance","output_impedance_at_"+operation.Output,"ohm",output)};
        var native=new Dictionary<string,(string Name,double Value)>(StringComparer.OrdinalIgnoreCase);
        for(var i=0;i<3;i++){
            var name=raw.Variables[i].Name;var key=name.StartsWith("v(",StringComparison.OrdinalIgnoreCase)&&name.EndsWith(')')?name[2..^1]:name;
            var value=raw.Points[0][i];
            if(!double.IsFinite(value.Real)||value.Imag!=0||!native.TryAdd(key,(name,value.Real)))return Refuse("invalid_tf_native_value_or_identity");
        }
        if(expected.Any(e=>!double.IsFinite(e.Item4)||!native.ContainsKey(e.Item2)))return Refuse("tf_port_identity_or_value_gap");
        const double absolute=1e-6,relative=1e-4;
        var observations=expected.Select(e=>{
            var reference=native[e.Item2];var error=Math.Abs(e.Item4-reference.Value);
            return new ObservableComparison(e.Item1,reference.Name,e.Item3,1,error>absolute+relative*Math.Abs(reference.Value)?1:0,error,absolute,relative);
        }).ToImmutableArray();
        return new(observations.Any(o=>o.Failed!=0)?"numerical_disagreement":"agreed",observations,[]);
    }
}
