using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
namespace Simulator.Client;

/// <summary>Versioned binary64 observation hashes shared with the native API; these are provenance, not a physical proof.</summary>
public static class ObservationProvenance
{
    private static void Word(IncrementalHash hash,ulong value){Span<byte> bytes=stackalloc byte[8];BinaryPrimitives.WriteUInt64LittleEndian(bytes,value);hash.AppendData(bytes);}
    private static void Number(IncrementalHash hash,double value)=>Word(hash,unchecked((ulong)BitConverter.DoubleToInt64Bits(value)));
    /// <summary>SHA256 of UTF8 domain plus NUL, little-endian u64 count, then each time's IEEE754 bits.</summary>
    public static string TimesHash(IReadOnlyList<double> times)
    {
        ArgumentNullException.ThrowIfNull(times);using var hash=IncrementalHash.CreateHash(HashAlgorithmName.SHA256);hash.AppendData(Encoding.UTF8.GetBytes("spice-observation-times-v1\0"));Word(hash,(ulong)times.Count);foreach(var time in times)Number(hash,time);return Convert.ToHexString(hash.GetHashAndReset()).ToLowerInvariant();
    }
    /// <summary>SHA256 domain spice-accepted-trajectory-v1 plus NUL, sample count, then time bits, value count and value bits for each row; all words are little endian.</summary>
    public static string TrajectoryHash(IReadOnlyList<RealSample> samples)
    {
        ArgumentNullException.ThrowIfNull(samples);using var hash=IncrementalHash.CreateHash(HashAlgorithmName.SHA256);hash.AppendData(Encoding.UTF8.GetBytes("spice-accepted-trajectory-v1\0"));Word(hash,(ulong)samples.Count);foreach(var sample in samples){Number(hash,sample.TimeS);Word(hash,(ulong)sample.Values.Length);foreach(var value in sample.Values)Number(hash,value);}return Convert.ToHexString(hash.GetHashAndReset()).ToLowerInvariant();
    }
    internal static void Fields(JsonElement value,params string[] required)
    {
        if(value.ValueKind!=JsonValueKind.Object)throw new InvalidDataException("Malformed output metadata object.");var names=value.EnumerateObject().Select(p=>p.Name).ToArray();if(names.Distinct(StringComparer.Ordinal).Count()!=names.Length||required.Any(n=>!names.Contains(n,StringComparer.Ordinal)))throw new InvalidDataException("Missing or duplicate output metadata field.");
    }
    private static bool Hash(string? value)=>value is {Length:64}&&value.All(c=>char.IsAsciiHexDigit(c)&&!char.IsAsciiLetterUpper(c));
    internal static void Validate(ResultManifest manifest,JsonElement payload)
    {
        if(payload.EnumerateObject().Count(p=>p.Name=="observations")>1)throw new InvalidDataException("Duplicate output observations.");
        if(manifest.Observations is not {} output)return;
        var record=payload.GetProperty("observations");Fields(record,"samples","info","consistency");var infoJson=record.GetProperty("info");
        Fields(infoJson,"profile","audit_scope","storage_interpolation","backend_id","storage_nodes","query_count","endpoint_reuses","reconstructed_samples","linear_solves","physical_request_sha256","query_times_sha256","accepted_public_trajectory_sha256","accepted_full_trajectory_sha256");
        Fields(record.GetProperty("consistency"),"checks");
        if(output.Info is null||output.Samples is null||output.Consistency?.Checks is null)throw new InvalidDataException("Incomplete output observations.");var info=output.Info;
        if(info.Profile!="grounded_rc_algebraic_v1"||info.AuditScope!="algebraic_observation_consistency"||info.StorageInterpolation!="piecewise_linear_accepted_storage_voltage"||info.BackendId!=manifest.Backend.Id)throw new InvalidDataException("Unqualified output profile or provider identity.");
        if(output.Samples.Length is <1 or >100000||info.QueryCount!=output.Samples.Length||info.EndpointReuses<0||info.ReconstructedSamples<0||info.EndpointReuses>info.QueryCount||info.ReconstructedSamples>info.QueryCount||info.EndpointReuses+info.ReconstructedSamples!=info.QueryCount||info.LinearSolves<info.ReconstructedSamples)throw new InvalidDataException("Invalid output counts.");
        if(manifest.Samples.Length==0||manifest.AcSamples.Length!=0||manifest.Samples.Any(s=>!double.IsFinite(s.TimeS)||s.Values.Any(v=>!double.IsFinite(v)))||manifest.Samples.Zip(manifest.Samples.Skip(1)).Any(p=>p.First.TimeS>=p.Second.TimeS))throw new InvalidDataException("Invalid accepted output trajectory.");
        if(info.StorageNodes is not {Length:>0}||info.StorageNodes.Any(string.IsNullOrWhiteSpace)||info.StorageNodes.Distinct(StringComparer.Ordinal).Count()!=info.StorageNodes.Length||info.StorageNodes.Any(node=>!manifest.Signals.Any(s=>s.Id=="v("+node+")"&&s.Unit=="V")))throw new InvalidDataException("Missing output storage identity.");
        if(manifest.Signals.Select(s=>s.Id).Distinct(StringComparer.Ordinal).Count()!=manifest.Signals.Length||manifest.Signals.Any(s=>s.Unit is not ("V" or "A")))throw new InvalidDataException("Output signal identity/unit gap.");
        var samplesJson=record.GetProperty("samples");if(samplesJson.ValueKind!=JsonValueKind.Array)throw new InvalidDataException("Invalid output samples.");foreach(var sample in samplesJson.EnumerateArray())Fields(sample,"time_s","values");
        double? previous=null;foreach(var sample in output.Samples){if(sample is null||sample.Values is null||sample.Values.Length!=manifest.Signals.Length||sample.Values.Any(v=>!double.IsFinite(v))||!double.IsFinite(sample.TimeS)||sample.TimeS<manifest.Samples[0].TimeS||sample.TimeS>manifest.Samples[^1].TimeS||previous is {} old&&sample.TimeS<=old)throw new InvalidDataException("Invalid output coordinate/value array.");previous=sample.TimeS;}
        if(!Hash(info.PhysicalRequestSha256)||!Hash(info.QueryTimesSha256)||!Hash(info.AcceptedPublicTrajectorySha256)||!Hash(info.AcceptedFullTrajectorySha256)||info.QueryTimesSha256!=TimesHash(output.Samples.Select(s=>s.TimeS).ToArray())||info.AcceptedPublicTrajectorySha256!=TrajectoryHash(manifest.Samples))throw new InvalidDataException("Output provenance hash mismatch.");
        if(output.Consistency.Checks.Any(c=>c is null)||output.Consistency.Checks.Select(c=>c.Id).Distinct(StringComparer.Ordinal).Count()!=output.Consistency.Checks.Length)throw new InvalidDataException("Duplicate algebraic observation check identity.");
        foreach(var check in output.Consistency.Checks){if(check is null||check.Status is not ("passed" or "not_checked")||string.IsNullOrWhiteSpace(check.Id)||string.IsNullOrWhiteSpace(check.Unit)||check.Status=="not_checked"&&string.IsNullOrWhiteSpace(check.Reason)||check.Status=="passed"&&(check.Discrepancy is not {} difference||check.Tolerance is not {} tolerance||!double.IsFinite(difference)||!double.IsFinite(tolerance)||tolerance<0||Math.Abs(difference)>tolerance))throw new InvalidDataException("Invalid algebraic observation accounting.");}
        foreach(var (id,unit) in new[]{("observation_storage_derivative","A"),("observation_storage_energy","J")})if(output.Consistency.Checks.Count(c=>c.Id==id&&c.Status=="not_checked"&&c.Unit==unit)!=1)throw new InvalidDataException("Missing or incorrectly dimensioned output derivative/energy limitation.");
    }
}