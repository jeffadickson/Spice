using System.Diagnostics;
using System.Text.Json;

namespace Simulator.Client;

/// <summary>Typed response metadata with owned JSON payload for the experimental schema.</summary>
public sealed record SimulationResponse(string SchemaVersion, string Status, bool Complete, JsonElement Payload)
{
    /// <summary>Failed envelopes are not valid successful manifests.</summary>
    public ResultManifest ReadManifest()
    {
        if (!Succeeded) throw new InvalidOperationException("No successful result manifest.");
        if (SchemaVersion != "1") throw new InvalidDataException("Unsupported outer result version.");
        if(Payload.ValueKind==JsonValueKind.Object&&Payload.EnumerateObject().Count(p=>p.Name=="noise")>1)throw new InvalidDataException("Duplicate noise result.");
        // Explicit type metadata keeps trimmed/NativeAOT builds on the same wire contract.
        var manifest = Payload.Deserialize(WireContext.Default.ResultManifest) ?? throw new InvalidDataException("Missing manifest.");
        if (manifest.SchemaVersion != "1" || manifest.Status != "succeeded" || !manifest.Complete ||
            manifest.Signals is null || manifest.Samples is null || manifest.AcSamples is null ||
            manifest.Measurements is null || manifest.Assertions is null || manifest.Backend is null ||
            manifest.Signals.Any(s => s is null) || manifest.Measurements.Any(m => m is null) ||
            manifest.Assertions.Any(a => a is null) ||
            manifest.Samples.Any(s => s is null || s.Values is null || s.Values.Length != manifest.Signals.Length) ||
            manifest.AcSamples.Any(s => s is null || s.Values is null || s.Values.Length != manifest.Signals.Length || s.Values.Any(v => v is null)))
            throw new InvalidDataException("Malformed or incomplete result manifest.");
        if(manifest.Noise is {} noise)
        {
            // Optional old-reader compatibility does not permit partial or duplicate
            // new noise records: missing numeric fields must never become zero.
            var noiseJson=Payload.GetProperty("noise");
            static void Fields(JsonElement value,string[] required)
            {
                if(value.ValueKind!=JsonValueKind.Object)throw new InvalidDataException("Malformed noise object.");
                var fields=value.EnumerateObject().Select(p=>p.Name).ToArray();
                if(fields.Distinct(StringComparer.Ordinal).Count()!=fields.Length||required.Any(n=>!fields.Contains(n,StringComparer.Ordinal)))
                    throw new InvalidDataException("Missing or duplicate noise field.");
            }
            if(Payload.EnumerateObject().Count(p=>p.Name=="noise")!=1)throw new InvalidDataException("Duplicate noise result.");
            Fields(noiseJson,["samples","output_total","input_total","output_unit","input_unit","representation","bias","complex_solves"]);
            if(noiseJson.GetProperty("samples").ValueKind!=JsonValueKind.Array)throw new InvalidDataException("Malformed noise samples.");
            foreach(var sample in noiseJson.GetProperty("samples").EnumerateArray())Fields(sample,["frequency_hz","output_density","input_density"]);
            if(noise.OutputUnit!="V"||noise.InputUnit is not ("A" or "V")||noise.Representation!="amplitude_density"||
                noise.Samples is not {Length:>0}||noise.Bias is null||noise.Bias.Length!=manifest.Signals.Length||
                noise.Bias.Any(v=>!double.IsFinite(v))||noise.ComplexSolves<1||
                !double.IsFinite(noise.OutputTotal)||noise.OutputTotal<0||!double.IsFinite(noise.InputTotal)||noise.InputTotal<0||
                manifest.Samples.Length!=1||manifest.AcSamples.Length!=0||
                !manifest.Samples[0].Values.SequenceEqual(noise.Bias))
                throw new InvalidDataException("Malformed noise result.");
            var previous=0d;
            foreach(var sample in noise.Samples)
            {
                if(sample is null||!double.IsFinite(sample.FrequencyHz)||sample.FrequencyHz<=previous||
                    !double.IsFinite(sample.OutputDensity)||sample.OutputDensity<0||
                    !double.IsFinite(sample.InputDensity)||sample.InputDensity<0)
                    throw new InvalidDataException("Malformed noise spectrum.");
                previous=sample.FrequencyHz;
            }
        }
        IterationPolicyValidation.Validate(manifest,Payload);
        ObservationProvenance.Validate(manifest,Payload);
        return manifest;
    }
    /// <summary>True only for a successful, complete envelope; physical accuracy requires separate evidence.</summary>
    public bool Succeeded => Status == "succeeded" && Complete;
    /// <summary>Engine input/numerical failures are distinct from transport exceptions.</summary>
    public SimulationError? Error
    {
        get
        {
            JsonElement error = default;
            return Payload.TryGetProperty("error", out error)
                ? error.Deserialize(WireContext.Default.SimulationError) : null;
        }
    }
    /// <summary>Read the final voltage/current by descriptor ID; missing data is an error.</summary>
    public double FinalValue(string signalId)
    {
        if (!Succeeded) throw new InvalidOperationException("Simulation did not complete successfully.");
        var signals = Payload.GetProperty("signals").EnumerateArray().ToArray();
        var index = Array.FindIndex(signals, s => s.GetProperty("id").GetString() == signalId);
        if (index < 0) throw new KeyNotFoundException(signalId);
        var samples = Payload.GetProperty("samples");
        if (samples.GetArrayLength() == 0) throw new InvalidOperationException("No real samples recorded.");
        return samples[samples.GetArrayLength() - 1].GetProperty("values")[index].GetDouble();
    }
}

