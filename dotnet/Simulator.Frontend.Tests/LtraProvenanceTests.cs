using System.Reflection;
using System.Security.Cryptography;
using System.Text.Json.Nodes;
using Simulator.RequestedQualification;
using Xunit;
namespace Simulator.Frontend.Tests;

/// <summary>Synthetic build identities exercise provenance validation, not native model qualification.</summary>
[Collection("Ltra module environment")]
public sealed class LtraProvenanceTests
{
    [Fact]
    public void Selected_Intel_module_build_manifest_is_in_the_immutable_snapshot()
    {
        using var fixture=new BuildFixture();
        var directory=Path.Combine(fixture.Root,"intel");Assert.True(Directory.Exists(fixture.Root));Assert.False(Directory.Exists(directory));Directory.CreateDirectory(directory);
        var module=Path.Combine(directory,"synthetic.dll");var manifest=Path.Combine(directory,"build-manifest.json");
        File.WriteAllBytes(module,[1,2,3]);File.WriteAllText(manifest,"{}");
        var prior=Environment.GetEnvironmentVariable("SPICE_INTEL_HOST");
        try
        {
            Environment.SetEnvironmentVariable("SPICE_INTEL_HOST",module);
            var paths=Paths();Assert.Contains(module,paths);Assert.Contains(manifest,paths);
            File.Delete(manifest);
            Assert.Throws<InvalidDataException>(()=>Paths());
        }
        finally {Environment.SetEnvironmentVariable("SPICE_INTEL_HOST",prior);}
    }
    [Fact]
    public void Trusted_line_build_manifest_and_actual_inputs_are_hash_bound_and_changes_are_detected()
    {
        using var fixture=new BuildFixture();
        var paths=Paths();
        Assert.Contains(fixture.Module,paths);Assert.Contains(fixture.ManifestPath,paths);Assert.Contains(fixture.Compiler,paths);
        var root=Root();
        foreach(var relative in new[]{"provider.c","cache.c","cache-proof.c","Build.ps1","ltra_abi.h","abi.h"})
            Assert.Contains(paths,p=>p.Equals(Path.Combine(root,"native","ltra-host",relative),StringComparison.OrdinalIgnoreCase));
        foreach(var relative in new[]{"native/intel-opencl/solver.cpp","native/intel-opencl/homogeneous_zero.hpp","native/intel-opencl/CMakeLists.txt","native/intel-opencl/tests/homogeneous_zero.cpp","scripts/Build-IntelProvider.ps1"})
            Assert.Contains(paths,p=>p.Equals(Path.GetFullPath(relative,root),StringComparison.OrdinalIgnoreCase));
        var matches=typeof(RequestedCorpus).GetMethod("Matches",BindingFlags.NonPublic|BindingFlags.Static)!;
        var hash=Hash(fixture.ManifestPath);Assert.True((bool)matches.Invoke(null,[fixture.ManifestPath,hash])!);
        File.AppendAllText(fixture.ManifestPath," ");Assert.False((bool)matches.Invoke(null,[fixture.ManifestPath,hash])!);
        File.Delete(fixture.ManifestPath);Assert.False((bool)matches.Invoke(null,[fixture.ManifestPath,hash])!);
    }
    [Theory][InlineData("missing_manifest")][InlineData("dll_hash")][InlineData("abi1")][InlineData("pin")]
    [InlineData("inputs")][InlineData("owned")][InlineData("policy")][InlineData("headers")]
    [InlineData("compiler_hash")][InlineData("compiler_missing")][InlineData("config_hash")]
    [InlineData("changed_input")][InlineData("duplicate_input")][InlineData("input_escape")]
    [InlineData("malformed_manifest")][InlineData("module_missing")][InlineData("bad_hash")]
    [InlineData("compiler_relative")][InlineData("missing_field")][InlineData("abi2")][InlineData("changed_cache")]
    public void Missing_stale_or_unbound_native_build_identity_refuses_before_qualification(string corruption)
    {
        using var fixture=new BuildFixture();
        switch(corruption)
        {
            case "missing_manifest": File.Delete(fixture.ManifestPath);break;
            case "malformed_manifest": File.WriteAllText(fixture.ManifestPath,"{");break;
            case "module_missing": File.Delete(fixture.Module);break;
            case "bad_hash": fixture.Manifest["dll_sha256"]="bad";break;
            case "compiler_relative": fixture.Manifest["compiler"]="relative.exe";break;
            case "missing_field": fixture.Manifest.Remove("pin");break;
            case "dll_hash": fixture.Manifest["dll_sha256"]=new string('0',64);break;
            case "abi1": fixture.Manifest["abi_version"]="0x00010000";break;
            case "abi2": fixture.Manifest["abi_version"]="0x00020000";break;
            case "changed_cache": File.AppendAllText(Path.Combine(fixture.Root,"code","cache.c"),"changed");break;
            case "pin": fixture.Manifest["pin"]=new string('0',40);break;
            case "inputs": fixture.Manifest["inputs"]=new JsonArray();break;
            case "owned": fixture.Manifest["owned"]=new JsonArray();break;
            case "policy": fixture.Manifest["policy_inputs"]=new JsonArray();break;
            case "headers": fixture.Manifest["headers"]=new JsonArray();break;
            case "compiler_hash": fixture.Manifest["compiler_sha256"]=new string('0',64);break;
            case "compiler_missing": File.Delete(fixture.Compiler);break;
            case "config_hash": fixture.Manifest["config_sha256"]=new string('0',64);break;
            case "changed_input": File.AppendAllText(Path.Combine(fixture.Root,"code","ltraload.c"),"changed");break;
            case "duplicate_input": fixture.Manifest["inputs"]!.AsArray().Add(fixture.Manifest["inputs"]![0]!.DeepClone());break;
            case "input_escape": fixture.Manifest["inputs"]![0]!["path"]="../outside.c";break;
        }
        if(corruption is not ("missing_manifest" or "malformed_manifest"))fixture.Save();
        Assert.Throws<InvalidDataException>(()=>Paths());
    }
    private static string[] Paths()=>((IEnumerable<string>)typeof(RequestedCorpus).GetMethod("SourcePaths",BindingFlags.NonPublic|BindingFlags.Static)!.Invoke(null,[Root()])!).ToArray();
    private static string Root()
    {
        if(Environment.GetEnvironmentVariable("SPICE_TEST_ROOT") is {} root)return Path.GetFullPath(root);
        var directory=new DirectoryInfo(AppContext.BaseDirectory);
        while(directory!=null){if(File.Exists(Path.Combine(directory.FullName,"Cargo.toml")))return directory.FullName;directory=directory.Parent;}
        throw new InvalidOperationException("Set SPICE_TEST_ROOT to the tested checkout.");
    }
    private static string Hash(string path)=>Convert.ToHexStringLower(SHA256.HashData(File.ReadAllBytes(path)));
    private sealed class BuildFixture:IDisposable
    {
        internal string Root{get;}=Path.Combine(Path.GetTempPath(),"ltra-provenance-"+Guid.NewGuid().ToString("N"));
        internal string Module=>Path.Combine(Root,"code","trusted-ltra.dll");
        internal string Compiler=>Path.Combine(Root,"compiler.exe");
        internal string ManifestPath=>Path.Combine(Root,"build-manifest.json");
        internal JsonObject Manifest{get;}
        private readonly string? prior=Environment.GetEnvironmentVariable("SPICE_LTRA_HOST");
        internal BuildFixture()
        {
            Assert.True(Directory.Exists(Path.GetDirectoryName(Root)));Directory.CreateDirectory(Root);
            Directory.CreateDirectory(Path.Combine(Root,"code"));Directory.CreateDirectory(Path.Combine(Root,"include","ngspice"));
            File.WriteAllBytes(Module,[1,2,3]);File.WriteAllBytes(Compiler,[4,5,6]);
            var config=Path.Combine(Root,"include","ngspice","config.h");File.WriteAllText(config,"synthetic config");
            Manifest=new JsonObject{["abi_version"]="0x00030000",["pin"]="e8285746c73a8229cf922487c8ccfcf6bea61bce",
                ["dll_sha256"]=Hash(Module),["compiler"]=Compiler,["compiler_sha256"]=Hash(Compiler),["config_sha256"]=Hash(config),
                ["inputs"]=Entries(["ltraload.c","ltraacct.c","ltratemp.c","ltramisc.c","ltradefs.h","ltraext.h"],true),
                ["owned"]=Entries(["provider.c","proof.c","cache.c","cache-proof.c","ltra_abi.h","abi.h"],true),
                ["policy_inputs"]=Entries(["ltra.c","ltratrun.c","ltrampar.c"],false),
                ["headers"]=Entries(["ngspice.h","cktdefs.h","ifsim.h","sperror.h"],false)};
            Save();Environment.SetEnvironmentVariable("SPICE_LTRA_HOST",Module);
        }
        private JsonArray Entries(string[] names,bool present)
        {
            var entries=new JsonArray();
            foreach(var name in names){var path=Path.Combine(Root,"code",name);if(present)File.WriteAllText(path,"synthetic "+name);entries.Add(new JsonObject{["path"]=name,["sha256"]=present?Hash(path):new string('1',64)});}
            return entries;
        }
        internal void Save()=>File.WriteAllText(ManifestPath,Manifest.ToJsonString());
        public void Dispose(){Environment.SetEnvironmentVariable("SPICE_LTRA_HOST",prior);Directory.Delete(Root,true);}
    }
}
// Environment changes are process-global and must not race other qualification jobs.
[CollectionDefinition("Ltra module environment",DisableParallelization=true)]
public sealed class LtraModuleEnvironmentCollection;
