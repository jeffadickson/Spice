using System.Security.Cryptography;
using System.Text.Json;
using Simulator.Client;
namespace Simulator.RequestedQualification;

/// <summary>Validates the optional model-specific QC build capsule as data, never executable instructions.
/// A missing capsule is binary-only legacy evidence until a successful typed dynamic request requires QC.</summary>
internal static class VbicQcModuleProvenance
{
    private const string Pin="e8285746c73a8229cf922487c8ccfcf6bea61bce";
    private static readonly StringComparer Names=OperatingSystem.IsWindows()?StringComparer.OrdinalIgnoreCase:StringComparer.Ordinal;
    private static readonly string[] Native=["vbicsetup.c","vbictemp.c","vbicload.c","vbicmpar.c","vbicparam.c","vbic.c","vbicacld.c","vbicpzld.c","devsup.c","vbicdefs.h","vbicext.h","vbicitf.h"];
    /// <summary>Only actual successful dynamic work escalates the final immutable build-proof gate.</summary>
    internal static bool RequiresQc(SimulationRequest request,bool succeeded)=>succeeded&&(request.Analysis is Ac or Transient or TransientConfigured)&&request.Circuit.Elements.Any(e=>e is Vbic);
    internal static IEnumerable<string> Paths(bool requireQc=false)
    {
        var selected=Environment.GetEnvironmentVariable("SPICE_VBIC_HOST");
        if(string.IsNullOrEmpty(selected)){if(requireQc)throw Invalid("module_absent");return [];}
        return Validate(selected,requireQc);
    }
    /// <summary>Returns actual validated file identities for the coordinator's before/after census.
    /// Re-enumeration on every census detects membership changes as well as changed recorded hashes.</summary>
    internal static string[] Validate(string selected,bool requireQc=false)
    {
        try
        {
            var module=Absolute(selected);var paths=new HashSet<string>(Names){module};
            if(!File.Exists(module))throw Invalid("module_absent");
            var capsule=Path.ChangeExtension(module,".manifest.json");
            if(!File.Exists(capsule)){if(requireQc)throw Invalid("qc_capsule_required");return [module];}
            using var doc=Read(capsule);paths.Add(capsule);var data=doc.RootElement;
            Expect(data,"schema_version",1);Expect(data,"source_lineage",0x00470112);Expect(data,"base_abi_version",65536);Expect(data,"qc_abi_version",65536);
            Expect(data,"capability_bits",1);Expect(data,"coordinate_convention",1);Expect(data,"row_convention",1);Expect(data,"policy_flags",3);
            if(Text(data,"kind")!="vbic_qc_fixed_bias_v1"||Text(data,"source_pin")!=Pin||Text(data,"provider_dll_name")!=Path.GetFileName(module)||Number(data,"reference_current_a")!=1.0||!Boolean(data,"source_correspondence_valid"))throw Invalid("identity");
            Check(module,Text(data,"provider_dll_sha256"));
            var repository=Root(Text(data,"repository_root"));var upstream=Root(Text(data,"upstream_checkout"));var code=Root(Text(data,"compiled_code_root"));
            var writer=data.GetProperty("manifest_writer");var writerPath=Absolute(Text(writer,"path"));var source=Root(Path.GetDirectoryName(writerPath)!);
            if(Path.GetFileName(writerPath)!="Write-QcModuleManifest.ps1")throw Invalid("writer_identity");Add(writerPath,Text(writer,"sha256"));
            var owned=Entries(data,"compiled_owned_inputs","path");var tools=Entries(data,"build_tools","path");var native=Entries(data,"compiled_native_staged_allowlist","file");
            var expectedOwned=new[]{Path.Combine(source,"provider_qc.c"),Path.Combine(source,"provider_qc.h"),Path.Combine(repository,"evaluation/Vbic.Dynamic.Kernel/dynamic.c"),Path.Combine(repository,"evaluation/Vbic.Kernel/provider.c"),Path.Combine(repository,"evaluation/Vbic.Kernel/provider.h"),Path.Combine(repository,"evaluation/Vbic.Kernel/ngspice_glue.c")}.Select(Path.GetFullPath).ToArray();
            Exact(owned.Keys,expectedOwned);Exact(tools.Keys,new[]{Path.Combine(repository,"scripts/Build-VbicProvider.ps1"),Path.Combine(repository,"scripts/HostTools.ps1"),Path.Combine(source,"Run-ExportProof.ps1")}.Select(Path.GetFullPath));Exact(native.Keys,Native);
            foreach(var entry in owned){Add(entry.Key,entry.Value);Add(Relative(code,Path.GetFileName(entry.Key)),entry.Value);}
            foreach(var entry in tools)Add(entry.Key,entry.Value);
            foreach(var entry in native){Add(Relative(code,entry.Key),entry.Value);Add(Relative(upstream,entry.Key=="devsup.c"?"src/spicelib/devices/devsup.c":"src/spicelib/devices/vbic/"+entry.Key),entry.Value);}
            var compiler=data.GetProperty("compiler");Add(Absolute(Text(compiler,"path")),Text(compiler,"sha256"));var flags=Strings(compiler,"flags");
            if(!flags.Contains("/O2",StringComparer.Ordinal)||!flags.Contains("/fp:precise",StringComparer.Ordinal))throw Invalid("compiler_flags");
            var includeRoots=data.GetProperty("include_roots");Exact(includeRoots.EnumerateObject().Select(p=>p.Name),["upstream","compatibility","staged"]);
            var roots=new Dictionary<string,string>(Names){["upstream"]=Root(Text(includeRoots,"upstream")),["compatibility"]=Root(Text(includeRoots,"compatibility")),["staged"]=Root(Text(includeRoots,"staged"))};
            if(!Names.Equals(roots["upstream"],Path.GetFullPath(Path.Combine(upstream,"src/include")))||!Names.Equals(roots["compatibility"],Path.GetFullPath(Path.Combine(repository,"evaluation/Bsim482.Kernel/include"))))throw Invalid("include_root_identity");
            var inventory=data.GetProperty("conservative_include_inventory");var before=Inventory(inventory.GetProperty("before"));var after=Inventory(inventory.GetProperty("after"));Same(before,after);
            foreach(var root in roots){var recorded=before[root.Key];var actual=Files(root.Value);if(actual.Length>2000)throw Invalid("include_count");Exact(actual,recorded.Keys.Select(name=>Relative(root.Value,name)));foreach(var entry in recorded)Add(Relative(root.Value,entry.Key),entry.Value);}
            var qualification=data.GetProperty("qualification");Expect(qualification,"test_exit",0);var proofPath=Absolute(Text(qualification,"manifest_path"));Add(proofPath,Text(qualification,"manifest_sha256"));
            using var proofDoc=Read(proofPath);var proof=proofDoc.RootElement;Expect(proof,"schema_version",1);Expect(proof,"test_exit",0);
            if(Text(proof,"native_pin")!=Pin||!Boolean(proof,"source_correspondence_valid")||!Names.Equals(Absolute(Text(proof,"compiler")),Absolute(Text(compiler,"path")))||Text(proof,"compiler_sha256")!=Text(compiler,"sha256")||!Strings(proof,"flags").SequenceEqual(flags)||Text(proof,"qc_sha256")!=Text(data,"provider_dll_sha256"))throw Invalid("proof_identity");
            // Bind declared staging roots back to the actual proved compiler outputs,
            // rather than accepting a second directory of merely equal copied bytes.
            var provedModule=Absolute(Text(proof,"qc_dll"));var provedLegacy=Absolute(Text(proof,"legacy_dll"));
            if(!Names.Equals(code,Path.GetDirectoryName(provedModule))||!Names.Equals(roots["staged"],Path.GetFullPath(Path.Combine(Path.GetDirectoryName(Path.GetDirectoryName(provedLegacy))!,"include"))))throw Invalid("proved_root_identity");
            Add(Absolute(Text(proof,"qc_dll")),Text(proof,"qc_sha256"));Add(Absolute(Text(proof,"legacy_dll")),Text(proof,"legacy_sha256"));Add(Absolute(Text(proof,"executable")),Text(proof,"executable_sha256"));
            if(Text(qualification,"test_executable_sha256")!=Text(proof,"executable_sha256")||Text(qualification,"summary")!=Text(proof,"summary"))throw Invalid("proof_result");
            var tests=Entries(qualification,"test_source","path");Exact(tests.Keys,[Path.Combine(source,"export_contracts.c")]);foreach(var entry in tests)Add(Relative(code,Path.GetFileName(entry.Key)),entry.Value);
            var sourceBefore=Entries(proof,"source_before","path");var sourceAfter=Entries(proof,"source_after","path");Same(sourceBefore,sourceAfter);
            var expected=new Dictionary<string,string>(owned,Names);foreach(var entry in tools)expected.Add(entry.Key,entry.Value);foreach(var entry in tests)expected.Add(entry.Key,entry.Value);Same(expected,sourceBefore);foreach(var entry in sourceBefore)Add(entry.Key,entry.Value);
            Same(native,Entries(proof,"native_files","file"));Same(before,Inventory(proof.GetProperty("conservative_include_before")));Same(before,Inventory(proof.GetProperty("conservative_include_after")));
            return paths.Order(Names).ToArray();
            void Add(string path,string hash){path=Absolute(path);Check(path,hash);paths.Add(path);}
            Dictionary<string,Dictionary<string,string>> Inventory(JsonElement value){Exact(value.EnumerateObject().Select(p=>p.Name),roots.Keys);return roots.Keys.ToDictionary(key=>key,key=>Entries(value,key,"relative"),Names);}
        }
        catch(Exception error)when(error is IOException or UnauthorizedAccessException or JsonException or InvalidOperationException or ArgumentException or KeyNotFoundException or OverflowException or FormatException)
        {throw new InvalidDataException("invalid_vbic_qc_build_provenance",error);}
    }
    private static JsonDocument Read(string path)
    {
        if(!File.Exists(path)||new FileInfo(path).Length>4*1024*1024)throw Invalid("manifest_budget");
        var doc=JsonDocument.Parse(File.ReadAllText(path),new JsonDocumentOptions{MaxDepth=20});
        try{Unique(doc.RootElement);return doc;}catch{doc.Dispose();throw;}
    }
    private static void Unique(JsonElement value)
    {
        if(value.ValueKind==JsonValueKind.Object){var names=new HashSet<string>(Names);foreach(var property in value.EnumerateObject()){if(!names.Add(property.Name))throw Invalid("duplicate_property");Unique(property.Value);}}
        else if(value.ValueKind==JsonValueKind.Array){if(value.GetArrayLength()>4096)throw Invalid("array_budget");foreach(var item in value.EnumerateArray())Unique(item);}
    }
    private static Dictionary<string,string> Entries(JsonElement owner,string field,string identity)
    {
        var array=owner.GetProperty(field);if(array.ValueKind!=JsonValueKind.Array||array.GetArrayLength()>2000)throw Invalid("entries");var result=new Dictionary<string,string>(Names);
        foreach(var entry in array.EnumerateArray()){var name=Text(entry,identity);if(identity=="path")name=Absolute(name);else{name=CanonicalRelative(name);}if(!result.TryAdd(name,Text(entry,"sha256")))throw Invalid("duplicate_entry");}
        return result;
    }
    private static string CanonicalRelative(string name)
    {
        if(name.Length==0||name.Length>4096||Path.IsPathRooted(name)||name.Contains(':')||name.Split('/','\\').Any(p=>p is "" or "." or ".."))throw Invalid("relative_path");return name.Replace('/',Path.DirectorySeparatorChar).Replace('\\',Path.DirectorySeparatorChar);
    }
    private static string Relative(string root,string name){var path=Path.GetFullPath(Path.Combine(root,CanonicalRelative(name)));if(!path.StartsWith(Path.TrimEndingDirectorySeparator(root)+Path.DirectorySeparatorChar,OperatingSystem.IsWindows()?StringComparison.OrdinalIgnoreCase:StringComparison.Ordinal))throw Invalid("escape");return path;}
    private static string Absolute(string path){if(path.Length==0||path.Length>4096||!Path.IsPathFullyQualified(path))throw Invalid("absolute_path");return Path.GetFullPath(path);}
    private static string Root(string path){path=Path.TrimEndingDirectorySeparator(Absolute(path));if(!Directory.Exists(path)||(File.GetAttributes(path)&FileAttributes.ReparsePoint)!=0)throw Invalid("root_missing");return path;}
    // Enumerate without traversing reparse directories; lexical containment alone
    // must not turn an external target into an apparently rooted include member.
    private static string[] Files(string root)
    {
        var pending=new Stack<string>();pending.Push(root);var files=new List<string>();var entries=0;
        while(pending.Count!=0)foreach(var entry in Directory.EnumerateFileSystemEntries(pending.Pop()))
        {
            if(++entries>4096)throw Invalid("include_count");var attributes=File.GetAttributes(entry);
            if((attributes&FileAttributes.ReparsePoint)!=0)throw Invalid("reparse_member");
            if((attributes&FileAttributes.Directory)!=0)pending.Push(entry);else files.Add(entry);
        }
        return files.ToArray();
    }
    private static void Check(string path,string hash)
    {
        if(hash.Length!=64||!hash.All(char.IsAsciiHexDigit)||!File.Exists(path)||new FileInfo(path).Length>64*1024*1024||(File.GetAttributes(path)&FileAttributes.ReparsePoint)!=0)throw Invalid("file_identity");
        using var stream=File.OpenRead(path);if(!Convert.ToHexStringLower(SHA256.HashData(stream)).Equals(hash,StringComparison.OrdinalIgnoreCase))throw Invalid("file_hash");
    }
    private static void Exact(IEnumerable<string> actual,IEnumerable<string> expected){if(!new HashSet<string>(actual,Names).SetEquals(expected)||actual.Count()!=actual.Distinct(Names).Count())throw Invalid("membership");}
    private static void Same(Dictionary<string,string> a,Dictionary<string,string> b){Exact(a.Keys,b.Keys);if(a.Any(p=>!p.Value.Equals(b[p.Key],StringComparison.OrdinalIgnoreCase)))throw Invalid("snapshot_changed");}
    private static void Same(Dictionary<string,Dictionary<string,string>> a,Dictionary<string,Dictionary<string,string>> b){Exact(a.Keys,b.Keys);foreach(var key in a.Keys)Same(a[key],b[key]);}
    private static string Text(JsonElement owner,string name){var value=owner.GetProperty(name);return value.ValueKind==JsonValueKind.String?value.GetString()!:throw Invalid("text");}
    private static double Number(JsonElement owner,string name)=>owner.GetProperty(name).GetDouble();
    private static bool Boolean(JsonElement owner,string name)=>owner.GetProperty(name).GetBoolean();
    private static string[] Strings(JsonElement owner,string name)=>owner.GetProperty(name).EnumerateArray().Select(v=>v.GetString()??throw Invalid("string_array")).ToArray();
    private static void Expect(JsonElement owner,string name,int expected){if(owner.GetProperty(name).GetInt32()!=expected)throw Invalid(name);}
    private static InvalidDataException Invalid(string detail)=>new("invalid_vbic_qc_"+detail);
}
