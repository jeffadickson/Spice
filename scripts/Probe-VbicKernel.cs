#:property PublishAot=false
#:property AllowUnsafeBlocks=true
#:project ../dotnet/Simulator.RequestedQualification/Simulator.RequestedQualification.csproj
using System.Diagnostics;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Simulator.Client;
using Simulator.Syntax;
using Simulator.RequestedQualification;

// Historical model-only proof, separate from the product's bounded VBIC DC path. Local nonlinear
// iterations below call the real Rust public API for linear correction solves.
// This is neither a second production solver nor an original-deck pass.
if(args is not [var provider,var engine,var oracle,var input,var output]||
   new[]{provider,engine,oracle,input}.Any(p=>!Path.IsPathFullyQualified(p)||!File.Exists(p))||
   !Directory.Exists(Path.GetDirectoryName(Path.GetFullPath(output)))||Directory.Exists(output))
    throw new ArgumentException("Existing absolute provider, engine, ngspice, model-deck paths and fresh output required.");
Directory.CreateDirectory(output);
var syntax=DeckParser.Parse(await File.ReadAllTextAsync(input),collectDeclarations:true);
var catalog=syntax.Declarations??throw new InvalidDataException("No model catalog.");
var model=catalog.Symbols.Single(s=>s.Kind==DeclarationKind.Model&&s.ModelFamily=="npn");
var frame=ParameterEvaluator.Evaluate(catalog);var parameters=new SortedDictionary<string,double>(StringComparer.Ordinal);
foreach(var parameter in model.Parameters){
    if(parameter.Name!.Equals("level",StringComparison.OrdinalIgnoreCase))continue;
    var value=ParameterEvaluator.EvaluateValue(catalog,frame,parameter.Value,model.ScopeId).Value??throw new InvalidDataException("Non-scalar model value.");
    parameters.Add(parameter.Name.ToLowerInvariant(),value);
}
using var kernel=new Kernel(provider);var client=new SimulationClient(engine);var cases=new List<object>();var sequence=0;
foreach(var setting in new[]{(Polarity:1,Temperature:27d,Multiplier:1d),(Polarity:-1,Temperature:27d,Multiplier:1d),(Polarity:1,Temperature:150d,Multiplier:1d),(Polarity:1,Temperature:27d,Multiplier:2d)}){
    var clock=Stopwatch.StartNew();var handle=kernel.Create(setting.Polarity,Path.Combine(output,$"model-{sequence}.log"));
    try{
        Require(kernel.SetReal(handle,0,"not_a_vbic_parameter",1)==4,"Unknown parameter refusal.");
        foreach(var pair in parameters)kernel.SetNumber(handle,0,pair.Key,pair.Value);
        kernel.SetNumber(handle,1,"m",setting.Multiplier);
        var (names,roles)=kernel.Prepare(handle,setting.Temperature,1e-12);
        Require(names.Take(4).SequenceEqual(new[]{"c","b","e","s"}),"Terminal order.");
        Require(names.Distinct(StringComparer.Ordinal).Count()==names.Length&&roles.Count(r=>r==1)==2,"Complete internal/NQS topology.");
        Require(kernel.SetReal(handle,0,"is",1e-15)==2,"Frozen parameter refusal.");
        var bias=new double[names.Length];
        for(var i=0;i<names.Length;i++)bias[i]=roles[i]==1?0:names[i] is "c" or "collector" or "collCI"?setting.Polarity:
            names[i] is "b" or "base" or "baseBI"?setting.Polarity*.65:0;
        // Initialize parasitic base near the collector to avoid an unrelated
        // enormous reverse-path trial. All internal coordinates remain solved.
        for(var i=0;i<names.Length;i++)if(names[i]=="baseBP")bias[i]=setting.Polarity;
        var sample=kernel.Evaluate(handle,bias);
        Require(sample.F.Any(v=>Math.Abs(v)>1e-15),"A non-equilibrium model must not return a zero stamp.");
        var unchanged=(double[])bias.Clone();var maximumJacobianError=0d;
        for(var column=0;column<bias.Length;column++){
            var h=1e-6*(1+Math.Abs(bias[column]));var plus=(double[])bias.Clone();var minus=(double[])bias.Clone();plus[column]+=h;minus[column]-=h;
            var a=kernel.Evaluate(handle,plus);var b=kernel.Evaluate(handle,minus);
            for(var row=0;row<bias.Length;row++){
                var numerical=(a.F[row]-b.F[row])/(2*h);var expected=sample.G[row*bias.Length+column];
                var error=Math.Abs(numerical-expected);maximumJacobianError=Math.Max(maximumJacobianError,error);
                Require(error<=1e-10+1e-4*Math.Abs(expected),$"Jacobian row{row}/column{column}: {numerical:R} vs {expected:R}.");
            }
        }
        Require(bias.SequenceEqual(unchanged),"Caller bias ownership.");
        var shifted=bias.Select((v,i)=>roles[i]==0?v+.125:v).ToArray();var gauge=kernel.Evaluate(handle,shifted);
        for(var i=0;i<bias.Length;i++)Require(Math.Abs(sample.F[i]-gauge.F[i])<=1e-11+1e-8*Math.Abs(sample.F[i]),"Electrical gauge invariance.");
        kernel.CheckInputContracts(handle,bias);
        // Solve only internal coordinates at the authored fixed terminal bias.
        // The native model returns its own complete residual/Jacobian, and the
        // existing Rust Faer provider solves every correction through its API.
        var iterations=0;double residual;
        for(;;){
            sample=kernel.Evaluate(handle,bias);residual=sample.F.Skip(4).Max(Math.Abs);
            if(residual<=1e-12)break;
            Require(++iterations<=40,"Bounded internal DC convergence.");
            var size=bias.Length-4;var elements=new List<Element>();
            for(var i=0;i<size;i++){
                elements.Add(new Current("i"+i,i+1,0,sample.F[i+4]));
                for(var j=0;j<size;j++){var g=sample.G[(i+4)*bias.Length+j+4];if(g!=0)elements.Add(new Vccs($"g{i}_{j}",i+1,0,j+1,0,g));}
            }
            var id="vbic-proof-"+Guid.NewGuid().ToString("N");
            var request=new SimulationRequest(id,new Circuit(new[]{"0"}.Concat(Enumerable.Range(4,size).Select(i=>"z"+i)).ToArray(),elements.ToArray()),new OperatingPoint(),"faer");
            using var timeout=new CancellationTokenSource(TimeSpan.FromSeconds(10));
            var response=await client.RunAsync(request,timeout.Token);Require(response.Succeeded,response.Payload.GetRawText());
            var manifest=response.ReadManifest();Require(manifest.CaseId==id&&manifest.Samples.Length==1,"Correction identity/shape.");
            var delta=Enumerable.Range(4,size).Select(i=>manifest.Samples[0].Values[Array.FindIndex(manifest.Signals,s=>s.Id=="v(z"+i+")")]).ToArray();
            var accepted=false;
            for(var alpha=1d;alpha>=1d/65536;alpha*=.5){
                var candidate=(double[])bias.Clone();for(var i=0;i<size;i++)candidate[i+4]+=alpha*delta[i];
                var trial=kernel.Evaluate(handle,candidate);var norm=trial.F.Skip(4).Max(Math.Abs);
                if(norm<=1e-12||norm<residual*(1-1e-4*alpha)){bias=candidate;accepted=true;break;}
            }
            Require(accepted,"Internal Newton line search stalled.");
        }
        var nativeSeconds=clock.Elapsed.TotalSeconds;
        var stem=Path.Combine(output,"point-"+sequence++);var deck=stem+".cir";var raw=stem+".raw";
        var text="Independent authored VBIC point\nVc c 0 "+R(setting.Polarity)+"\nVb b 0 "+R(setting.Polarity*.65)+"\nQ1 c b 0 0 VB m="+R(setting.Multiplier)+"\n.temp "+R(setting.Temperature)+"\n.model VB "+(setting.Polarity==1?"NPN":"PNP")+" level=4 "+string.Join(' ',parameters.Select(p=>p.Key+"="+R(p.Value)))+"\n.op\n.save all\n.end\n";
        await File.WriteAllTextAsync(deck,text);
        var start=new ProcessStartInfo(oracle){UseShellExecute=false,CreateNoWindow=true,WorkingDirectory=output};
        foreach(var arg in new[]{"-n","-D","filetype=ascii","-b","-r",raw,"-o",stem+".log",deck})start.ArgumentList.Add(arg);
        clock.Restart();using var child=Process.Start(start)!;
        try{using var timeout=new CancellationTokenSource(TimeSpan.FromSeconds(20));await child.WaitForExitAsync(timeout.Token);}
        finally{if(!child.HasExited){child.Kill(true);await child.WaitForExitAsync();}}
        Require(child.ExitCode==0,"Independent ngspice point failed.");var oracleSeconds=clock.Elapsed.TotalSeconds;
        var reference=AsciiRaw.Read(await File.ReadAllTextAsync(raw));Require(reference.Points.Length==1,"One OP reference.");
        var comparisons=new List<object>();
        foreach(var (name,index) in new[]{("i(vc)",0),("i(vb)",1)}){
            var column=Array.FindIndex(reference.Variables.ToArray(),v=>v.Name.Equals(name,StringComparison.OrdinalIgnoreCase));
            Require(column>=0,"Reference source current missing.");var expected=-reference.Points[0][column].Real;
            var error=Math.Abs(sample.F[index]-expected);var bound=1e-12+1e-4*Math.Abs(expected);
            Require(error<=bound,$"{name}: {sample.F[index]:R} vs {expected:R}.");
            comparisons.Add(new{name,actual=sample.F[index],expected,error,bound});
        }
        Require(Math.Abs(sample.F.Take(4).Sum())<=1e-11,"Converged four-terminal KCL.");
        cases.Add(new{setting.Polarity,setting.Temperature,setting.Multiplier,names,roles,iterations,internal_residual_inf=residual,maximum_jacobian_error=maximumJacobianError,comparisons,native_proof_seconds=nativeSeconds,oracle_seconds=oracleSeconds});
    }finally{kernel.Destroy(handle);}
}
await File.WriteAllTextAsync(Path.Combine(output,"summary.json"),JsonSerializer.Serialize(new{scope="Evaluation model-only proof; external C# iterations use actual Rust Faer linear solves. No runtime-integrated or original-deck gain.",provider_sha256=Hash(provider),engine_sha256=Hash(engine),oracle_sha256=Hash(oracle),input_sha256=Hash(input),cases,limitations=new[]{"Four authored fixed-bias cases; no all-deck/DC-sweep proof","No AC/transient/charge/noise/PZ or active thermal-port qualification","Helper is managed, not NativeAOT; timing phases are not comparable benchmarks"}},new JsonSerializerOptions{WriteIndented=true}));
Console.WriteLine($"VBIC model-only proof: {cases.Count} authored points; zero original-deck gains.");
static void Require(bool value,string message){if(!value)throw new InvalidDataException(message);}
static string R(double value)=>value.ToString("R",CultureInfo.InvariantCulture);
static string Hash(string path)=>Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(path))).ToLowerInvariant();