/// <summary>One-shot local executable transport, not yet a persistent worker/C ABI SDK.</summary>
public sealed class SimulationClient
{
    private readonly string executable;
    private readonly Func<ProcessStartInfo,Process?> startProcess;
    private readonly int maximumResponseBytes;
    // Reuse main's strict decoder configuration. Emitting a UTF-8 preamble is
    // an encoder setting and must not produce an equivalent decoder mutant.
    private static readonly System.Text.Encoding StrictUtf8=System.Text.Encoding.GetEncoding(
        System.Text.Encoding.UTF8.CodePage,System.Text.EncoderFallback.ExceptionFallback,
        System.Text.DecoderFallback.ExceptionFallback);
    /// <summary>Creates the one-shot transport using the operating-system process launcher.</summary>
    public SimulationClient(string executable):this(executable,Process.Start) { }
    /// <summary>Creates a transport with an explicit stdout byte allowance (1..256 MiB).
    /// Diagnostics retain their independent 32 MiB bound. This changes no solver
    /// settings, numerical acceptance criteria or cancellation deadlines.</summary>
    public SimulationClient(string executable,int maximumResponseBytes):this(executable,Process.Start,maximumResponseBytes) { }
    // Test the nullable launcher contract without requiring a platform-specific
    // shell association or replacing process ownership/cleanup in production.
    internal SimulationClient(string executable,Func<ProcessStartInfo,Process?> startProcess,int maximumResponseBytes=32*1024*1024)
    {
        if(maximumResponseBytes is <1 or >256*1024*1024)throw new ArgumentOutOfRangeException(nameof(maximumResponseBytes));
        this.executable=executable;this.startProcess=startProcess;this.maximumResponseBytes=maximumResponseBytes;
    }
    /// <summary>Typed authoring path shared by C# and F#; Rust still validates semantics.</summary>
    public Task<SimulationResponse> RunAsync(SimulationRequest request, CancellationToken cancellation = default) =>
        RunJsonAsync(JsonSerializer.Serialize(request, WireContext.Default.SimulationRequest), cancellation);
    /// <summary>Rust validates the experimental request schema. No shell is invoked.</summary>
    public async Task<SimulationResponse> RunJsonAsync(string requestJson, CancellationToken cancellation = default)
    {
        cancellation.ThrowIfCancellationRequested();
        if (System.Text.Encoding.UTF8.GetByteCount(requestJson) > 1_048_576)
            throw new ArgumentException("Request exceeds 1 MiB.", nameof(requestJson));
        using var process = startProcess(CreateStartInfo(executable)) ?? throw new IOException("Could not start simulator.");
        try
        {
            var output = ReadBoundedAsync(process.StandardOutput.BaseStream, cancellation,maximumResponseBytes);
            var errors = ReadBoundedAsync(process.StandardError.BaseStream, cancellation);
            await process.StandardInput.WriteAsync(requestJson.AsMemory(), cancellation);
            process.StandardInput.Close();
            var exit = process.WaitForExitAsync(cancellation);
            await DrainAsync([output, errors, exit], cancellation);
            var text = await output;
            var diagnostics = await errors;
            using var document = JsonDocument.Parse(text);
            var root = document.RootElement;
            // Keep field holders assigned independently of short-circuit guards.
            // This preserves Undefined for an unread field and lets mutation
            // instrumentation challenge guards without definite-assignment errors.
            JsonElement versionValue = default, statusValue = default, completion = default,
                code = default, message = default;
            // Validate types before reading them so malformed child output has
            // one transport-contract error rather than incidental JSON failures.
            if (root.ValueKind != JsonValueKind.Object ||
                !root.TryGetProperty("schema_version", out versionValue) ||
                versionValue.ValueKind != JsonValueKind.String || versionValue.GetString() != "1")
                throw new InvalidDataException("Unsupported or malformed result version.");
            var version = versionValue.GetString()!;
            if (!root.TryGetProperty("status", out statusValue) || statusValue.ValueKind != JsonValueKind.String ||
                !root.TryGetProperty("complete", out completion) || completion.ValueKind is not (JsonValueKind.True or JsonValueKind.False))
                throw new InvalidDataException("Malformed result envelope.");
            var status = statusValue.GetString()!;
            var complete = completion.GetBoolean();
            var hasError = root.TryGetProperty("error", out var error);
            if (status is not ("succeeded" or "failed") || complete != (status == "succeeded") ||
                (status == "succeeded" && hasError) ||
                (status == "failed" && (!hasError || error.ValueKind != JsonValueKind.Object ||
                    !error.TryGetProperty("code", out code) || code.ValueKind != JsonValueKind.String || string.IsNullOrWhiteSpace(code.GetString()) ||
                    !error.TryGetProperty("message", out message) || message.ValueKind != JsonValueKind.String || string.IsNullOrWhiteSpace(message.GetString()))))
                throw new InvalidDataException("Contradictory or incomplete result envelope.");
            if ((process.ExitCode == 0) != (status == "succeeded"))
                throw new IOException($"Unexpected native exit {process.ExitCode}: {diagnostics}");
            return new(version, status, complete, root.Clone());
        }
        finally
        {
            // Cancellation must not leave the native child running.
            if (!process.HasExited)
                await TerminateAsync(() => process.Kill(entireProcessTree: true),
                    () => process.WaitForExitAsync(CancellationToken.None));
        }
    }
    // Termination is asynchronous on the host. Keep ownership until exit is acknowledged.
    internal static async Task TerminateAsync(Action terminate, Func<Task> waitForExit)
    {
        terminate();
        await waitForExit();
    }

