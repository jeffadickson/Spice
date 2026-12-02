using System.Reflection;
using System.Runtime.ExceptionServices;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Nodes;
using FsCheck;
using FsCheck.Xunit;
using Simulator.Client;
using Simulator.RequestedQualification;
using Xunit;
namespace Simulator.Frontend.Tests;
/// <summary>Allocated filesystem fixtures test provenance data guards; synthetic bytes are never loaded as code.</summary>
[Collection("Ltra module environment")]
public sealed class VbicQcProvenanceTests
{
    private static Type Validator=>typeof(RequestedCorpus).Assembly.GetType("Simulator.RequestedQualification.VbicQcModuleProvenance",true)!;
    private static object Call(string name,params object?[] args){try{return Validator.GetMethod(name,BindingFlags.Static|BindingFlags.NonPublic)!.Invoke(null,args)!;}catch(TargetInvocationException error)when(error.InnerException!=null){ExceptionDispatchInfo.Capture(error.InnerException).Throw();throw;}}
    private static string[] Validate(string path,bool require=true)=>(string[])Call("Validate",path,require);
    [Fact] public void Complete_capsule_binds_actual_module_sources_tools_and_memberships(){using var fixture=new Fixture();var paths=Validate(fixture.Module);Assert.Contains(fixture.Module,paths);Assert.Contains(fixture.ProofPath,paths);Assert.Contains(Path.Combine(fixture.Code,"export_contracts.c"),paths);Assert.Contains(Path.Combine(fixture.Include,"ngspice","test.h"),paths);Assert.True(paths.Length>35);}
    [Theory]
    [InlineData("schema")][InlineData("kind")][InlineData("pin")][InlineData("lineage")][InlineData("abi")][InlineData("cap")][InlineData("coordinate")][InlineData("row")][InlineData("policy")][InlineData("iref")][InlineData("dll_name")][InlineData("modulehash")][InlineData("proofhash")][InlineData("missingProof")][InlineData("compilerhash")][InlineData("stagedchange")][InlineData("upstreamchange")][InlineData("ownedchange")][InlineData("writerhash")][InlineData("flags")][InlineData("beforeafter")][InlineData("membershipAdded")][InlineData("membershipRemoved")][InlineData("relativeEscape")][InlineData("duplicateEntry")][InlineData("missingNative")][InlineData("partialOwned")][InlineData("proofMismatch")][InlineData("proofBeforeAfter")][InlineData("proofIncludes")][InlineData("codeRoot")][InlineData("stagedRoot")]
    public void Malformed_or_changed_capsule_never_becomes_build_qualification(string change)
    {
        using var f=new Fixture();var m=f.Manifest;
        switch(change){
        case "schema":m["schema_version"]=2;break;case "kind":m["kind"]="other";break;case "pin":m["source_pin"]=new string('0',40);break;case "lineage":m["source_lineage"]=0;break;
        case "abi":m["qc_abi_version"]=2;break;case "cap":m["capability_bits"]=0;break;case "coordinate":m["coordinate_convention"]=0;break;case "row":m["row_convention"]=0;break;case "policy":m["policy_flags"]=0;break;case "iref":m["reference_current_a"]=2.0;break;case "dll_name":m["provider_dll_name"]="other.dll";break;
        case "modulehash":m["provider_dll_sha256"]=new string('0',64);break;case "proofhash":m["qualification"]!["manifest_sha256"]=new string('0',64);break;case "missingProof":File.Delete(f.ProofPath);break;case "compilerhash":m["compiler"]!["sha256"]=new string('0',64);break;
        case "stagedchange":File.AppendAllText(Path.Combine(f.Code,"vbicload.c"),"changed");break;case "upstreamchange":File.AppendAllText(Path.Combine(f.Upstream,"src/spicelib/devices/vbic/vbicload.c"),"changed");break;case "ownedchange":File.AppendAllText(Path.Combine(f.Source,"provider_qc.c"),"changed");break;case "writerhash":m["manifest_writer"]!["sha256"]=new string('0',64);break;case "flags":m["compiler"]!["flags"]=new JsonArray("/Od");break;
        case "beforeafter":m["conservative_include_inventory"]!["after"]!["upstream"]![0]!["sha256"]=new string('0',64);break;case "membershipAdded":File.WriteAllText(Path.Combine(f.Include,"new.h"),"extra");break;case "membershipRemoved":File.Delete(Path.Combine(f.Include,"ngspice/test.h"));break;
        case "relativeEscape":m["conservative_include_inventory"]!["before"]!["upstream"]![0]!["relative"]="../escape.h";break;case "duplicateEntry":((JsonArray)m["compiled_owned_inputs"]!).Add(m["compiled_owned_inputs"]![0]!.DeepClone());break;case "missingNative":((JsonArray)m["compiled_native_staged_allowlist"]!).RemoveAt(0);break;case "partialOwned":((JsonArray)m["compiled_owned_inputs"]!).RemoveAt(0);break;
        case "codeRoot":f.Proof["qc_dll"]=f.Module;f.SaveProof();break;case "stagedRoot":f.Proof["legacy_dll"]=f.Module;f.Proof["legacy_sha256"]=Hash(f.Module);f.SaveProof();break;case "proofMismatch":f.Proof["qc_sha256"]=new string('0',64);f.SaveProof();break;case "proofBeforeAfter":f.Proof["source_after"]![0]!["sha256"]=new string('0',64);f.SaveProof();break;case "proofIncludes":f.Proof["conservative_include_after"]!["upstream"]![0]!["relative"]="other.h";f.SaveProof();break;
        }
        f.Save();Assert.Throws<InvalidDataException>(()=>Validate(f.Module));
    }
    [Theory][InlineData(false)][InlineData(true)]
    public void Staged_proof_source_actual_bytes_and_membership_are_bound(bool remove)
    {
        using var f=new Fixture();var staged=Path.Combine(f.Code,"export_contracts.c");
        if(remove)File.Delete(staged);else File.AppendAllText(staged,"changed compiled proof TU");
        Assert.Throws<InvalidDataException>(()=>Validate(f.Module));
    }
    [Fact] public void Duplicate_properties_and_oversized_json_refuse(){using var f=new Fixture();var text=File.ReadAllText(f.Capsule);File.WriteAllText(f.Capsule,text.Insert(1,"\"schema_version\":1,"));Assert.Throws<InvalidDataException>(()=>Validate(f.Module));File.WriteAllText(f.Capsule,new string(' ',4*1024*1024+1));Assert.Throws<InvalidDataException>(()=>Validate(f.Module));}
    [Fact] public void Legacy_absence_stays_binary_only_but_successful_dynamic_requires_proof()
    {
        using var f=new Fixture();File.Delete(f.Capsule);Assert.Equal(new[]{f.Module},Validate(f.Module,false));Assert.Throws<InvalidDataException>(()=>Validate(f.Module,true));
        var model=new VbicModel(1,27,1e-12,new Dictionary<string,double>(),new Dictionary<string,double>(),[]);var circuit=new Circuit(["0","n"],[new Vbic("q",1,0,1,0,[],model)]);
        foreach(var analysis in new Analysis[]{new Ac([1.0]),new TransientConfigured(new(1,0.1)),new OperatingPoint()}){var request=new SimulationRequest("x",circuit,analysis);Assert.False((bool)Call("RequiresQc",request,false));Assert.Equal(analysis is Ac or TransientConfigured,(bool)Call("RequiresQc",request,true));}
        Assert.False((bool)Call("RequiresQc",new SimulationRequest("x",new(["0"],[]),new Ac([1.0])),true));
    }
    [Fact] public void Final_immutable_gate_detects_new_dynamic_proof_requirement_and_membership_changes()
    {
        using var f=new Fixture();File.Delete(f.Capsule);var required=false;
        var type=typeof(RequestedCorpus).GetNestedType("SourceInventory",BindingFlags.NonPublic)!;var ctor=type.GetConstructors(BindingFlags.Instance|BindingFlags.NonPublic).Single();
        var inventory=ctor.Invoke([f.Root,(Func<IEnumerable<string>>)(()=>Validate(f.Module,required))]);required=true;
        var check=type.GetMethod("CheckChanges",BindingFlags.Instance|BindingFlags.NonPublic)!;var result=((string[] ChangedPaths,string? Error))check.Invoke(inventory,null)!;Assert.NotNull(result.Error);
        required=false;f.Save();result=((string[] ChangedPaths,string? Error))check.Invoke(inventory,null)!;Assert.Null(result.Error);Assert.NotEmpty(result.ChangedPaths);
    }
    [Property(MaxTest=24,Replay="981,20261203")]
    public bool Relative_traversal_members_never_read_outside_declared_roots(NonNegativeInt number)
    {
        using var f=new Fixture();f.Manifest["conservative_include_inventory"]!["before"]!["upstream"]![0]!["relative"]="../outside"+number.Get+".h";f.Save();try{Validate(f.Module);return false;}catch(InvalidDataException){return true;}
    }
    [QcCapsuleFact] public void Actual_rooted_exported_module_capsule_validates(){var module=Environment.GetEnvironmentVariable("SPICE_VBIC_QC_PROVENANCE_MODULE")!;var paths=Validate(module);Assert.Contains(Path.GetFullPath(module),paths,OperatingSystem.IsWindows()?StringComparer.OrdinalIgnoreCase:StringComparer.Ordinal);Assert.True(paths.Length>150);}
    private sealed class Fixture:IDisposable
    {
        internal string Root{get;}=Path.Combine(Path.GetTempPath(),"vbic-provenance-"+Guid.NewGuid().ToString("N"));
        internal string Module{get;}internal string Capsule=>Path.ChangeExtension(Module,".manifest.json");internal string Code{get;}internal string Source{get;}internal string Upstream{get;}internal string Include{get;}internal string ProofPath{get;}internal JsonObject Manifest{get;}internal JsonObject Proof{get;}
        internal Fixture()
        {
            Assert.True(Directory.Exists(Path.GetDirectoryName(Root)));Directory.CreateDirectory(Root);Source=Dir("source");Code=Dir("code");Upstream=Dir("upstream");Include=Dir("upstream/src/include");var repository=Dir("repo");var compat=Dir("repo/evaluation/Bsim482.Kernel/include");var staged=Dir("legacy/include");Module=FileAt("module.dll");ProofPath=Path.Combine(Root,"proof.json");
            var owned=new List<object>();foreach(var relative in new[]{"provider_qc.c","provider_qc.h"}){var p=FileAt("source/"+relative);owned.Add(Record(p));FileAt("code/"+relative);}
            foreach(var relative in new[]{"evaluation/Vbic.Dynamic.Kernel/dynamic.c","evaluation/Vbic.Kernel/provider.c","evaluation/Vbic.Kernel/provider.h","evaluation/Vbic.Kernel/ngspice_glue.c"}){var p=FileAt("repo/"+relative);owned.Add(Record(p));FileAt("code/"+Path.GetFileName(p));}
            var native=new List<object>();foreach(var name in new[]{"vbicsetup.c","vbictemp.c","vbicload.c","vbicmpar.c","vbicparam.c","vbic.c","vbicacld.c","vbicpzld.c","devsup.c","vbicdefs.h","vbicext.h","vbicitf.h"}){var p=FileAt("code/"+name);native.Add(new{file=name,sha256=Hash(p)});FileAt("upstream/src/spicelib/devices/"+(name=="devsup.c"?name:"vbic/"+name));}
            var tools=new[]{Record(FileAt("repo/scripts/Build-VbicProvider.ps1")),Record(FileAt("repo/scripts/HostTools.ps1")),Record(FileAt("source/Run-ExportProof.ps1"))};var writer=FileAt("source/Write-QcModuleManifest.ps1");var test=Record(FileAt("source/export_contracts.c"));FileAt("code/export_contracts.c");var compiler=FileAt("compiler.exe");var flags=new[]{"/O2","/fp:precise"};
            object Members(string root){var p=Path.Combine(root,"ngspice/test.h");Directory.CreateDirectory(Path.GetDirectoryName(p)!);File.WriteAllText(p,"bytes");return new[]{new{relative="ngspice/test.h",sha256=Hash(p)}};}
            var inventories=new{upstream=Members(Include),compatibility=Members(compat),staged=Members(staged)};var sourceRecords=owned.Concat(tools).Append(test).ToArray();var executable=FileAt("proof.exe");var legacy=FileAt("legacy/code/legacy.dll");
            Proof=JsonSerializer.SerializeToNode(new{schema_version=1,native_pin="e8285746c73a8229cf922487c8ccfcf6bea61bce",source_correspondence_valid=true,test_exit=0,compiler,compiler_sha256=Hash(compiler),flags,qc_dll=FileAt("code/module.dll"),qc_sha256=Hash(Module),legacy_dll=legacy,legacy_sha256=Hash(legacy),executable,executable_sha256=Hash(executable),summary="bounded proof",source_before=sourceRecords,source_after=sourceRecords,native_files=native,conservative_include_before=inventories,conservative_include_after=inventories})!.AsObject();
            Manifest=JsonSerializer.SerializeToNode(new{schema_version=1,kind="vbic_qc_fixed_bias_v1",provider_dll_name=Path.GetFileName(Module),provider_dll_sha256=Hash(Module),source_pin="e8285746c73a8229cf922487c8ccfcf6bea61bce",source_lineage=0x00470112,base_abi_version=65536,qc_abi_version=65536,capability_bits=1,coordinate_convention=1,row_convention=1,reference_current_a=1.0,policy_flags=3,source_correspondence_valid=true,repository_root=repository,upstream_checkout=Upstream,compiled_code_root=Code,include_roots=new{upstream=Include,compatibility=compat,staged},manifest_writer=new{path=writer,sha256=Hash(writer)},compiled_owned_inputs=owned,compiled_native_staged_allowlist=native,build_tools=tools,compiler=new{path=compiler,sha256=Hash(compiler),flags},conservative_include_inventory=new{before=inventories,after=inventories},qualification=new{test_exit=0,manifest_path=ProofPath,manifest_sha256="",test_executable_sha256=Hash(executable),summary="bounded proof",test_source=new[]{test}}})!.AsObject();SaveProof();Save();
        }
        internal void SaveProof(){File.WriteAllText(ProofPath,Proof.ToJsonString());Manifest["qualification"]!["manifest_sha256"]=Hash(ProofPath);}
        internal void Save()=>File.WriteAllText(Capsule,Manifest.ToJsonString());
        private object Record(string path)=>new{path,sha256=Hash(path)};
        private string Dir(string path){var full=Path.GetFullPath(Path.Combine(Root,path));Directory.CreateDirectory(full);return full;}
        private string FileAt(string path){var full=Path.GetFullPath(Path.Combine(Root,path));Directory.CreateDirectory(Path.GetDirectoryName(full)!);File.WriteAllText(full,"bytes");return full;}
        public void Dispose()=>Directory.Delete(Root,true);
    }
    private static string Hash(string path)=>Convert.ToHexStringLower(SHA256.HashData(File.ReadAllBytes(path)));
}
/// <summary>Actual trusted capsule is optional for routine portable unit checks.</summary>
public sealed class QcCapsuleFactAttribute:FactAttribute
{
    public QcCapsuleFactAttribute(){if(!File.Exists(Environment.GetEnvironmentVariable("SPICE_VBIC_QC_PROVENANCE_MODULE")))Skip="Set SPICE_VBIC_QC_PROVENANCE_MODULE to the immutable exported module/capsule pair.";}
}
