#:property PublishAot=false
#:project ../dotnet/Simulator.RequestedQualification/Simulator.RequestedQualification.csproj
using System.Diagnostics;
using System.Security.Cryptography;
using System.Text.Json;
using Simulator.Client;
using Simulator.Frontend;
using Simulator.RequestedQualification;
using Simulator.Syntax;

// Diagnostic only: keep original engine results/input immutable and refine the
// oracle's numerical stopping settings in an explicitly labelled separate copy.
// Refined agreement never earns an original-default deck gain.
if(args is not [var run,var oracle,var output]||!Directory.Exists(run)||!File.Exists(oracle)||
    !Directory.Exists(Path.GetDirectoryName(Path.GetFullPath(output)))||Directory.Exists(output))
    throw new ArgumentException("Existing original-default run, oracle executable, fresh output required.");
using var summary=JsonDocument.Parse(await File.ReadAllTextAsync(Path.Combine(run,"summary.json")));
if(!summary.RootElement.GetProperty("provenance_valid").GetBoolean())throw new InvalidDataException("Unbound original run.");
var rows=summary.RootElement.GetProperty("rows").EnumerateArray().ToArray();
if(rows.Length is <1 or >6)throw new InvalidDataException("Bounded diagnostic requires1..6 original rows.");
Directory.CreateDirectory(output);var evidence=new List<object>();
for(var index=0;index<rows.Length;index++)
{
    var row=rows[index];var input=row.GetProperty("input_path").GetString()!;
    if(Hash(input)!=row.GetProperty("input_sha256").GetString())throw new InvalidDataException("Original input changed.");
    var text=await File.ReadAllTextAsync(input);var syntax=DeckParser.Parse(text,collectDeclarations:true);
    if(syntax.Declarations?.ControlBlocks.IsEmpty!=true)throw new InvalidDataException("No control interpreter permitted in this diagnostic.");
    var plan=RequestedAnalysis.Prepare(syntax,maxPoints:100000,backend:"faer");
    if(!plan.Success||plan.Operations is not [var operation]||operation.Kind is not ("dc" or "tran"))
        throw new InvalidDataException("Expected one prepared DC/transient operation.");
    var folder=Path.Combine(run,"cases",index.ToString("D4"),operation.Id);
    var files=Directory.GetFiles(folder,"*.response.json").Order(StringComparer.Ordinal).ToArray();
    if(files.Length!=operation.Requests.Length)throw new InvalidDataException("Incomplete original result population.");
    var responses=new List<SimulationResponse>();foreach(var file in files)
    {using var value=JsonDocument.Parse(await File.ReadAllTextAsync(file));var root=value.RootElement;responses.Add(new("1",root.GetProperty("status").GetString()!,root.GetProperty("complete").GetBoolean(),root.Clone()));}
    var originalRaw=AsciiRaw.Read(await File.ReadAllTextAsync(Path.Combine(folder,"native.raw")));
    var originalComparison=RequestedComparison.Compare(operation,plan.CircuitPreparation!,responses,originalRaw);
    var projection=OriginalProjection.Create(text,syntax,operation,plan);
    // Match a complete generated terminator, never the prefix of .ends/.endc.
    var lines=projection.Text.Split('\n');
    var end=Array.FindLastIndex(lines,line=>line.Trim().Equals(".end",StringComparison.OrdinalIgnoreCase));
    const string settings=".options reltol=1e-10 vntol=1e-14 abstol=1e-18";
    var refined=end>=0?string.Join('\n',lines.Take(end).Append(settings).Concat(lines.Skip(end))):projection.Text+"\n"+settings+"\n.end\n";
    var stem=Path.Combine(output,index.ToString("D2"));var copy=stem+".diagnostic.cir";var raw=stem+".raw";var log=stem+".log";
    await File.WriteAllTextAsync(copy,refined);
    var start=new ProcessStartInfo(oracle){UseShellExecute=false,CreateNoWindow=true,WorkingDirectory=output};
    foreach(var arg in new[]{"-n","-D","filetype=ascii","-b","-r",raw,"-o",log,copy})start.ArgumentList.Add(arg);
    using var child=Process.Start(start)!;var clock=Stopwatch.StartNew();
    try{using var deadline=new CancellationTokenSource(TimeSpan.FromSeconds(30));await child.WaitForExitAsync(deadline.Token);}
    finally{if(!child.HasExited){child.Kill(true);await child.WaitForExitAsync();}}
    if(child.ExitCode!=0)throw new InvalidDataException("Refined native diagnostic failed.");
    var comparison=RequestedComparison.Compare(operation,plan.CircuitPreparation!,responses,AsciiRaw.Read(await File.ReadAllTextAsync(raw)));
    evidence.Add(new{input,original_input_sha256=Hash(input),diagnostic_sha256=Hash(copy),native_wall_seconds=clock.Elapsed.TotalSeconds,
        original_default=originalComparison,refined_oracle_only=comparison,original_gains=0});
}
await File.WriteAllTextAsync(Path.Combine(output,"summary.json"),JsonSerializer.Serialize(new{scope="refined oracle diagnostic only; no default qualification gain",oracle_sha256=Hash(oracle),rows=evidence},new JsonSerializerOptions{WriteIndented=true,PropertyNamingPolicy=JsonNamingPolicy.SnakeCaseLower}));
static string Hash(string path)=>Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(path))).ToLowerInvariant();
