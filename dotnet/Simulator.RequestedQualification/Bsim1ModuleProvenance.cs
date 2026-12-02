using System.Security.Cryptography;
using System.Text.Json;
namespace Simulator.RequestedQualification;

/// <summary>Hash-binds a selected trusted level4 module and its actual copied build inputs.
/// This records model provenance; it does not establish product numerical conformance.</summary>
internal static class Bsim1ModuleProvenance
{
    internal static IEnumerable<string> Paths(){foreach(var path in Validate())yield return path;}
    private static string[] Validate()
    {
        var selected=Environment.GetEnvironmentVariable("SPICE_BSIM1_HOST");if(string.IsNullOrEmpty(selected))return [];
        try
        {
            if(!Path.IsPathFullyQualified(selected)||!File.Exists(selected))throw Invalid("module_path");
            var module=Path.GetFullPath(selected);var code=Path.GetDirectoryName(module)!;var root=Directory.GetParent(code)?.FullName??throw Invalid("build_root");
            var manifest=Path.Combine(root,"build-manifest.json");
            if(!File.Exists(manifest)||new FileInfo(manifest).Length>4*1024*1024)throw Invalid("manifest_missing_or_budget");
            using var document=JsonDocument.Parse(File.ReadAllText(manifest));var data=document.RootElement;
            if(Text(data,"source_commit")!="e8285746c73a8229cf922487c8ccfcf6bea61bce"||Text(data,"lineage")!="ngspice47+ BSIM1 level4")throw Invalid("pin_or_lineage");
            var paths=new List<string>{module,manifest};Check(module,Text(data,"provider_sha256"));
            var compiler=Text(data,"compiler");if(!Path.IsPathFullyQualified(compiler))throw Invalid("compiler_path");Check(compiler,Text(data,"compiler_sha256"));paths.Add(compiler);
            ReadEntries("compiled",code,["provider.c","provider.h","b1ld.c","b1set.c","b1temp.c","b1eval.c","b1mpar.c","b1par.c","b1.c","b1moscap.c","devsup.c","ngspice_glue.c","bsim1def.h","bsim1ext.h","bsim1itf.h"]);
            ReadEntries("owned_headers",root,["include/spice.h","include/util.h","include/ngspice/config.h"]);
            return paths.Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
            void ReadEntries(string field,string directory,string[] required)
            {
                if(!data.TryGetProperty(field,out var entries)||entries.ValueKind!=JsonValueKind.Array||entries.GetArrayLength()>2000)throw Invalid(field);
                var names=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                foreach(var entry in entries.EnumerateArray())
                {
                    var name=Text(entry,"path").Replace('\\','/');
                    // Permit nested include paths, but every resolved file must stay
                    // under the manifest-owned root and must have one identity.
                    if(name.Length==0||Path.IsPathRooted(name)||name.Split('/', '\\').Any(part=>part is "" or "." or "..")||!names.Add(name))throw Invalid(field+"_identity");
                    var file=Path.GetFullPath(Path.Combine(directory,name));
                    if(!file.StartsWith(Path.TrimEndingDirectorySeparator(Path.GetFullPath(directory))+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase))throw Invalid(field+"_escape");
                    Check(file,Text(entry,"sha256"));paths.Add(file);
                }
                if(required.Any(name=>!names.Contains(name)))throw Invalid(field+"_required");
            }
        }
        catch(Exception e)when(e is IOException or UnauthorizedAccessException or JsonException or InvalidOperationException or ArgumentException)
        {throw new InvalidDataException("invalid_bsim1_build_provenance",e);}
    }
    private static string Text(JsonElement value,string name)=>value.TryGetProperty(name,out var p)&&p.ValueKind==JsonValueKind.String?p.GetString()!:throw Invalid(name);
    private static void Check(string path,string hash)
    {
        if(hash.Length!=64||!hash.All(char.IsAsciiHexDigit)||!File.Exists(path))throw Invalid("file_identity");
        using var stream=File.OpenRead(path);if(!Convert.ToHexStringLower(SHA256.HashData(stream)).Equals(hash,StringComparison.OrdinalIgnoreCase))throw Invalid("file_hash");
    }
    private static InvalidDataException Invalid(string field)=>new("invalid_bsim1_"+field);
}