    internal static ProcessStartInfo CreateStartInfo(string executable) =>
        new(executable) {
            RedirectStandardInput = true, RedirectStandardOutput = true,
            RedirectStandardError = true, UseShellExecute = false, CreateNoWindow = true
        };

    internal static async Task DrainAsync(List<Task> pending, CancellationToken cancellation)
    {
        // Observe failed readers promptly: otherwise a full pipe can block child exit.
        // Count cannot be negative. A property pattern also avoids treating
        // this property as a LINQ Count() call during mutation instrumentation.
        while (pending is { Count: > 0 })
        {
            // Observe cancellation even if an awaited task completes inline.
            cancellation.ThrowIfCancellationRequested();
            var completed = await Task.WhenAny(pending);
            await completed;
            pending.Remove(completed);
        }
    }

    internal static async Task<string> ReadBoundedAsync(Stream stream, CancellationToken cancellation,int maximumBytes=32*1024*1024)
    {
        // Count wire bytes, not UTF-16 characters: multibyte text must obey
        // the selected bound. Decode only after the bounded stream ends.
        using var bytes = new MemoryStream();
        var buffer = new byte[8192];
        int read;
        while ((read = await stream.ReadAsync(buffer.AsMemory(), cancellation)) != 0)
        {
            cancellation.ThrowIfCancellationRequested();
            if (bytes.Length + read > maximumBytes)
                throw new InvalidDataException($"Native output exceeded {maximumBytes/(1024*1024)} MiB ({maximumBytes} bytes).");
            bytes.Write(buffer, 0, read);
        }
        try { return StrictUtf8.GetString(bytes.GetBuffer(), 0, (int)bytes.Length); }
        catch (System.Text.DecoderFallbackException error) { throw new InvalidDataException("Native output is not valid UTF-8.", error); }
    }
}
