#:property PublishAot=false
#:property TreatWarningsAsErrors=true
#:project ../dotnet/Simulator.RequestedQualification/Simulator.RequestedQualification.csproj
using System.Diagnostics;
using System.Globalization;
using System.Numerics;
using System.Security.Cryptography;
using System.Text.Json;
using Simulator.Client;
using Simulator.RequestedQualification;

// Authored independent reference experiment, not a corpus-deck counter. Each
// clamped terminal makes gate capacitance observable in source branch current.
// Analytic values are total capacitances, not Berkeley's half-capacitance API.
if(args.Length!=4)throw new ArgumentException("Expected engine, ngspice, fresh E: output, trusted Intel module.");
var engine=Path.GetFullPath(args[0]);var oracle=Path.GetFullPath(args[1]);var output=Path.GetFullPath(args[2]);var provider=Path.GetFullPath(args[3]);
foreach(var f in new[]{engine,oracle,provider})if(!File.Exists(f))throw new FileNotFoundException(f);
if(!Directory.Exists(Path.GetDirectoryName(output)))throw new DirectoryNotFoundException(output);
if(Directory.Exists(output)||File.Exists(output))throw new IOException("Fresh output required.");
if(OperatingSystem.IsWindows()&&!Path.GetPathRoot(output)!.Equals("E:\\",StringComparison.OrdinalIgnoreCase))throw new ArgumentException("Keep bulk evidence on E:.");
Directory.CreateDirectory(output);
const double cox=1e-9;
var expectedIds=new[]{"v(d)","v(g)","v(s)","v(b)","i(VD)","i(VG)","i(VS)","i(VB)","i_channel(M)"};
var reports=new List<object>();var nativeChecks=0;var nativeFailures=0;var failedRuns=0;
var oldProvider=Environment.GetEnvironmentVariable("SPICE_INTEL_HOST");
Environment.SetEnvironmentVariable("SPICE_INTEL_HOST",provider);
try{
foreach(var weak in new[]{true,false})foreach(var p in new[]{false,true})foreach(var reverse in new[]{false,true}){
    var name=$"{(weak?"weak-floor":"body-triode")}-{(p?"p":"n")}-{(reverse?"reverse":"forward")}";
    var dir=Path.Combine(output,name);Directory.CreateDirectory(dir);
    var polarity=p?-1d:1d;var gate=weak?.625:2.75;var drain=weak?.0125:.5;var bulk=weak?0:-1.5;var gamma=weak?0:Math.Sqrt(2);
    var volts=new[]{drain,gate,0d,bulk};if(reverse)(volts[0],volts[2])=(volts[2],volts[0]);
    for(var i=0;i<4;i++)volts[i]*=polarity;
    var fractions=weak?new[]{8d/27,5d/27,.25}:new[]{16d/27,10d/27,0};
    if(reverse)(fractions[0],fractions[1])=(fractions[1],fractions[0]);
    var gm=weak?0:.0005;var channel=polarity*(reverse?-1:1)*gm;
    var text=$"Meyer partition {name}\nVD d 0 {F(volts[0])} AC 0\nVG g 0 {F(volts[1])} AC {F(polarity)}\nVS s 0 {F(volts[2])} AC 0\nVB b 0 {F(volts[3])} AC 0\nM1 d g s b NM W=1m L=1m\n.model NM {(p?"PMOS":"NMOS")}(LEVEL=1 VTO={F(polarity*.75)} KP=1m GAMMA={F(gamma)} PHI=.5 TOX=3.45314379969e-8)\n.ac lin 3 1k 3k\n.print ac v(d) v(g) v(s) v(b) i(VD) i(VG) i(VS) i(VB)\n.end\n";
    var deck=Path.Combine(dir,"original.cir");File.WriteAllText(deck,text);
    var rawPath=Path.Combine(dir,"native.raw");
    var native=await Run(oracle,["-n","-D","filetype=ascii","-b","-r",rawPath,"-o",Path.Combine(dir,"native.log"),deck],dir);
    File.WriteAllText(Path.Combine(dir,"native-process.json"),JsonSerializer.Serialize(new{exit=native.Exit,stdout=native.Stdout,stderr=native.Stderr,elapsed_seconds=native.ElapsedSeconds},JsonOptions()));
    if(native.Exit!=0||!File.Exists(rawPath)){reports.Add(new{name,status="native_unavailable",native.Exit});failedRuns++;continue;}
    var raw=AsciiRaw.Read(File.ReadAllText(rawPath));
    if(raw.Points.Length!=3)throw new InvalidDataException("Native frequency count.");
    var variables=raw.Variables.ToArray();
    var indices=expectedIds.Take(8).Select(id=>Array.FindIndex(variables,v=>v.Name.Equals(id,StringComparison.OrdinalIgnoreCase))).ToArray();
    if(indices.Any(i=>i<0))throw new InvalidDataException("Missing native observer; never substitute zero.");
    foreach(var point in raw.Points){
        var omega=2*Math.PI*point[0].Real;
        var measured=new[]{point[indices[6]].Imag/(omega*polarity),point[indices[4]].Imag/(omega*polarity),point[indices[7]].Imag/(omega*polarity),-point[indices[5]].Imag/(omega*polarity)};
        var expected=new[]{fractions[0]*cox,fractions[1]*cox,fractions[2]*cox,fractions.Sum()*cox};
        for(var i=0;i<4;i++){nativeChecks++;if(!double.IsFinite(measured[i])||Math.Abs(measured[i]-expected[i])>1e-18+1e-6*Math.Abs(expected[i]))nativeFailures++;}
    }
    foreach(var backend in new[]{"lu","faer","intel"}){
        var model=new Mos1Model(p,polarity*.75,.001,gamma,.5,0,cox);
        var request=new SimulationRequest(name,new Circuit(["0","d","g","s","b"],[new Mos1Channel("M",1,3,2,4,model),new Voltage("VD",1,0,volts[0]),new Voltage("VG",2,0,volts[1]),new Voltage("VS",3,0,volts[2]),new Voltage("VB",4,0,volts[3])]),
            new Ac([1000,2000,3000],[new("VD",0,0),new("VG",polarity,0),new("VS",0,0),new("VB",0,0)]),backend);
        File.WriteAllText(Path.Combine(dir,backend+".request.json"),JsonSerializer.Serialize(request,WireFormat.Options));
        try{
            using var deadline=new CancellationTokenSource(TimeSpan.FromSeconds(30));
            var response=await new SimulationClient(engine).RunAsync(request,deadline.Token);
            File.WriteAllText(Path.Combine(dir,backend+".response.json"),response.Payload.GetRawText());
            if(!response.Succeeded){reports.Add(new{name,backend,status="engine_failed",error=response.Error});failedRuns++;continue;}
            var result=response.ReadManifest();
            if(result.Signals.Length!=9||!result.Signals.Select(s=>s.Id).SequenceEqual(expectedIds,StringComparer.OrdinalIgnoreCase)||result.AcSamples.Length!=3)throw new InvalidDataException("Incomplete physical/derived observer map.");
            if(backend=="intel"&&!result.Backend.Gpu)throw new InvalidDataException("CPU fallback cannot qualify Intel.");
            var failures=0;var checks=0;var derivedChecks=0;double largest=0;
            foreach(var point in raw.Points){
                var sample=result.AcSamples.Single(s=>s.FrequencyHz==point[0].Real);
                for(var i=0;i<8;i++){
                    var value=new Complex(sample.Values[i].Real,sample.Values[i].Imag);var reference=point[indices[i]];
                    var delta=Complex.Abs(value-new Complex(reference.Real,reference.Imag));var bound=(i<4?1e-6:1e-9)+1e-4*Complex.Abs(new Complex(reference.Real,reference.Imag));
                    if(!double.IsFinite(delta)||delta>bound)failures++;largest=Math.Max(largest,delta);checks++;
                }
                // The last signal is conduction only. It is never substituted
                // for the complete drain branch current compared above.
                var conduction=sample.Values[8];if(!double.IsFinite(conduction.Real)||!double.IsFinite(conduction.Imag)||Math.Abs(conduction.Real-channel)>1e-12||Math.Abs(conduction.Imag)>1e-12)failures++;
                derivedChecks++;
            }
            reports.Add(new{name,backend,status=failures==0?"agreed":"numerical_disagreement",physical_checks=checks,derived_checks=derivedChecks,failed=failures,largest_error=largest});
            if(failures!=0)failedRuns++;
        }catch(Exception e)when(e is IOException or InvalidDataException or OperationCanceledException){reports.Add(new{name,backend,status="unavailable",detail=e.Message});failedRuns++;}
    }
}
}finally{Environment.SetEnvironmentVariable("SPICE_INTEL_HOST",oldProvider);}
var summary=new{state=failedRuns==0&&nativeFailures==0?"agreed":"completed_with_findings",rows=reports,native_capacitance_checks=nativeChecks,native_capacitance_failures=nativeFailures,failed_runs=failedRuns,engine_sha256=Hash(engine),ngspice_sha256=Hash(oracle),intel_module_sha256=Hash(provider),scope="Eight authored NMOS/PMOS, D/S orientation, weak-floor/body-triode AC profiles. Eight complete physical observers and separately analytic conduction; three actual native frequencies, no omissions/extrapolation/missing-zero substitution. No original-deck gain or transient/global-charge qualification."};
File.WriteAllText(Path.Combine(output,"summary.json"),JsonSerializer.Serialize(summary,JsonOptions()));
Console.WriteLine(JsonSerializer.Serialize(summary,JsonOptions()));return failedRuns==0&&nativeFailures==0?0:1;

static string F(double x)=>x.ToString("R",CultureInfo.InvariantCulture);
static string Hash(string path){using var f=File.OpenRead(path);return Convert.ToHexStringLower(SHA256.HashData(f));}
static JsonSerializerOptions JsonOptions()=>new(){WriteIndented=true};
static async Task<(int Exit,string Stdout,string Stderr,double ElapsedSeconds)> Run(string exe,string[] args,string cwd){
    var start=new ProcessStartInfo(exe){WorkingDirectory=cwd,UseShellExecute=false,CreateNoWindow=true,RedirectStandardOutput=true,RedirectStandardError=true};foreach(var arg in args)start.ArgumentList.Add(arg);
    var watch=Stopwatch.StartNew();using var process=Process.Start(start)??throw new IOException("Native process did not start.");var stdout=process.StandardOutput.ReadToEndAsync();var stderr=process.StandardError.ReadToEndAsync();using var limit=new CancellationTokenSource(TimeSpan.FromSeconds(30));
    try{await process.WaitForExitAsync(limit.Token);}catch(OperationCanceledException){process.Kill(true);await process.WaitForExitAsync();throw;}
    return(process.ExitCode,await stdout,await stderr,watch.Elapsed.TotalSeconds);
}
