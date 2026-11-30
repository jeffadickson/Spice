using System.Diagnostics;
using System.Security.Cryptography;
using System.Text.Json;
using FsCheck.Xunit;
using Simulator.CampaignSupport;
using Xunit;
namespace Simulator.CampaignSupport.Tests;

public sealed class SnapshotTests
{
 static string Artifacts {get{var root=Environment.GetEnvironmentVariable("SPICE_SNAPSHOT_TEST_ROOT")??Environment.GetEnvironmentVariable("CODEX_ARTIFACT_ROOT")??(OperatingSystem.IsWindows()?"E:/Artifacts":Path.GetTempPath());
  if(!Directory.Exists(root))throw new DirectoryNotFoundException(root);return Path.GetFullPath(root);}}
 [Theory]
 [InlineData("../escape")][InlineData("src/../../escape")][InlineData("/absolute")][InlineData("C:relative")]
 [InlineData("src\\alias")][InlineData("a//b")][InlineData("a/./b")][InlineData(".git/config")][InlineData("a/")]
 public void Unsafe_inventory_paths_fail_before_copy(string path)=>Assert.Throws<InvalidDataException>(()=>SourceSnapshot.ParseInventory(Artifacts,path+'\0'));
 [Fact] public void Missing_terminator_and_duplicate_identity_are_not_silently_repaired(){
  Assert.Empty(SourceSnapshot.ParseInventory(Artifacts,""));
  Assert.Throws<InvalidDataException>(()=>SourceSnapshot.ParseInventory(Artifacts,"src/lib.rs"));
  Assert.Throws<InvalidDataException>(()=>SourceSnapshot.ParseInventory(Artifacts,"src/lib.rs\0src/lib.rs\0"));
 }
 [Property(MaxTest=64,Replay="20261130,13")]
 public void Nul_inventory_preserves_spaces_unicode_and_ordinal_order(uint number){
  var names=new[]{"native/μ space "+number+"/lib.rs","build.rs",".cargo/config.toml"};
  Assert.Equal(names.OrderBy(n=>n,StringComparer.Ordinal),SourceSnapshot.ParseInventory(Artifacts,string.Join('\0',names)+'\0'));
 }
 [Fact] public async Task Captures_native_build_configuration_dirty_and_untracked_bytes(){
  using var f=new Fixture();f.Write("src/lib.rs","dirty current bytes");f.Write("src/new module.rs","new module");f.Write("ignored/cache.bin","not source");
  var manifest=await SourceSnapshot.CaptureAsync(f.Root,f.Outputs,f.Metadata());
  foreach(var name in new[]{"native/witness/Cargo.toml","native/witness/lib.rs","build.rs",".cargo/config.toml","root-build.props","src/new module.rs"})Assert.Contains(name,manifest.Hashes.Keys);
  Assert.DoesNotContain("ignored/cache.bin",manifest.Hashes.Keys);
  foreach(var (name,hash) in manifest.Hashes)foreach(var output in f.Outputs)Assert.Equal(hash,Convert.ToHexStringLower(SHA256.HashData(File.ReadAllBytes(Path.Combine(output,name)))));
  Assert.Equal("dirty current bytes",File.ReadAllText(Path.Combine(f.Outputs[0],"src/lib.rs")));
 }
 [Fact] public async Task Deleted_optional_source_stays_deleted(){using var f=new Fixture();File.Delete(Path.Combine(f.Root,"optional.txt"));
  var m=await SourceSnapshot.CaptureAsync(f.Root,f.Outputs,f.Metadata());Assert.DoesNotContain("optional.txt",m.Hashes.Keys);}
 [Fact] public async Task Missing_local_manifest_and_ignored_target_are_explicit_failures(){using var f=new Fixture();
  File.Delete(Path.Combine(f.Root,"native/witness/Cargo.toml"));
  await Assert.ThrowsAsync<InvalidDataException>(()=>SourceSnapshot.CaptureAsync(f.Root,f.Outputs,f.Metadata()));
  Assert.All(f.Outputs,o=>Assert.Empty(Directory.EnumerateFileSystemEntries(o)));
 }
 [Fact] public void External_local_package_is_not_replaced_with_unknown_data(){using var f=new Fixture();
  var metadata=f.Metadata(Path.Combine(f.Base,"outside","Cargo.toml"));
  Assert.Throws<InvalidDataException>(()=>SourceSnapshot.ValidateCargoInputs(f.Root,new[]{"Cargo.toml","src/lib.rs"},metadata));}
 [Fact] public async Task Occupied_destination_preserves_user_file(){using var f=new Fixture();var sentinel=Path.Combine(f.Outputs[0],"user.txt");File.WriteAllText(sentinel,"keep");
  await Assert.ThrowsAsync<IOException>(()=>SourceSnapshot.CaptureAsync(f.Root,f.Outputs,f.Metadata()));Assert.Equal("keep",File.ReadAllText(sentinel));}
 [Fact] public async Task Duplicate_destinations_and_source_overwrite_are_rejected(){using var f=new Fixture();
  await Assert.ThrowsAsync<IOException>(()=>SourceSnapshot.CaptureAsync(f.Root,new[]{f.Outputs[0],f.Outputs[0]},f.Metadata()));
  await Assert.ThrowsAsync<IOException>(()=>SourceSnapshot.CaptureAsync(f.Root,new[]{f.Root},f.Metadata()));}
 [Theory][InlineData("edit")][InlineData("add")][InlineData("delete")][InlineData("copy")]
 public async Task Observable_source_or_copy_races_cannot_be_published_as_verified(string change){using var f=new Fixture();
  await Assert.ThrowsAsync<IOException>(()=>SourceSnapshot.CaptureAsync(f.Root,f.Outputs,f.Metadata(),entry=>{
   if(entry.RelativePath!="src/lib.rs")return;
   if(change=="edit")f.Write("src/lib.rs","changed after copy");
   if(change=="add")f.Write("new-input.txt","late");
   if(change=="delete")File.Delete(Path.Combine(f.Root,"optional.txt"));
   if(change=="copy")File.WriteAllText(Path.Combine(f.Outputs[0],"src/lib.rs"),"corrupt copy");
  }));
 }
 [Fact] public async Task Cancellation_does_not_publish_files(){using var f=new Fixture();using var cancel=new CancellationTokenSource();cancel.Cancel();
  await Assert.ThrowsAnyAsync<OperationCanceledException>(()=>SourceSnapshot.CaptureAsync(f.Root,f.Outputs,f.Metadata(),cancellation:cancel.Token));}

