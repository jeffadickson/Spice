#:property PublishAot=false
#:project ../dotnet/Simulator.RequestedQualification/Simulator.RequestedQualification.csproj
using System.Numerics;
using System.Text.Json;
using Simulator.RequestedQualification;

// Evaluation-only adapter: compare actual retained trajectories, never impersonate
// an engine/provider envelope and never substitute zero for an absent observable.
if(args is ["--self-test"])
{
    using var data=JsonDocument.Parse("""{"kind":"tran","signals":["v(a)"],"coordinates":[0,1],"values":[[1],[3]]}""");
    var trace=Trace.External(data.RootElement,"tran");
    if(!trace.At(.25,0,out var point)||point!=new Complex(1.5,0)||trace.At(-.01,0,out _)||trace.At(1.01,0,out _))throw new Exception("Bracket/interpolation contract");
    using var map=JsonDocument.Parse("""[{"engine_signal":"v(a)","native_signal":"v(a)","unit":"V","absolute_tolerance":1e-6,"relative_tolerance":1e-4}]""");
    if(!JsonSerializer.SerializeToElement(Compare(trace,trace,map.RootElement.EnumerateArray().ToArray(),true)).GetProperty("agreed").GetBoolean())throw new Exception("Identity comparison");
    using var missing=JsonDocument.Parse("""[{"engine_signal":"v(missing)","native_signal":"v(a)","unit":"V","absolute_tolerance":1e-6,"relative_tolerance":1e-4}]""");
    if(JsonSerializer.SerializeToElement(Compare(trace,trace,missing.RootElement.EnumerateArray().ToArray(),true)).GetProperty("agreed").GetBoolean())throw new Exception("Missing data became success");
    using var complex=JsonDocument.Parse("""{"kind":"ac","signals":["v(a)"],"coordinates":[1,2],"complex_values":[[[1,2]],[[3,4]]]}""");
    if(!Trace.External(complex.RootElement,"ac").At(1.5,0,out var z)||z!=new Complex(2,3))throw new Exception("Complex interpolation contract");
    foreach(var components in new[]{"[1]","[1,2,3]","[1,null]","null"})
    {
        using var invalidComplex=JsonDocument.Parse("{\"kind\":\"ac\",\"signals\":[\"v(a)\"],\"coordinates\":[1],\"complex_values\":[["+components+"]]}");
        try{Trace.External(invalidComplex.RootElement,"ac");throw new Exception("Malformed complex pair admitted");}catch(InvalidDataException){}
    }
    foreach(var invalid in new[]{
        """{"kind":"tran","signals":["v(a)"],"coordinates":[0,0],"values":[[1],[3]]}""",
        """{"kind":"tran","signals":["v(a)","V(A)"],"coordinates":[0],"values":[[1,2]]}""",
        """{"kind":"tran","signals":["v(a)"],"coordinates":[0,1],"values":[[1]]}""",
        """{"kind":"tran","signals":["v(a)"],"coordinates":[0,1],"values":[[1],[null]]}""",
        """{"kind":"tran","signals":["v(a)"],"coordinates":[0,1],"values":[[1],[1e400]]}"""})
    {using var json=JsonDocument.Parse(invalid);try{Trace.External(json.RootElement,"tran");throw new Exception("Malformed trace admitted");}catch(InvalidDataException){}}
    Console.WriteLine("PASS interpolation/identity/missing-data, duplicate/grid/shape/nonfinite contracts");return;
}
if(args.Length is <3 or >4)throw new ArgumentException("Expected completed corpus summary, RSpice export root, fresh report JSON, optional diagnostic ngspice override root");
foreach(var d in new[]{Path.GetDirectoryName(Path.GetFullPath(args[0]))!,Path.GetFullPath(args[1]),Path.GetDirectoryName(Path.GetFullPath(args[2]))!})
    if(!Directory.Exists(d))throw new DirectoryNotFoundException(d);
