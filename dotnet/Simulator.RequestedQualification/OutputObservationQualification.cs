using System.Text.Json;
using Simulator.Client;
using Simulator.Frontend;
namespace Simulator.RequestedQualification;

/// <summary>Verified output-only sampling policy. It neither changes physics/control fields nor substitutes queries for authored computed rows.</summary>
public static class OutputObservationQualification
{
    /// <summary>Initial qualification requires the complete accepted trajectory to be public and no explicit reporting grid/window.</summary>
    public static bool Eligible(RequestedOperation operation)
    {
        if(operation.Kind!="tran"||operation.Requests.Length!=1||operation.OutputStartS!=0||!operation.OutputTimePointsS.IsEmpty||operation.UsesUic||operation.ControlOrigin!=null)return false;
        var request=operation.Requests[0];if(request.Experiment!=null||request.Analysis is not TransientConfigured transient||transient.Options.InitialState!=null||transient.Options.ObservationTimesS!=null||transient.Options.AcceptedTimesS!=null||transient.Options.Adaptive!=null&&!transient.Options.RetainAdaptiveMidpoints)return false;
        var elements=request.Circuit.Elements;if(elements.Any(e=>e is not (Resistor or Capacitor or Voltage or Current)))return false;var capacitors=elements.OfType<Capacitor>().ToArray();if(capacitors.Length==0||capacitors.Any(c=>(c.P==0)==(c.N==0)))return false;
        var storage=capacitors.Select(c=>c.P==0?c.N:c.P).ToHashSet();return !elements.OfType<Voltage>().Any(v=>storage.Contains(v.P)||storage.Contains(v.N));
    }
    /// <summary>Applies the existing between-child admission deadline to the additional output-only rerun.</summary>
    public static bool HasAdmission(double elapsedSeconds,int admissionSeconds)=>double.IsFinite(elapsedSeconds)&&elapsedSeconds>=0&&admissionSeconds>0&&elapsedSeconds<admissionSeconds;
    /// <summary>Adds only native query coordinates to a copied public request. No coordinate is rounded, interpolated or omitted.</summary>
    public static SimulationRequest CreateRequest(RequestedOperation operation,NativeRaw native)
    {
        if(!Eligible(operation))throw new InvalidDataException("unqualified_output_observation_operation");
        if(native.Complex||native.PlotName!="Transient Analysis"||native.Variables.IsDefaultOrEmpty||native.Variables[0].Dimension!="time"||native.Points.IsDefaultOrEmpty||native.Points.Length>100000||native.Points.Any(p=>p is null||p.Length!=native.Variables.Length||p[0] is null||p[0].Imag!=0))throw new InvalidDataException("invalid_output_observation_native_grid");
        var request=operation.Requests[0];var options=((TransientConfigured)request.Analysis).Options;var times=native.Points.Select(p=>p[0].Real).ToArray();if(times.Any(t=>!double.IsFinite(t)||t<0||t>options.StopS)||times.Zip(times.Skip(1)).Any(p=>p.First>=p.Second))throw new InvalidDataException("invalid_output_observation_native_grid");
        return request with{Analysis=new TransientConfigured(options with{ObservationTimesS=times})};
    }
    /// <summary>Requires all accepted bits and raw controller/audit records unchanged before exact query-row comparison at existing bounds.</summary>
    public static ComparisonResult Compare(RequestedOperation operation,BridgeResult circuit,IReadOnlyList<SimulationResponse> ordinary,SimulationResponse queried,NativeRaw native)
    {
        try
        {
            var request=CreateRequest(operation,native);if(ordinary.Count!=1||!ordinary[0].Succeeded||!queried.Succeeded)throw new InvalidDataException("incomplete_output_observation_pair");
            var before=ordinary[0].ReadManifest();var after=queried.ReadManifest();var output=after.Observations??throw new InvalidDataException("missing_output_observations");
            if(before.Observations!=null||before.CaseId!=operation.Requests[0].CaseId||after.CaseId!=before.CaseId||!RequestedComparison.BackendIdentityMatches(request.Backend,before.Backend)||!RequestedComparison.BackendIdentityMatches(request.Backend,after.Backend)||!before.Signals.SequenceEqual(after.Signals)||before.Samples.Length!=after.Samples.Length||before.Samples.Length==0)throw new InvalidDataException("output_observation_identity_gap");
            for(var i=0;i<before.Samples.Length;i++)if(BitConverter.DoubleToInt64Bits(before.Samples[i].TimeS)!=BitConverter.DoubleToInt64Bits(after.Samples[i].TimeS)||!before.Samples[i].Values.Select(BitConverter.DoubleToInt64Bits).SequenceEqual(after.Samples[i].Values.Select(BitConverter.DoubleToInt64Bits)))throw new InvalidDataException("output_observation_changed_accepted_trajectory");
            foreach(var field in new[]{"integration","consistency"})if(!ordinary[0].Payload.TryGetProperty(field,out var original)||!queried.Payload.TryGetProperty(field,out var observed)||original.ValueKind!=JsonValueKind.Object||original.GetRawText()!=observed.GetRawText())throw new InvalidDataException("output_observation_changed_controller_or_physical_audit");
            var times=((TransientConfigured)request.Analysis).Options.ObservationTimesS!;
            if(output.Samples.Length!=times.Length||output.Samples.Where((sample,i)=>BitConverter.DoubleToInt64Bits(sample.TimeS)!=BitConverter.DoubleToInt64Bits(times[i])).Any()||output.Info.PhysicalRequestSha256!=before.RequestSha256||output.Info.QueryTimesSha256!=ObservationProvenance.TimesHash(times)||output.Info.AcceptedPublicTrajectorySha256!=ObservationProvenance.TrajectoryHash(before.Samples)||output.Info.AcceptedFullTrajectorySha256!=output.Info.AcceptedPublicTrajectorySha256)throw new InvalidDataException("output_observation_provenance_gap");
            return RequestedComparison.CompareObservationRows(operation,circuit,new[]{queried},native);
        }
        catch(Exception error)when(error is InvalidDataException or JsonException){return new("output_observation_refused",[],[error.Message]);}
    }
}