 [Fact] public async Task Partial_second_copy_retains_intended_hash_without_claiming_a_manifest(){using var f=new Fixture();var observed=new List<SnapshotEntry>();
  await Assert.ThrowsAsync<IOException>(()=>SourceSnapshot.CaptureAsync(f.Root,f.Outputs,f.Metadata(),entry=>{
   observed.Add(entry);if(entry.RelativePath==".cargo/config.toml")File.WriteAllText(Path.Combine(f.Outputs[1],"Cargo.lock"),"existing sentinel");
  }));
  var failed=Assert.Single(observed,e=>e.RelativePath=="Cargo.lock");
  Assert.Equal(Convert.ToHexStringLower(SHA256.HashData(File.ReadAllBytes(Path.Combine(f.Outputs[0],"Cargo.lock")))),failed.Sha256);
  Assert.Equal("existing sentinel",File.ReadAllText(Path.Combine(f.Outputs[1],"Cargo.lock")));
 }
 [Fact] public async Task Mid_copy_cancellation_preserves_partial_evidence_and_never_returns_a_manifest(){using var f=new Fixture();using var cancel=new CancellationTokenSource();
  var observed=new List<SnapshotEntry>();await Assert.ThrowsAnyAsync<OperationCanceledException>(()=>SourceSnapshot.CaptureAsync(f.Root,f.Outputs,f.Metadata(),e=>{observed.Add(e);cancel.Cancel();},cancel.Token));
  Assert.Single(observed);Assert.All(f.Outputs,o=>Assert.True(File.Exists(Path.Combine(o,observed[0].RelativePath))));
 }
 [Fact] public async Task Ignored_generated_local_target_is_not_silently_missing(){using var f=new Fixture();f.Write("ignored/generated.rs","required build input");
  var metadata=System.Text.Json.Nodes.JsonNode.Parse(f.Metadata())!;metadata["packages"]![0]!["targets"]![0]!["src_path"]=Path.Combine(f.Root,"ignored/generated.rs");
  await Assert.ThrowsAsync<InvalidDataException>(()=>SourceSnapshot.CaptureAsync(f.Root,f.Outputs,metadata.ToJsonString()));
  Assert.All(f.Outputs,o=>Assert.Empty(Directory.EnumerateFileSystemEntries(o)));
 }
 sealed class Fixture:IDisposable
 {
  public string Base{get;} public string Root{get;} public string[] Outputs{get;}
  public Fixture(){Base=Path.Combine(Artifacts,"snapshot-tests-"+Guid.NewGuid().ToString("N"));Directory.CreateDirectory(Base);Root=Path.Combine(Base,"source");Directory.CreateDirectory(Root);
   Outputs=[Path.Combine(Base,"archive"),Path.Combine(Base,"build")];foreach(var p in Outputs)Directory.CreateDirectory(p);
   Write(".gitignore","/ignored/\n/work/\n");Write("Cargo.toml","manifest fixture");Write("Cargo.lock","lock fixture");Write("src/lib.rs","original");Write("optional.txt","optional");
   Write("native/witness/Cargo.toml","native manifest");Write("native/witness/lib.rs","native library");Write("build.rs","build script");Write(".cargo/config.toml","configuration");Write("root-build.props","managed root build input");
   Git("init");Git("add",".");
  }
  public void Write(string name,string text){var path=Path.Combine(Root,name);var parent=Path.GetDirectoryName(path)!;if(!Directory.Exists(parent))Directory.CreateDirectory(parent);File.WriteAllText(path,text);}
  void Git(params string[] args){var p=new ProcessStartInfo("git"){WorkingDirectory=Root,UseShellExecute=false,RedirectStandardOutput=true,RedirectStandardError=true};p.ArgumentList.Add("-c");p.ArgumentList.Add("safe.directory="+Root);foreach(var a in args)p.ArgumentList.Add(a);
   using var process=Process.Start(p)!;var output=process.StandardOutput.ReadToEndAsync();var error=process.StandardError.ReadToEndAsync();if(!process.WaitForExit(10000)){process.Kill(true);throw new IOException("Fixture Git timeout");}Task.WaitAll(output,error);if(process.ExitCode!=0)throw new IOException(error.Result);}
  public string Metadata(string? nativeManifest=null)
  {
   var packages=new[]{
    new{source=(string?)null,manifest_path=Path.Combine(Root,"Cargo.toml"),targets=new[]{new{src_path=Path.Combine(Root,"src/lib.rs")},new{src_path=Path.Combine(Root,"build.rs")}}},
    new{source=(string?)null,manifest_path=nativeManifest??Path.Combine(Root,"native/witness/Cargo.toml"),targets=new[]{new{src_path=Path.Combine(Root,"native/witness/lib.rs")}}}
   };
   return JsonSerializer.Serialize(new{packages});
  }
  public void Dispose(){var full=Path.GetFullPath(Base);if(!full.StartsWith(Artifacts+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase))throw new IOException("Fixture cleanup escaped artifact root");// Git objects are intentionally read-only. Clear only this owned fixture tree before removing it.
   foreach(var file in Directory.EnumerateFiles(full,"*",SearchOption.AllDirectories))File.SetAttributes(file,File.GetAttributes(file)&~FileAttributes.ReadOnly);
   Directory.Delete(full,true);}
 }
}