if(File.Exists(args[2]))throw new IOException("Preserve existing report");
if(args.Length==4&&!Directory.Exists(args[3]))throw new DirectoryNotFoundException(args[3]);
var artifact=Environment.GetEnvironmentVariable("CODEX_ARTIFACT_ROOT")??"E:/Artifacts";
if(!Directory.Exists(artifact)||!Path.GetFullPath(args[2]).StartsWith(Path.TrimEndingDirectorySeparator(Path.GetFullPath(artifact))+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase))throw new IOException("Keep comparison artifacts beneath the existing artifact root");
using var summary=JsonFile(args[0]);
var root=summary.RootElement;
if(root.GetProperty("state").GetString()!="completed_with_results"||!root.GetProperty("provenance_valid").GetBoolean())throw new InvalidDataException("Incomplete source provenance");
var results=new List<object>();var caseIndex=0;
foreach(var row in root.GetProperty("rows").EnumerateArray())
{
    var operationIndex=0;
    foreach(var operation in row.GetProperty("operations").EnumerateArray())
    {
        var kind=operation.GetProperty("kind").GetString()!;
        var folder=Path.Combine(Path.GetDirectoryName(args[0])!,"cases",caseIndex.ToString("D4"),"requested_"+operationIndex);
        var external=Path.Combine(args[1],caseIndex.ToString("D4"),operationIndex.ToString("D4")+".json");
        try
        {
            if(kind is not ("op" or "tran" or "ac"))throw new InvalidDataException("Analysis outside export comparison profile");
            var responseFile=Path.Combine(folder,"00000.response.json");
            using var ourJson=JsonFile(responseFile);
            using var otherJson=JsonFile(external);
            var ours=Trace.Our(ourJson.RootElement,kind);var rspice=Trace.External(otherJson.RootElement,kind);
            var alternate=args.Length==4?Path.Combine(args[3],caseIndex.ToString("D4"),"requested_"+operationIndex,"native.raw"):null;
            var overridden=alternate is not null&&File.Exists(alternate);
            var nativeFile=overridden?alternate!:Path.Combine(folder,"native.raw");
            var nativeHash=Hash(nativeFile);
            if(!overridden&&!nativeHash.Equals(operation.GetProperty("native_raw_sha256").GetString(),StringComparison.OrdinalIgnoreCase))throw new InvalidDataException("Original RAW hash changed");
            var ngspice=Trace.Native(AsciiRaw.Read(File.ReadAllText(nativeFile)),kind);
            if(kind=="tran")
            {
                var stop=operation.GetProperty("arguments")[1].GetDouble();
                foreach(var trace in new[]{ours,rspice,ngspice})if(!Trace.Near(trace.Axis[0],0)||!Trace.Near(trace.Axis[^1],stop))throw new InvalidDataException("Incomplete original transient window");
            }
            var maps=operation.GetProperty("comparison").GetProperty("observables").EnumerateArray().ToArray();
            results.Add(new{path=row.GetProperty("path").GetString(),kind,reference_mode=overridden?"refined_ngspice_diagnostic_not_original_default":"original_ngspice_defaults",native_raw_sha256=nativeHash,engine_response_sha256=Hash(responseFile),rspice_export_sha256=Hash(external),scope="same complete root observable map; actual accepted coordinates; bracketed linear interpolation; unchanged per-signal bounds",
                ours_ngspice=Compare(ours,ngspice,maps,true),rspice_ngspice=Compare(rspice,ngspice,maps,false),ours_rspice=Compare(ours,rspice,maps,true),
                points=new{ours=ours.Axis.Length,rspice=rspice.Axis.Length,ngspice=ngspice.Axis.Length}});
        }
        catch(Exception error) when(error is IOException or InvalidDataException or JsonException or KeyNotFoundException or InvalidOperationException or FormatException)
        {results.Add(new{path=row.GetProperty("path").GetString(),kind,state="unavailable",reason=error.Message});}
        operationIndex++;
    }
    caseIndex++;
}
using(var writer=new StreamWriter(new FileStream(args[2],FileMode.CreateNew,FileAccess.Write)))writer.Write(JsonSerializer.Serialize(new{state="completed",qualification_source=root.GetProperty("source_commit").GetString(),rows=results},new JsonSerializerOptions{WriteIndented=true}));

