using System.Diagnostics;
using System.Text.Json;
using Simulator.Client;
using Simulator.Frontend;
using Simulator.Syntax;
using Simulator.RequestedQualification;
using Xunit;
namespace Simulator.Frontend.Tests;

/// <summary>Bounded alias physics checks using existing RAW/comparison/grid adapters.</summary>
public sealed class SineAliasNativeTests
{
 [PreparationNativeFact]
 public async Task Authored_rc_cpu_intel_and_rlc_cpu_match_native_on_the_reference_physics_grid()
 {
  var parent=Environment.GetEnvironmentVariable("SPICE_CORPUS_TEST_ROOT")!;
  var root=Path.Combine(parent,"sine-alias-native-"+Guid.NewGuid().ToString("N"));Directory.CreateDirectory(root);
  var backends=File.Exists(Environment.GetEnvironmentVariable("SPICE_INTEL_HOST"))?new[]{"lu","faer","intel"}:new[]{"lu","faer"};
  var evidence=new List<object>();
  foreach(var rlc in new[]{false,true})
  {
   var folder=Path.Combine(root,rlc?"rlc":"rc");Directory.CreateDirectory(folder);
   // Authored regular SPICE source and physical R/C/L values. The external
   // oracle receives this exact source spelling and authored transient card.
   var text="SINE alias physics\nV1 in 0 AC 1 DC 2 Sine(2 1 .1 0 0)\n"+
    (rlc?"R1 in mid 1\nL1 mid out 1\n":"R1 in out 1\n")+
    "C1 out 0 1\n.options method=trap maxord=2\n.tran .001 1 0 .001\n.end\n";
   var syntax=DeckParser.Parse(text,collectDeclarations:true);var prepared=RequestedAnalysis.Prepare(syntax);
   Assert.True(prepared.Success,string.Join(',',prepared.Diagnostics.Select(d=>d.Code)));
   var operation=Assert.Single(prepared.Operations);
   var projection=OriginalProjection.Create(text,syntax,operation,prepared);
   var input=Path.Combine(folder,"native.cir");var raw=Path.Combine(folder,"native.raw");
   await File.WriteAllTextAsync(input,projection.Text);
   var start=new ProcessStartInfo(Environment.GetEnvironmentVariable("SPICE_CORPUS_NGSPICE")!){UseShellExecute=false,CreateNoWindow=true,RedirectStandardOutput=true,RedirectStandardError=true,WorkingDirectory=folder};
   foreach(var arg in new[]{"-n","-D","filetype=ascii","-b","-r",raw,"-o",Path.Combine(folder,"native.log"),input})start.ArgumentList.Add(arg);
   using(var process=Process.Start(start)!)
   {
    var stdout=process.StandardOutput.ReadToEndAsync();var stderr=process.StandardError.ReadToEndAsync();using var deadline=new CancellationTokenSource(TimeSpan.FromSeconds(30));
    try{await process.WaitForExitAsync(deadline.Token);}catch{if(!process.HasExited)process.Kill(true);await process.WaitForExitAsync();throw;}
    await File.WriteAllTextAsync(Path.Combine(folder,"native.stdout"),await stdout);await File.WriteAllTextAsync(Path.Combine(folder,"native.stderr"),await stderr);Assert.Equal(0,process.ExitCode);
   }
   var reference=AsciiRaw.Read(await File.ReadAllTextAsync(raw));Assert.False(reference.Complex);
   var vin=Array.FindIndex(reference.Variables.ToArray(),v=>v.Name.Equals("v(in)",StringComparison.OrdinalIgnoreCase));Assert.True(vin>=0);
   var vout=Array.FindIndex(reference.Variables.ToArray(),v=>v.Name.Equals("v(out)",StringComparison.OrdinalIgnoreCase));Assert.True(vout>=0);
   // Analytical source law and nonforced RC convolution are independent of
   // the product and native integrators. RLC uses the full native comparison.
   double Source(double t)=>2+Math.Sin(2*Math.PI*.1*t);
   double Capacitor(double t){var wt=2*Math.PI*.1*t;var a=2*Math.PI*.1;return 2+1/(1+a*a)*(Math.Sin(wt)-a*Math.Cos(wt)+a*Math.Exp(-t));}
   foreach(var row in reference.Points)
   {
    var t=row[0].Real;Assert.InRange(Math.Abs(row[vin].Real-Source(t)),0,2e-12);
    if(!rlc)Assert.InRange(Math.Abs(row[vout].Real-Capacitor(t)),0,1e-6);
   }
   // Actual Intel RLC replay is an OPEN independent-KCL qualification gap,
   // retained in the bounded evidence. It is not a successful alias contract.
   foreach(var backend in rlc?backends.Where(b=>b!="intel"):backends)
   {
    var plan=RequestedAnalysis.Prepare(syntax,backend:backend);Assert.True(plan.Success);
    using var deadline=new CancellationTokenSource(TimeSpan.FromSeconds(180));
    var replay=await ReferenceGridReplay.RunAsync(Assert.Single(plan.Operations),plan.CircuitPreparation!,reference,new(Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE")!),deadline.Token);
    await File.WriteAllTextAsync(Path.Combine(folder,backend+".request.json"),JsonSerializer.Serialize(replay.Replay,WireFormat.Options));
    await File.WriteAllTextAsync(Path.Combine(folder,backend+".response.json"),replay.Response.Payload.GetRawText());
    await File.WriteAllTextAsync(Path.Combine(folder,backend+".comparison.json"),JsonSerializer.Serialize(replay.Comparison));
    Assert.True(replay.Response.Succeeded,replay.Response.Payload.GetRawText());
    Assert.True(RequestedComparison.BackendIdentityMatches(backend,replay.Response.ReadManifest().Backend));
    Assert.True(replay.Comparison.Agreed,JsonSerializer.Serialize(replay.Comparison));
    var manifest=replay.Response.ReadManifest();var inputSignal=Array.FindIndex(manifest.Signals,s=>s.Id=="v("+plan.CircuitPreparation!.RootNodes["in"]+")");
    var outputSignal=Array.FindIndex(manifest.Signals,s=>s.Id=="v("+plan.CircuitPreparation!.RootNodes["out"]+")");Assert.True(inputSignal>=0&&outputSignal>=0);
    var branch=Assert.Single(plan.CircuitPreparation!.Request!.Circuit.Elements.OfType<Voltage>());
    var currentSignal=Array.FindIndex(manifest.Signals,s=>s.Id=="i("+branch.Id+")");Assert.True(currentSignal>=0);
    foreach(var sample in manifest.Samples)
    {
     Assert.InRange(Math.Abs(sample.Values[inputSignal]-Source(sample.TimeS)),0,2e-12);
     if(!rlc){var expected=Capacitor(sample.TimeS);var expectedCurrent=Source(sample.TimeS)-expected;Assert.InRange(Math.Abs(sample.Values[outputSignal]-expected),0,1e-6);Assert.InRange(Math.Abs(-sample.Values[currentSignal]-expectedCurrent),0,1e-9+1e-4*Math.Abs(expectedCurrent));}
    }
    evidence.Add(new{model=rlc?"RLC":"RC",backend,mode=replay.Mode,points=manifest.Samples.Length,comparison=replay.Comparison});
   }
  }
  await File.WriteAllTextAsync(Path.Combine(root,"summary.json"),JsonSerializer.Serialize(evidence,new JsonSerializerOptions{WriteIndented=true}));
 }
 [SineDynamicNativeFact]
 public async Task Original_diffamp_dynamic_requests_still_refuse_at_the_dc_only_vbic_runtime_barrier()
 {
  var syntax=DeckParser.Parse(await File.ReadAllTextAsync(Environment.GetEnvironmentVariable("SPICE_SINE_ORIGINAL")!),collectDeclarations:true);
  var plan=RequestedAnalysis.Prepare(syntax);Assert.True(plan.Success);
  foreach(var operation in plan.Operations.Where(o=>o.Kind is "ac" or "tran"))
  {
   using var deadline=new CancellationTokenSource(TimeSpan.FromSeconds(30));
   var response=await new SimulationClient(Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE")!).RunAsync(Assert.Single(operation.Requests),deadline.Token);
   var payload=response.Payload.GetRawText();
   var folder=Path.Combine(Environment.GetEnvironmentVariable("SPICE_CORPUS_TEST_ROOT")!,"diffamp-refusal-"+Guid.NewGuid().ToString("N"));Directory.CreateDirectory(folder);
   await File.WriteAllTextAsync(Path.Combine(folder,operation.Kind+".response.json"),payload);
   Assert.False(response.Succeeded);Assert.True(payload.Contains("VBIC is qualified for DC only",StringComparison.Ordinal),payload);
  }
 }
}
/// <summary>Original dynamic refusal needs the actual trusted DC module and engine, not a mock.</summary>
public sealed class SineDynamicNativeFactAttribute:FactAttribute
{
 public SineDynamicNativeFactAttribute(){if(!File.Exists(Environment.GetEnvironmentVariable("SPICE_SINE_ORIGINAL"))||!File.Exists(Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE"))||!File.Exists(Environment.GetEnvironmentVariable("SPICE_VBIC_HOST"))||!Directory.Exists(Environment.GetEnvironmentVariable("SPICE_VBIC_LOG_ROOT"))||!Directory.Exists(Environment.GetEnvironmentVariable("SPICE_CORPUS_TEST_ROOT")))Skip="Set hash-pinned original, engine, trusted VBIC module and existing E: diagnostic/artifact roots for the dynamic-refusal check.";}
}
