using System.Reflection;
using System.Runtime.CompilerServices;
using System.Text.Json.Nodes;
using Xunit;
namespace Simulator.Frontend.Tests;
[Collection("GP native module environment")]
public sealed class GummelPoonProvenanceTests
{
 private static string Checkout([CallerFilePath]string file="")=>Directory.GetParent(Path.GetDirectoryName(file)!)!.Parent!.FullName;
 private static string[] Validate(){var type=typeof(Simulator.RequestedQualification.RequestedCorpus).Assembly.GetType("Simulator.RequestedQualification.GummelPoonModuleProvenance",true)!;return ((IEnumerable<string>)type.GetMethod("Paths",BindingFlags.Static|BindingFlags.NonPublic)!.Invoke(null,[Checkout()])!).ToArray();}
 [GpNativeFact] public void ActualSelectedModuleBindsOwnedNativeHeadersCompilerAndSupportSource(){var paths=Validate();Assert.Contains(paths,p=>p.EndsWith("provider.h",StringComparison.OrdinalIgnoreCase));Assert.Contains(paths,p=>p.EndsWith("devsup.c",StringComparison.OrdinalIgnoreCase));Assert.Contains(paths,p=>p.EndsWith("config.h",StringComparison.OrdinalIgnoreCase));Assert.True(paths.Length>90);}
 [GpNativeTheory][InlineData("pin")][InlineData("module")][InlineData("compiler")][InlineData("proof")][InlineData("path")][InlineData("support")][InlineData("include")]
 public void MalformedCapsuleCannotClaimSelectedSourceIdentity(string fault)
 {
  var selected=Environment.GetEnvironmentVariable("SPICE_GP_HOST")??throw new InvalidOperationException("Explicit qualified GP module required.");var original=Directory.GetParent(Path.GetDirectoryName(selected)!)!.FullName;
  var parent=Environment.GetEnvironmentVariable("CODEX_ARTIFACT_ROOT")??"E:/Artifacts";Assert.True(Directory.Exists(parent));var root=Path.Combine(parent,"Spice-gp-provenance-fixture-"+Guid.NewGuid().ToString("N"));Directory.CreateDirectory(root);Directory.CreateDirectory(Path.Combine(root,"code"));Directory.CreateDirectory(Path.Combine(root,"include","ngspice"));
  var manifest=JsonNode.Parse(File.ReadAllText(Path.Combine(original,"build-manifest.json")))!.AsObject();
  foreach(var field in new[]{"compiled","owned_headers"})foreach(var entry in manifest[field]!.AsArray()){var name=entry!["path"]!.GetValue<string>();var from=Path.Combine(field=="compiled"?Path.Combine(original,"code"):original,name);var to=Path.Combine(field=="compiled"?Path.Combine(root,"code"):root,name);Directory.CreateDirectory(Path.GetDirectoryName(to)!);File.Copy(from,to);}
  var module=Path.Combine(root,"code",Path.GetFileName(selected));File.Copy(selected,module);
  foreach(var entry in manifest["actual_includes"]!.AsArray()){var name=entry!["path"]!.GetValue<string>();if(name.StartsWith(original+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase))entry["path"]=root+name[original.Length..];}
  switch(fault){case "pin":manifest["source_commit"]=new string('a',40);break;case "module":manifest["provider_sha256"]=new string('0',64);break;case "compiler":manifest["compiler_sha256"]=new string('0',64);break;case "proof":manifest["flags"]!.AsArray().Add("/DGP_PROOF");break;case "path":manifest["compiled"]![0]!["path"]="../escape.c";break;case "support":var support=manifest["original"]!.AsArray().Single(n=>n!["path"]!.GetValue<string>().EndsWith("/devsup.c",StringComparison.Ordinal));support!["sha256"]=new string('0',64);break;default:manifest["actual_includes"]![0]!["sha256"]=new string('0',64);break;}
  File.WriteAllText(Path.Combine(root,"build-manifest.json"),manifest.ToJsonString());
  try{Environment.SetEnvironmentVariable("SPICE_GP_HOST",module);var error=Assert.Throws<TargetInvocationException>(()=>Validate());Assert.IsType<InvalidDataException>(error.InnerException);}finally{Environment.SetEnvironmentVariable("SPICE_GP_HOST",selected);}
 }
}
