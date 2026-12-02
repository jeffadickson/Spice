using System.Security.Cryptography;
using System.Text.Json;
namespace Simulator.RequestedQualification;

/// <summary>Recorded build provenance for the selected ABI3 model module; this is identity checking, not a substitute for native qualification.</summary>
internal static class LtraModuleProvenance
{
    // Defer validation until SourcePaths is enumerated, keeping every inventory
    // consumer subject to the same missing/stale-manifest refusal.
    internal static IEnumerable<string> Paths()
    {
        foreach(var path in Validate())yield return path;
    }
    private static string[] Validate()
    {
        var selected=Environment.GetEnvironmentVariable("SPICE_LTRA_HOST");
        if(string.IsNullOrEmpty(selected))return [];
        try
        {
            if(!Path.IsPathFullyQualified(selected)||!File.Exists(selected))throw Invalid("module_path");
            var module=Path.GetFullPath(selected);var code=Path.GetDirectoryName(module)!;
            var root=Directory.GetParent(code)?.FullName??throw Invalid("build_root");
            var manifest=Path.Combine(root,"build-manifest.json");
            if(!File.Exists(manifest)||new FileInfo(manifest).Length>4*1024*1024)throw Invalid("manifest_missing_or_budget");
            using var document=JsonDocument.Parse(File.ReadAllText(manifest));var data=document.RootElement;
            if(Text(data,"abi_version")!="0x00030000"||Text(data,"pin")!="e8285746c73a8229cf922487c8ccfcf6bea61bce")throw Invalid("abi_or_pin");
            var paths=new List<string>{module,manifest};
            CheckFile(module,Text(data,"dll_sha256"));
            var compiler=Text(data,"compiler");
            if(!Path.IsPathFullyQualified(compiler))throw Invalid("compiler_path");
            CheckFile(compiler,Text(data,"compiler_sha256"));paths.Add(compiler);
            var config=Path.Combine(root,"include","ngspice","config.h");CheckFile(config,Text(data,"config_sha256"));paths.Add(config);
            ReadEntries("inputs",["ltraload.c","ltraacct.c","ltratemp.c","ltramisc.c","ltradefs.h","ltraext.h"],true);
            ReadEntries("owned",["provider.c","proof.c","cache.c","cache-proof.c","ltra_abi.h","abi.h"],true);
            // The build manifest records stock header and controller-policy hashes
            // from the pinned external checkout. It does not retain their paths;
            // these identities are manifest-bound, not rehashed source files.
            ReadEntries("policy_inputs",["ltra.c","ltratrun.c","ltrampar.c"],false);
            ReadEntries("headers",["ngspice.h","cktdefs.h","ifsim.h","sperror.h"],false);
            return paths.Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
            void ReadEntries(string field,string[] required,bool present)
            {
                if(!data.TryGetProperty(field,out var entries)||entries.ValueKind!=JsonValueKind.Array||entries.GetArrayLength()>2000)throw Invalid(field);
                var names=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                foreach(var entry in entries.EnumerateArray())
                {
                    var name=Text(entry,"path");var hash=Text(entry,"sha256");
                    if(name.Length==0||name is "." or ".."||name.IndexOfAny(['/', '\\', ':'])>=0||!names.Add(name)||!ValidHash(hash))throw Invalid(field+"_identity");
                    if(present){var path=Path.Combine(code,name);CheckFile(path,hash);paths.Add(path);}
                }
                if(required.Any(name=>!names.Contains(name)))throw Invalid(field+"_required");
            }
        }
        catch(Exception error)when(error is IOException or UnauthorizedAccessException or JsonException or InvalidOperationException or ArgumentException)
        {throw new InvalidDataException("invalid_ltra_build_provenance",error);}
    }
    private static string Text(JsonElement value,string name)=>value.TryGetProperty(name,out var property)&&property.ValueKind==JsonValueKind.String
        ?property.GetString()!:throw Invalid(name);
    private static bool ValidHash(string value)=>value.Length==64&&value.All(char.IsAsciiHexDigit);
    private static void CheckFile(string path,string expected)
    {
        if(!ValidHash(expected)||!File.Exists(path))throw Invalid("file_identity");
        using var stream=File.OpenRead(path);var hash=Convert.ToHexStringLower(SHA256.HashData(stream));
        if(!hash.Equals(expected,StringComparison.OrdinalIgnoreCase))throw Invalid("file_hash");
    }
    private static InvalidDataException Invalid(string detail)=>new("invalid_ltra_build_provenance:"+detail);
}