static object Compare(Trace actual,Trace reference,JsonElement[] maps,bool ours)
{
    var results=new List<object>();var gaps=new List<string>();var totalFailed=0;
    foreach(var map in maps)
    {
        var name=map.GetProperty("native_signal").GetString()!;var left=ours?map.GetProperty("engine_signal").GetString()!:name;
        if(!actual.Index.TryGetValue(left,out var a)||!reference.Index.TryGetValue(name,out var b)){gaps.Add("missing:"+left+"/"+name);continue;}
        var unit=map.GetProperty("unit").GetString();
        if(actual.Units[a]!=unit||reference.Units[b]!=unit){gaps.Add("unit:"+name);continue;}
        var absolute=map.GetProperty("absolute_tolerance").GetDouble();var relative=map.GetProperty("relative_tolerance").GetDouble();
        if(!double.IsFinite(absolute)||!double.IsFinite(relative)||absolute<=0||relative<=0)throw new InvalidDataException("Invalid comparison bounds");
        var failed=0;var maximum=0d;
        for(var p=0;p<reference.Axis.Length;p++)
        {
            if(!actual.At(reference.Axis[p],a,out var value)){gaps.Add("unbracketed:"+name+"@"+reference.Axis[p].ToString("R",System.Globalization.CultureInfo.InvariantCulture));break;}
            var expected=reference.Values[p][b];var difference=Complex.Abs(value-expected);
            if(!double.IsFinite(difference))throw new InvalidDataException("Nonfinite comparison");
            var tolerance=absolute+relative*Math.Max(Complex.Abs(value),Complex.Abs(expected));
            if(!double.IsFinite(tolerance))throw new InvalidDataException("Nonfinite comparison bound");
            if(difference>tolerance)failed++;
            maximum=Math.Max(maximum,difference);
        }
        totalFailed+=failed;results.Add(new{signal=name,points=reference.Axis.Length,failed,maximum_absolute_error=maximum,absolute_tolerance=absolute,relative_tolerance=relative});
    }
    return new{agreed=maps.Length>0&&gaps.Count==0&&totalFailed==0,failed=totalFailed,gaps,observables=results};
}
static JsonDocument JsonFile(string path)
{
    using var stream=File.OpenRead(path);
    if(stream.Length>256L*1024*1024)throw new InvalidDataException("Evaluation JSON exceeds256MiB");
    return JsonDocument.Parse(stream);
}
static string Hash(string path){using var stream=File.OpenRead(path);return Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(stream));}

