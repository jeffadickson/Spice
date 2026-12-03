using System.Security.Cryptography;
using System.Text.Json;
namespace Simulator.RequestedQualification;

/// <summary>Qualification provenance for an explicitly selected trusted GP DC module. Hash identity does not establish numerical conformance.</summary>
internal static class GummelPoonModuleProvenance
{
 internal static IEnumerable<string> Paths(string checkout)
 {
  var selected=Environment.GetEnvironmentVariable("SPICE_GP_HOST");if(string.IsNullOrEmpty(selected))return [];
  try{
   if(!Path.IsPathFullyQualified(selected)||!File.Exists(selected))throw Bad("module_path");
   var module=Path.GetFullPath(selected);var code=Path.GetDirectoryName(module)!;var root=Directory.GetParent(code)?.FullName??throw Bad("build_root");var manifest=Path.Combine(root,"build-manifest.json");
   if(!File.Exists(manifest)||new FileInfo(manifest).Length>4*1024*1024)throw Bad("manifest_budget");
   using var document=JsonDocument.Parse(File.ReadAllText(manifest));var data=document.RootElement;
   if(Text(data,"source_commit")!="e8285746c73a8229cf922487c8ccfcf6bea61bce"||Text(data,"lineage")!="ngspice47+ classic Gummel-Poon BJT DC"||data.GetProperty("coverage").ValueKind!=JsonValueKind.False)throw Bad("source_profile");
   if(!data.TryGetProperty("flags",out var flags)||flags.ValueKind!=JsonValueKind.Array||flags.EnumerateArray().Any(f=>f.ValueKind!=JsonValueKind.String||f.GetString()!.Contains("GP_PROOF",StringComparison.OrdinalIgnoreCase)))throw Bad("proof_or_invalid_build_flags");
   var paths=new List<string>{module,manifest};Check(module,Text(data,"provider_sha256"));
   var compiler=Text(data,"compiler");if(!Path.IsPathFullyQualified(compiler))throw Bad("compiler_path");Check(compiler,Text(data,"compiler_sha256"));paths.Add(compiler);
   var compiled=Entries("compiled",code,["provider.c","provider.h","ngspice_glue.c","bjtsetup.c","bjttemp.c","bjtload.c","bjtmpar.c","bjtparam.c","bjt.c","bjtdefs.h","bjtext.h","devsup.c"]);
   Entries("owned_headers",root,["include/spice.h","include/util.h","include/ngspice/config.h"]);
   // Wrapper/header/glue must correspond to the owned, versioned package rather
   // than an arbitrary sibling declaring the same model identity.
   foreach(var name in new[]{"provider.c","provider.h","ngspice_glue.c"}){var owned=Path.Combine(checkout,"evaluation","GummelPoon.Kernel",name);Check(owned,compiled[name]);paths.Add(owned);}
   var native=new[]{"bjtsetup.c","bjttemp.c","bjtload.c","bjtmpar.c","bjtparam.c","bjt.c","bjtdefs.h","bjtext.h"};
   var nativePaths=native.Select(n=>"src/spicelib/devices/bjt/"+n).Append("src/spicelib/devices/devsup.c").ToArray();
   var original=Entries("original",null,nativePaths);
   foreach(var path in nativePaths)if(!original[path].Equals(compiled[Path.GetFileName(path)],StringComparison.OrdinalIgnoreCase))throw Bad("native_source_correspondence");
   if(!data.TryGetProperty("actual_includes",out var includes)||includes.ValueKind!=JsonValueKind.Array||includes.GetArrayLength() is <1 or >4096)throw Bad("includes_budget");
   var members=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
   foreach(var entry in includes.EnumerateArray()){var file=Text(entry,"path");if(!Path.IsPathFullyQualified(file)||!members.Add(Path.GetFullPath(file)))throw Bad("include_identity");Check(file,Text(entry,"sha256"));paths.Add(file);}
   foreach(var name in new[]{"provider.h","bjtdefs.h","bjtext.h"})if(!members.Contains(Path.GetFullPath(Path.Combine(code,name))))throw Bad("required_compiled_header");
   foreach(var name in new[]{"ngspice/config.h"})if(!members.Contains(Path.GetFullPath(Path.Combine(root,"include",name))))throw Bad("required_compatibility_header");
   return paths.Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
   Dictionary<string,string> Entries(string field,string? directory,string[] required){
    if(!data.TryGetProperty(field,out var entries)||entries.ValueKind!=JsonValueKind.Array||entries.GetArrayLength()>4096)throw Bad(field);
    var result=new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase);
    foreach(var entry in entries.EnumerateArray()){var name=Text(entry,"path").Replace('\\','/');var hash=Text(entry,"sha256");if(name.Length==0||Path.IsPathRooted(name)||name.Split('/').Any(p=>p is "" or "." or "..")||!result.TryAdd(name,hash))throw Bad(field+"_identity");if(hash.Length!=64||!hash.All(char.IsAsciiHexDigit))throw Bad("hash_shape");if(directory!=null){var file=Path.GetFullPath(Path.Combine(directory,name));if(!file.StartsWith(Path.TrimEndingDirectorySeparator(Path.GetFullPath(directory))+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase))throw Bad("path_escape");Check(file,hash);paths.Add(file);}}
    if(result.Count!=required.Length||required.Any(n=>!result.ContainsKey(n)))throw Bad(field+"_membership");return result;
   }
  }catch(Exception e)when(e is IOException or UnauthorizedAccessException or JsonException or InvalidOperationException or ArgumentException or KeyNotFoundException){throw new InvalidDataException("invalid_gummel_poon_build_provenance",e);}
 }
 private static string Text(JsonElement value,string name)=>value.TryGetProperty(name,out var p)&&p.ValueKind==JsonValueKind.String?p.GetString()!:throw Bad(name);
 private static void Check(string path,string hash){if(hash.Length!=64||!hash.All(char.IsAsciiHexDigit)||!File.Exists(path))throw Bad("file_identity");using var stream=File.OpenRead(path);if(!Convert.ToHexStringLower(SHA256.HashData(stream)).Equals(hash,StringComparison.OrdinalIgnoreCase))throw Bad("file_hash");}
 private static InvalidDataException Bad(string field)=>new("invalid_gummel_poon_"+field);
}
