using System.Globalization;
using System.Security.Cryptography;
using System.Text.Json;
using SpiceSharp;
using SpiceSharp.Components;
using SpiceSharp.Entities;
using SpiceSharp.Simulations;

return Bsim4ReuseWorker.Run(args);

/// <summary>Bounded candidate-only model screen, separate from the native simulator.</summary>
public static class Bsim4ReuseWorker
{
 /// <summary>Executes a typed assessment job and writes explicit outcomes; never overwrites results.</summary>
 public static int Run(string[] args)
 {
// Assessment-only worker. Jobs come from the existing generated SPICE parser;
// this worker neither parses SPICE nor becomes a production model provider.
if(args is not [var input,var output])throw new ArgumentException("Expected bounded job and fresh result");
if(!File.Exists(input)||new FileInfo(input).Length>1048576||File.Exists(output)||!Directory.Exists(Path.GetDirectoryName(Path.GetFullPath(output))))throw new IOException("Invalid input/output boundary");
var options=new JsonSerializerOptions{PropertyNamingPolicy=JsonNamingPolicy.SnakeCaseLower,PropertyNameCaseInsensitive=true,WriteIndented=true};
var job=JsonSerializer.Deserialize<Job>(File.ReadAllText(input),options)??throw new InvalidDataException("empty job");
var samples=new List<Dictionary<string,double>>();var refused=new List<string>();var diagnostics=new List<string>();
var status="unavailable";
try{
 if(job.Sources.Length is <1 or >8||job.Ports.Length!=4||job.Sweeps.Length is <1 or >2||job.ModelParameters.Count>1000||job.InstanceParameters.Count>32)throw new InvalidDataException("job profile budget");
 if(!File.Exists(job.OriginalPath)||Hash(job.OriginalPath)!=job.OriginalSha256||!File.Exists(job.ExpandedPath)||Hash(job.ExpandedPath)!=job.ExpandedSha256)throw new InvalidDataException("source provenance differs");
 if(!double.IsFinite(job.TemperatureCelsius)||job.TemperatureCelsius<=-273.15)throw new InvalidDataException("invalid Celsius temperature");
 if(job.ReplayPoints is {} grid&&(grid.Length!=job.Sweeps.Length||grid.Any(p=>p is null||p.Length is <1 or >10001||p.Any(v=>!double.IsFinite(v)))))throw new InvalidDataException("invalid replay grid");
var model=new BSIM4Model(job.ModelName);
 model.Parameters.CheckPath=Path.Combine(Path.GetDirectoryName(Path.GetFullPath(output))!,Path.GetFileNameWithoutExtension(output)+"-model-check.log");
 model.SetParameter(job.Polarity<0?"pmos":"nmos",true);
 foreach(var (name,value) in job.ModelParameters){
  if(name.Equals("level",StringComparison.OrdinalIgnoreCase)){if(value!=14&&value!=54)refused.Add(name);continue;}
  if(name.Equals("version",StringComparison.OrdinalIgnoreCase)){model.SetParameter("version",job.DeclaredVersion);continue;}
  Set(model,name,value);
 }
 var instance=new BSIM4(job.InstanceName,job.Ports[0],job.Ports[1],job.Ports[2],job.Ports[3]){Model=job.ModelName};
 foreach(var (name,value) in job.InstanceParameters)Set(instance,name,value);
 if(refused.Count>0){status="parameter_refused";}
 else{
  var entities=new List<IEntity>{model,instance};
  foreach(var s in job.Sources){if(!double.IsFinite(s.Value))throw new InvalidDataException("nonfinite source");entities.Add(new VoltageSource(s.Name,s.P,s.N,s.Value));}
  var circuit=new Circuit(entities.ToArray());
  var sweeps=job.Sweeps.Select(s=>{
   if(!double.IsFinite(s.Start)||!double.IsFinite(s.Stop)||!double.IsFinite(s.Step)||s.Step==0||(s.Stop-s.Start)/s.Step<0||Math.Abs((s.Stop-s.Start)/s.Step)>10000)throw new InvalidDataException("invalid sweep");
   var ordinal=Array.IndexOf(job.Sweeps,s);
   return new ParameterSweep(s.Source,job.ReplayPoints is null?new LinearSweep(s.Start,s.Stop,s.Step):job.ReplayPoints[ordinal]);
  }).ToArray();
  // SpiceSharp enumerates its last sweep fastest; SPICE lists inner first.
  var dc=new DC("assessment-dc",sweeps.Reverse().ToArray());
  dc.BiasingParameters.TemperatureCelsius=job.TemperatureCelsius;
  // Native defaults are retained. This is a candidate screen, not altered
  // controls intended to force a comparison to pass.
  var nodes=job.Sources.SelectMany(s=>new[]{s.P,s.N}).Concat(job.Ports).Where(n=>n!="0").Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
  var voltage=nodes.ToDictionary(n=>"v("+n+")",n=>new RealVoltageExport(dc,n));
  var current=job.Sources.ToDictionary(s=>"i("+s.Name+")",s=>new RealCurrentExport(dc,s.Name));
  foreach(var code in dc.Run(circuit,DC.ExportSweep)){
   if(samples.Count>=20000)throw new InvalidDataException("sample budget");
   var row=new Dictionary<string,double>(StringComparer.OrdinalIgnoreCase);
   foreach(var (name,export) in voltage)row.Add(name,export.Value);
   foreach(var (name,export) in current)row.Add(name,export.Value);
   if(row.Values.Any(x=>!double.IsFinite(x)))throw new InvalidDataException("nonfinite candidate output");
   samples.Add(row);
  }
  status=samples.Count>0?"executed":"no_samples";
 }
 void Set(IEntity target,string name,double value){
  if(!double.IsFinite(value))throw new InvalidDataException("nonfinite parameter");
  if(!target.TrySetParameter(name,value)&&!(value==Math.Truncate(value)&&value>=int.MinValue&&value<=int.MaxValue&&target.TrySetParameter(name,(int)value)))refused.Add(name);
 }
}catch(Exception ex){status="failed";diagnostics.Add(ex.GetType().Name+": "+ex.Message);samples.Clear();}
File.WriteAllText(output,JsonSerializer.Serialize(new{status,job.OriginalPath,job.OriginalSha256,job.ExpandedSha256,job.DeclaredVersion,refused,diagnostics,samples,
 assembly_hashes=new Dictionary<string,string>{["SpiceSharp"]=Hash(typeof(Circuit).Assembly.Location),["SpiceSharpBSIM"]=Hash(typeof(BSIM4).Assembly.Location)},
 job.TemperatureCelsius, replay_grid=job.ReplayPoints is not null,
 scope="SpiceSharpBSIM candidate full DC sweep only; not our native solver, not a repaired original or version4.8.2 qualification"},options));
return status=="executed"?0:2;
static string Hash(string path)=>Convert.ToHexStringLower(SHA256.HashData(File.ReadAllBytes(path)));
 }
}
internal sealed record Job(string OriginalPath,string OriginalSha256,string ExpandedPath,string ExpandedSha256,string ModelName,int Polarity,string DeclaredVersion,string InstanceName,string[] Ports,Dictionary<string,double> ModelParameters,Dictionary<string,double> InstanceParameters,Source[] Sources,Sweep[] Sweeps,double TemperatureCelsius,double[][]? ReplayPoints=null);
internal sealed record Source(string Name,string P,string N,double Value);
internal sealed record Sweep(string Source,double Start,double Stop,double Step);