sealed class Trace(double[] axis,string[] names,string[] units,Complex[][] values)
{
    public double[] Axis{get;}=axis;public string[] Units{get;}=units;public Complex[][] Values{get;}=values;
    public Dictionary<string,int> Index{get;}=names.Select((n,i)=>(n,i)).ToDictionary(x=>x.n,x=>x.i,StringComparer.OrdinalIgnoreCase);
    public static bool Near(double a,double b)=>double.IsFinite(a)&&double.IsFinite(b)&&(a==b||Math.Abs(a-b)<=1e-12*Math.Max(Math.Abs(a),Math.Abs(b)));
    static double Number(JsonElement value)
    {
        if(value.ValueKind!=JsonValueKind.Number||!value.TryGetDouble(out var number)||!double.IsFinite(number))throw new InvalidDataException("Missing/nonfinite numeric sample; no zero substitution");
        return number;
    }
    static string Name(JsonElement value)
    {
        if(value.ValueKind!=JsonValueKind.String||string.IsNullOrWhiteSpace(value.GetString()))throw new InvalidDataException("Missing signal identity");
        return value.GetString()!;
    }
    static Complex Pair(JsonElement value)
    {
        if(value.ValueKind!=JsonValueKind.Array||value.GetArrayLength()!=2)throw new InvalidDataException("Complex sample requires exactly two numeric components");
        return new(Number(value[0]),Number(value[1]));
    }
    static Trace Checked(double[] axis,string[] names,string[] units,Complex[][] values)
    {
        if(axis.Length==0||values.Length!=axis.Length||names.Length!=units.Length||names.Length==0||
            axis.Any(v=>!double.IsFinite(v)||v<0)||axis.Zip(axis.Skip(1)).Any(p=>p.First>=p.Second)||
            names.Distinct(StringComparer.OrdinalIgnoreCase).Count()!=names.Length||
            values.Any(v=>v.Length!=names.Length||v.Any(z=>!double.IsFinite(z.Real)||!double.IsFinite(z.Imaginary))))throw new InvalidDataException("Invalid retained trace shape/grid/values");
        return new(axis,names,units,values);
    }
    public bool At(double coordinate,int signal,out Complex value)
    {
        if(!double.IsFinite(coordinate)){value=default;return false;}
        var i=Array.BinarySearch(Axis,coordinate);
        if(i>=0){value=Values[i][signal];return true;}
        i=~i;if(i==0&&Near(coordinate,Axis[0])){value=Values[0][signal];return true;}
        if(i==Axis.Length&&Near(coordinate,Axis[^1])){value=Values[^1][signal];return true;}
        if(i==0||i==Axis.Length){value=default;return false;}
        var fraction=(coordinate-Axis[i-1])/(Axis[i]-Axis[i-1]);value=Values[i-1][signal]+fraction*(Values[i][signal]-Values[i-1][signal]);return true;
    }
    public static Trace Our(JsonElement root,string kind)
    {
        if(root.GetProperty("status").GetString()!="succeeded"||!root.GetProperty("complete").GetBoolean())throw new InvalidDataException("Incomplete engine result");
        var signals=root.GetProperty("signals").EnumerateArray().ToArray();var rows=root.GetProperty(kind=="ac"?"ac_samples":"samples").EnumerateArray().ToArray();
        return Checked(rows.Select(r=>kind=="op"?0:Number(r.GetProperty(kind=="ac"?"frequency_hz":"time_s"))).ToArray(),signals.Select(s=>Name(s.GetProperty("id"))).ToArray(),signals.Select(s=>Name(s.GetProperty("unit"))).ToArray(),
            rows.Select(r=>r.GetProperty("values").EnumerateArray().Select(v=>kind=="ac"?new Complex(Number(v.GetProperty("real")),Number(v.GetProperty("imag"))):new Complex(Number(v),0)).ToArray()).ToArray());
    }
    public static Trace External(JsonElement root,string kind)
    {
        if(root.GetProperty("kind").GetString()!=kind)throw new InvalidDataException("External analysis identity mismatch");
        var names=root.GetProperty("signals").EnumerateArray().Select(Name).ToArray();
        return Checked(root.GetProperty("coordinates").EnumerateArray().Select(Number).ToArray(),names,names.Select(n=>n.StartsWith("v(",StringComparison.OrdinalIgnoreCase)?"V":n.StartsWith("i(",StringComparison.OrdinalIgnoreCase)?"A":"unknown").ToArray(),
            root.GetProperty(kind=="ac"?"complex_values":"values").EnumerateArray().Select(r=>r.EnumerateArray().Select(v=>kind=="ac"?Pair(v):new Complex(Number(v),0)).ToArray()).ToArray());
    }
    public static Trace Native(NativeRaw raw,string kind)
    {
        var plot=kind switch{"op"=>"Operating Point","tran"=>"Transient Analysis","ac"=>"AC Analysis",_=>"unsupported"};
        if(raw.Complex!=(kind=="ac")||raw.PlotName!=plot)throw new InvalidDataException("Native analysis/plot identity mismatch");
        var skip=kind=="op"?0:1;var variables=raw.Variables.Skip(skip).ToArray();
        return Checked(raw.Points.Select(p=>kind=="op"?0:p[0].Real).ToArray(),variables.Select(v=>v.Name).ToArray(),variables.Select(v=>v.Dimension=="voltage"?"V":v.Dimension=="current"?"A":"unknown").ToArray(),
            raw.Points.Select(p=>p.Skip(skip).Select(v=>new Complex(v.Real,v.Imag)).ToArray()).ToArray());
    }
}
