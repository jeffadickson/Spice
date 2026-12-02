using System.Reflection;
using System.Security.Cryptography;
using System.Text.Json.Nodes;
using Simulator.RequestedQualification;
using Xunit;
namespace Simulator.Frontend.Tests;
/// <summary>Synthetic provenance guards; these files are not executable model evidence.</summary>
[Collection("Ltra module environment")]
public sealed class Bsim1ProvenanceTests
{
    [Theory]
    [InlineData("valid")][InlineData("missing")][InlineData("hash")][InlineData("pin")]
    [InlineData("escape")][InlineData("compiled")][InlineData("changed")]
    [InlineData("headers")][InlineData("header_alias")][InlineData("header_escape")][InlineData("header_changed")]
    [InlineData("missing_spice")][InlineData("missing_util")][InlineData("missing_config")]
    public void Selected_module_manifest_and_compiled_inputs_are_bound(string change)
    {
        var root=Path.Combine(Path.GetTempPath(),"bsim1-manifest-"+Guid.NewGuid().ToString("N"));
        Assert.True(Directory.Exists(Path.GetDirectoryName(root)));Directory.CreateDirectory(root);Directory.CreateDirectory(Path.Combine(root,"code"));
        var module=Path.Combine(root,"code","model.dll");File.WriteAllBytes(module,[1,2,3]);
        var compiler=Path.Combine(root,"compiler.exe");File.WriteAllBytes(compiler,[4]);
        var compiled=new JsonArray();foreach(var name in new[]{"provider.c","provider.h","b1ld.c","b1set.c","b1temp.c","b1eval.c","b1mpar.c","b1par.c","b1.c","b1moscap.c","devsup.c","ngspice_glue.c","bsim1def.h","bsim1ext.h","bsim1itf.h"}){var p=Path.Combine(root,"code",name);File.WriteAllText(p,name);compiled.Add(new JsonObject{["path"]=name,["sha256"]=Hash(p)});}
        var headers=new JsonArray();
        foreach(var name in new[]{"include/spice.h","include/util.h","include/ngspice/config.h"})
        {
            var path=Path.Combine(root,name);var parent=Path.GetDirectoryName(path)!;if(!Directory.Exists(parent))Directory.CreateDirectory(parent);
            File.WriteAllText(path,name);headers.Add(new JsonObject{["path"]=name,["sha256"]=Hash(path)});
        }
        var manifest=new JsonObject{["source_commit"]="e8285746c73a8229cf922487c8ccfcf6bea61bce",["lineage"]="ngspice47+ BSIM1 level4",["provider_sha256"]=Hash(module),["compiler"]=compiler,["compiler_sha256"]=Hash(compiler),["compiled"]=compiled,["owned_headers"]=headers};
        if(change=="hash")manifest["provider_sha256"]=new string('0',64);
        if(change=="pin")manifest["source_commit"]=new string('0',40);
        if(change=="escape")compiled[0]!["path"]="../escape.c";
        if(change=="compiled")manifest["compiled"]=new JsonArray();
        if(change=="changed")File.AppendAllText(Path.Combine(root,"code","provider.c"),"different");
        if(change=="headers")manifest["owned_headers"]=new JsonArray();
        if(change=="missing_spice")headers.RemoveAt(0);if(change=="missing_util")headers.RemoveAt(1);if(change=="missing_config")headers.RemoveAt(2);
        if(change=="header_alias"){var alias=headers[0]!.DeepClone();alias["path"]="include\\spice.h";headers.Add(alias);}
        if(change=="header_escape")headers[0]!["path"]="../escape.h";
        if(change=="header_changed")File.AppendAllText(Path.Combine(root,"include","spice.h"),"changed");
        var file=Path.Combine(root,"build-manifest.json");if(change!="missing")File.WriteAllText(file,manifest.ToJsonString());
        var old=Environment.GetEnvironmentVariable("SPICE_BSIM1_HOST");
        try{
            Environment.SetEnvironmentVariable("SPICE_BSIM1_HOST",module);
            var type=typeof(RequestedCorpus).Assembly.GetType("Simulator.RequestedQualification.Bsim1ModuleProvenance");Assert.NotNull(type);
            string[] Paths()=>((IEnumerable<string>)type.GetMethod("Paths",BindingFlags.Static|BindingFlags.NonPublic)!.Invoke(null,null)!).ToArray();
            if(change=="valid"){var paths=Paths();Assert.Contains(module,paths);Assert.Contains(file,paths);Assert.Contains(Path.Combine(root,"code","provider.c"),paths);}
            else Assert.Throws<InvalidDataException>(()=>Paths());
        }finally{Environment.SetEnvironmentVariable("SPICE_BSIM1_HOST",old);Directory.Delete(root,true);}
    }
    private static string Hash(string p)=>Convert.ToHexStringLower(SHA256.HashData(File.ReadAllBytes(p)));
}
