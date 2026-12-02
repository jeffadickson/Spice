using System.Collections.Immutable;
using Simulator.Client;
using Simulator.Frontend;
namespace Simulator.RequestedQualification;

/// <summary>Complete paired-plot noise comparison with bounds declared before the native run.</summary>
public static class NoiseQualification
{
    /// <summary>Checks all spectrum and integrated values, their dimensional representation, grid and selected backend.</summary>
    public static ComparisonResult Compare(RequestedOperation operation,IReadOnlyList<SimulationResponse> responses,IReadOnlyList<NativeRaw> plots)
    {
        try
        {
            if(operation.Kind!="noise"||operation.Requests.Length!=1||responses.Count!=1||!responses[0].Succeeded||plots.Count!=2)
                throw new InvalidDataException("noise_incomplete_operation");
            var request=operation.Requests[0];var manifest=responses[0].ReadManifest();
            if(request.Analysis is not Noise analysis||manifest.CaseId!=request.CaseId||
                !RequestedComparison.BackendIdentityMatches(request.Backend,manifest.Backend)||manifest.Noise is not {} noise)
                throw new InvalidDataException("noise_result_identity_gap");
            if(noise.InputUnit!=(request.Circuit.Elements.Single(e=>e.Id==analysis.InputSource) is Current?"A":"V"))
                throw new InvalidDataException("noise_input_unit_gap");
            var density=plots[0];var integrated=plots[1];
            if(plots.Any(p=>p.Variables.IsDefaultOrEmpty||p.Points.IsDefaultOrEmpty||p.Points.Any(row=>row is null||row.Length!=p.Variables.Length||row.Any(v=>v is null))))
                throw new InvalidDataException("noise_native_shape_gap");
            if(density.PlotName!="Noise Spectral Density Curves"||integrated.PlotName!="Integrated Noise"||density.Complex||integrated.Complex||
                density.Points.Length!=analysis.FrequenciesHz.Length||integrated.Points.Length!=1||density.Variables.Length!=3||integrated.Variables.Length!=2||
                density.Variables[0]!=new RawVariable("frequency","frequency"))
                throw new InvalidDataException("noise_native_plot_shape_gap");
            if(noise.Samples.Length!=analysis.FrequenciesHz.Length||!noise.Samples.Select(s=>s.FrequencyHz).SequenceEqual(analysis.FrequenciesHz))
                throw new InvalidDataException("noise_engine_grid_gap");
            for(var i=0;i<density.Points.Length;i++)
            {
                var frequency=density.Points[i][0];
                if(!double.IsFinite(frequency.Real)||frequency.Imag!=0||Math.Abs(frequency.Real-analysis.FrequenciesHz[i])>Math.Max(1e-10,1e-10*analysis.FrequenciesHz[i]))
                    throw new InvalidDataException("noise_native_grid_gap");
            }
            var comparisons=ImmutableArray.CreateBuilder<ObservableComparison>();
            void Values(NativeRaw plot,string name,string dimension,string unit,double[] actual,double absolute,string? nativeName=null)
            {
                nativeName??=name;
                var indices=Enumerable.Range(0,plot.Variables.Length).Where(i=>plot.Variables[i].Name==nativeName&&plot.Variables[i].Dimension==dimension).ToArray();
                if(indices.Length!=1||plot.Points.Length!=actual.Length)throw new InvalidDataException("noise_native_unit_or_column_gap:"+name);
                var column=indices[0];var failed=0;var maximum=0d;
                for(var i=0;i<actual.Length;i++)
                {
                    if(plot.Points[i].Length!=plot.Variables.Length)throw new InvalidDataException("noise_native_shape_gap");
                    var expected=plot.Points[i][column];
                    if(expected.Imag!=0||!double.IsFinite(expected.Real)||expected.Real<0)throw new InvalidDataException("noise_native_amplitude_gap");
                    var error=Math.Abs(actual[i]-expected.Real);maximum=Math.Max(maximum,error);
                    if(error>absolute+1e-4*Math.Abs(expected.Real))failed++;
                }
                comparisons.Add(new(name,nativeName,unit,actual.Length,failed,maximum,absolute,1e-4));
            }
            var inputCurrent=noise.InputUnit=="A";
            Values(density,"onoise_spectrum","voltage-density","V/sqrt(Hz)",noise.Samples.Select(s=>s.OutputDensity).ToArray(),1e-12);
            Values(density,"inoise_spectrum",inputCurrent?"current-density":"voltage-density",noise.InputUnit+"/sqrt(Hz)",noise.Samples.Select(s=>s.InputDensity).ToArray(),inputCurrent?1e-15:1e-12);
            // Stock ASCII RAW wraps real RMS voltage/current vectors with v()/i().
            // Bind those exact names and their dimensions; never infer a type
            // from a convenient spelling or accept a squared-density substitute.
            Values(integrated,"onoise_total","voltage","V",[noise.OutputTotal],1e-9,"v(onoise_total)");
            Values(integrated,"inoise_total",inputCurrent?"current":"voltage",noise.InputUnit,[noise.InputTotal],inputCurrent?1e-12:1e-9,inputCurrent?"i(inoise_total)":"v(inoise_total)");
            return new(comparisons.Any(c=>c.Failed!=0)?"different":"agreed",comparisons.ToImmutable(),[]){CoordinatePolicy="noise_paired_plots_v1"};
        }
        catch(InvalidDataException error){return new("comparison_gap",[],[error.Message]);}
    }
}
