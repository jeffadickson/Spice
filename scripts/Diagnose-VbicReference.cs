#:property PublishAot=false
#:project ../dotnet/Simulator.RequestedQualification/Simulator.RequestedQualification.csproj
using System.Diagnostics;
using System.Globalization;
using System.Text.Json;
using Simulator.Client;
using Simulator.RequestedQualification;
// Diagnostic only: preserve stock-default evidence; tighter oracle settings never earn a deck gain.
if(args is not [var operation,var oracle,var output]||!Directory.Exists(operation)||!File.Exists(oracle)||Directory.Exists(output)||!Directory.Exists(Path.GetDirectoryName(Path.GetFullPath(output))))throw new ArgumentException("Existing archived operation and oracle, fresh diagnostic output required.");
Directory.CreateDirectory(output);
var text=await File.ReadAllTextAsync(Path.Combine(operation,"original-analysis.cir"));
var at=text.LastIndexOf(".end",StringComparison.OrdinalIgnoreCase);if(at<0)throw new InvalidDataException("Missing .end");
var deck=Path.Combine(output,"refined-diagnostic.cir");await File.WriteAllTextAsync(deck,text.Insert(at,".options reltol=1e-8 abstol=1e-14 vntol=1e-10\n"));
var raw=Path.Combine(output,"refined.raw");var start=new ProcessStartInfo(oracle){UseShellExecute=false,CreateNoWindow=true,WorkingDirectory=output};
foreach(var arg in new[]{"-n","-D","filetype=ascii","-b","-r",raw,"-o",Path.Combine(output,"oracle.log"),deck})start.ArgumentList.Add(arg);
var watch=Stopwatch.StartNew();using(var child=Process.Start(start)!){try{using var timeout=new CancellationTokenSource(TimeSpan.FromSeconds(30));await child.WaitForExitAsync(timeout.Token);}finally{if(!child.HasExited){child.Kill(true);await child.WaitForExitAsync();}}if(child.ExitCode!=0)throw new IOException("Refined oracle failed");}
var refinedSeconds=watch.Elapsed.TotalSeconds;
var reports=new List<object>();
foreach(var (label,path) in new[]{("stock_default",Path.Combine(operation,"native.raw")),("refined_diagnostic_only",raw)}){
 var reference=AsciiRaw.Read(await File.ReadAllTextAsync(path));var files=Directory.GetFiles(operation,"*.response.json").Order(StringComparer.Ordinal).ToArray();if(files.Length!=reference.Points.Length)throw new InvalidDataException("Point cardinality mismatch");
 var failures=new List<object>();var checkedCount=0;double maximum=0;
 for(var row=0;row<files.Length;row++){
  using var json=JsonDocument.Parse(await File.ReadAllTextAsync(files[row]));var signals=json.RootElement.GetProperty("signals").EnumerateArray().ToArray();var values=json.RootElement.GetProperty("samples")[0].GetProperty("values");
  foreach(var (engine,native) in new[]{("i(e0)","i(v1)"),("i(e1)","i(vb)"),("i(e2)","i(vc)")}){
   var ei=Array.FindIndex(signals,s=>s.GetProperty("id").GetString()==engine);var ni=Array.FindIndex(reference.Variables.ToArray(),v=>v.Name.Equals(native,StringComparison.OrdinalIgnoreCase));if(ei<0||ni<0)throw new InvalidDataException("Missing current map");
   var actual=values[ei].GetDouble();var expected=reference.Points[row][ni].Real;var error=Math.Abs(actual-expected);var bound=1e-9+1e-4*Math.Abs(expected);maximum=Math.Max(maximum,error);checkedCount++;
   if(error>bound)failures.Add(new{row,engine,native,actual,expected,error,bound});
  }
 }
 reports.Add(new{label,points=files.Length,checked_values=checkedCount,failed_values=failures.Count,maximum_absolute_error=maximum,failures});
}
await File.WriteAllTextAsync(Path.Combine(output,"summary.json"),JsonSerializer.Serialize(new{scope="Retained engine currents; refined oracle is diagnostic only, zero original-deck gains",refined_oracle_seconds=refinedSeconds,reports},new JsonSerializerOptions{WriteIndented=true}));
Console.WriteLine(JsonSerializer.Serialize(reports));