// Unsafe code is confined to this evaluation-only ownership adapter. The C ABI
// requires serialized calls; no call runs concurrently or receives deck paths.
sealed unsafe class Kernel:IDisposable
{
    readonly nint module;readonly HashSet<nint> handles=[];
    readonly delegate* unmanaged[Cdecl]<int,byte*,nint*,int> create;
    readonly delegate* unmanaged[Cdecl]<nint,void> destroy;
    readonly delegate* unmanaged[Cdecl]<nint,int,byte*,double,int> real;
    readonly delegate* unmanaged[Cdecl]<nint,int,byte*,int,int> integer;
    readonly delegate* unmanaged[Cdecl]<nint,double,double,uint*,int> prepare;
    readonly delegate* unmanaged[Cdecl]<nint,uint,byte*,uint,int> node;
    readonly delegate* unmanaged[Cdecl]<nint,uint,int*,int> role;
    readonly delegate* unmanaged[Cdecl]<nint,double*,uint,double*,uint,double*,uint,int> evaluate;
    readonly delegate* unmanaged[Cdecl]<nint,byte*,uint,int> error;
    readonly Dictionary<(int,string),int> kinds=[];
    public Kernel(string path){
        module=NativeLibrary.Load(path);
        var version=(delegate* unmanaged[Cdecl]<uint>)NativeLibrary.GetExport(module,"vbic_abi_version");
        var lineage=(delegate* unmanaged[Cdecl]<uint>)NativeLibrary.GetExport(module,"vbic_source_lineage");
        if(version()!=0x10000||lineage()!=0x00470112)throw new InvalidDataException("VBIC ABI/lineage mismatch.");
        create=(delegate* unmanaged[Cdecl]<int,byte*,nint*,int>)NativeLibrary.GetExport(module,"vbic_create");
        destroy=(delegate* unmanaged[Cdecl]<nint,void>)NativeLibrary.GetExport(module,"vbic_destroy");
        real=(delegate* unmanaged[Cdecl]<nint,int,byte*,double,int>)NativeLibrary.GetExport(module,"vbic_set_real");
        integer=(delegate* unmanaged[Cdecl]<nint,int,byte*,int,int>)NativeLibrary.GetExport(module,"vbic_set_integer");
        prepare=(delegate* unmanaged[Cdecl]<nint,double,double,uint*,int>)NativeLibrary.GetExport(module,"vbic_prepare");
        node=(delegate* unmanaged[Cdecl]<nint,uint,byte*,uint,int>)NativeLibrary.GetExport(module,"vbic_node_name");
        role=(delegate* unmanaged[Cdecl]<nint,uint,int*,int>)NativeLibrary.GetExport(module,"vbic_node_role");
        evaluate=(delegate* unmanaged[Cdecl]<nint,double*,uint,double*,uint,double*,uint,int>)NativeLibrary.GetExport(module,"vbic_evaluate_dc");
        error=(delegate* unmanaged[Cdecl]<nint,byte*,uint,int>)NativeLibrary.GetExport(module,"vbic_last_error");
        var count=(delegate* unmanaged[Cdecl]<int,uint*,int>)NativeLibrary.GetExport(module,"vbic_parameter_count");
        var info=(delegate* unmanaged[Cdecl]<int,uint,byte*,uint,int*,int>)NativeLibrary.GetExport(module,"vbic_parameter_info");
        for(var scope=0;scope<2;scope++){uint size=0;Check(count(scope,&size),0);if(size>4096)throw new InvalidDataException("Catalog budget.");
            for(uint i=0;i<size;i++){var name=new byte[128];int kind=0;fixed(byte* p=name)Check(info(scope,i,p,128,&kind),0);kinds.Add((scope,Text(name)),kind);}}
    }
    public nint Create(int polarity,string log){var bytes=Encoding.UTF8.GetBytes(log+'\0');nint h=0;fixed(byte* p=bytes)Check(create(polarity,p,&h),0);if(h==0||!handles.Add(h))throw new InvalidDataException("Handle ownership.");return h;}
    public void Destroy(nint handle){if(!handles.Remove(handle))throw new InvalidDataException("Handle lifetime.");destroy(handle);}
    public int SetReal(nint h,int scope,string name,double value){var bytes=Encoding.UTF8.GetBytes(name+'\0');fixed(byte* p=bytes)return real(h,scope,p,value);}
    public void SetNumber(nint h,int scope,string name,double value){
        if(!double.IsFinite(value)||!kinds.TryGetValue((scope,name),out var kind))throw new InvalidDataException("Unknown/nonfinite scalar.");
        if(kind==1){Check(SetReal(h,scope,name,value),h);return;}
        if(kind is not(2 or 3)||value!=Math.Truncate(value)||value<int.MinValue||value>int.MaxValue)throw new InvalidDataException("Nonintegral selector.");
        var bytes=Encoding.UTF8.GetBytes(name+'\0');fixed(byte* p=bytes)Check(integer(h,scope,p,(int)value),h);
    }
    public (string[] Names,int[] Roles) Prepare(nint h,double temperature,double gmin){
        uint size=0;Check(prepare(h,temperature,gmin,&size),h);if(size<4||size>=64)throw new InvalidDataException("Node budget.");
        var names=new string[size];var roles=new int[size];for(uint i=0;i<size;i++){var bytes=new byte[128];int kind=-1;fixed(byte* p=bytes)Check(node(h,i,p,128),h);Check(role(h,i,&kind),h);if(kind is not(0 or 1))throw new InvalidDataException("Unknown node role.");names[i]=Text(bytes);roles[i]=kind;}return(names,roles);
    }
    public (double[] F,double[] G) Evaluate(nint h,double[] bias){
        var f=Enumerable.Repeat(double.NaN,bias.Length).ToArray();var g=Enumerable.Repeat(double.NaN,bias.Length*bias.Length).ToArray();
        fixed(double* p=bias)fixed(double* a=f)fixed(double* b=g)Check(evaluate(h,p,(uint)bias.Length,a,(uint)f.Length,b,(uint)g.Length),h);
        if(f.Concat(g).Any(v=>!double.IsFinite(v)))throw new InvalidDataException("Incomplete/nonfinite native success.");return(f,g);
    }
    public void CheckInputContracts(nint h,double[] bias){
        var f=Enumerable.Repeat(123d,bias.Length).ToArray();var g=Enumerable.Repeat(123d,bias.Length*bias.Length).ToArray();int status;
        fixed(double* p=bias)fixed(double* a=f)fixed(double* b=g)status=evaluate(h,p,(uint)bias.Length,a,(uint)f.Length-1,b,(uint)g.Length);
        if(status!=3||f.Concat(g).Any(v=>v!=123))throw new InvalidDataException("Buffer refusal publication.");
        var bad=(double[])bias.Clone();bad[0]=double.NaN;
        fixed(double* p=bad)fixed(double* a=f)fixed(double* b=g)status=evaluate(h,p,(uint)bad.Length,a,(uint)f.Length,b,(uint)g.Length);
        if(status!=1||f.Concat(g).Any(v=>v!=123))throw new InvalidDataException("Nonfinite refusal publication.");
        Evaluate(h,bias);
    }
    void Check(int code,nint h){if(code==0)return;var bytes=new byte[512];if(h!=0){fixed(byte* p=bytes)error(h,p,512);}throw new InvalidDataException($"Native VBIC status{code}: {Text(bytes)}");}
    static string Text(byte[] bytes){var end=Array.IndexOf(bytes,(byte)0);if(end<0)throw new InvalidDataException("Unterminated native string.");return Encoding.UTF8.GetString(bytes,0,end);}
    public void Dispose(){if(handles.Count!=0)throw new InvalidDataException("Live model handle at module unload.");NativeLibrary.Free(module);}
}
