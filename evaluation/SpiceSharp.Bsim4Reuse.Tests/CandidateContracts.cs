using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Nodes;
using FsCheck.Xunit;
using Xunit;
[assembly:CollectionBehavior(DisableTestParallelization=true)]

/// <summary>Boundary and independently clamped-source checks for the candidate harness.</summary>
public sealed class CandidateContracts
{
 [Fact] public void Unknown_model_parameters_publish_refusal_without_samples(){using var c=new Case();c.Job["model_parameters"]!["TYPO"]=1;Assert.Equal(2,c.Run());Assert.Equal("parameter_refused",c.Result.GetProperty("status").GetString());Assert.Equal(0,c.Result.GetProperty("samples").GetArrayLength());}
 [Fact] public void Changed_source_is_not_a_candidate_success(){using var c=new Case();File.AppendAllText(c.Source,"changed");Assert.Equal(2,c.Run());Assert.Equal("failed",c.Result.GetProperty("status").GetString());Assert.Contains("source provenance differs",c.Result.GetProperty("diagnostics")[0].GetString());}
 [Fact] public void Empty_replay_grid_is_explicitly_invalid(){using var c=new Case();c.Job["replay_points"]=JsonNode.Parse("[[]]");Assert.Equal(2,c.Run());Assert.Contains("invalid replay grid",c.Result.GetProperty("diagnostics")[0].GetString());}
 [Fact] public void Existing_output_is_preserved(){using var c=new Case();File.WriteAllText(c.Output,"sentinel");Assert.Throws<IOException>(()=>c.Run());Assert.Equal("sentinel",File.ReadAllText(c.Output));}
 [Property(MaxTest=64,Replay="7011,2026113007")]
 public void Explicit_replay_preserves_independent_clamped_source_values(int seed){using var c=new Case();double v=(seed%1001)/1000.0;c.Job["replay_points"]=JsonSerializer.SerializeToNode(new[]{new[]{v-.1,v,v+.1}});Assert.Equal(0,c.Run());var samples=c.Result.GetProperty("samples");Assert.Equal(3,samples.GetArrayLength());for(var i=0;i<3;i++){Assert.InRange(Math.Abs(samples[i].GetProperty("v(g)").GetDouble()-(v+(i-1)*.1)),0,1e-12);Assert.Equal(0,samples[i].GetProperty("v(d)").GetDouble());}}
 private sealed class Case:IDisposable{
  private readonly string directory;public string Source{get;}public string Output{get;}public JsonObject Job{get;}public JsonElement Result { get {using var document=JsonDocument.Parse(File.ReadAllText(Output));return document.RootElement.Clone();}}
  public Case(){var root=Environment.GetEnvironmentVariable("SPICE_BSIM4_TEST_ROOT")??throw new InvalidOperationException("Set an existing E: test root");if(!Directory.Exists(root))throw new DirectoryNotFoundException(root);directory=Path.Combine(root,Guid.NewGuid().ToString("N"));Directory.CreateDirectory(directory);Source=Path.Combine(directory,"source.txt");Output=Path.Combine(directory,"result.json");File.WriteAllText(Source,"bounded fixture identity");var hash=Convert.ToHexStringLower(SHA256.HashData(File.ReadAllBytes(Source)));Job=JsonSerializer.SerializeToNode(new{original_path=Source,original_sha256=hash,expanded_path=Source,expanded_sha256=hash,model_name="model",polarity=1,declared_version="4.8.1",instance_name="M",ports=new[]{"d","g","0","0"},model_parameters=new Dictionary<string,double>{{"level",14},{"version",4.81}},instance_parameters=new Dictionary<string,double>{{"w",1e-5},{"l",1e-6}},sources=new[]{new{name="VG",p="g",n="0",value=0.0},new{name="VD",p="d",n="0",value=0.0}},sweeps=new[]{new{source="VG",start=0.0,stop=1.0,step=.5}},temperature_celsius=27.0})!.AsObject();}
  public int Run(){var input=Path.Combine(directory,"job.json");File.WriteAllText(input,Job.ToJsonString());return Bsim4ReuseWorker.Run([input,Output]);}
  // Preserve the bounded artifacts for inspection; the campaign owns retention.
  public void Dispose(){}
 }
}
