#:property PublishAot=false
#:property AllowUnsafeBlocks=true
using System.Runtime.InteropServices;
using System.Globalization;
using System.Security.Cryptography;
using System.Text.Json;
// Standalone qualification only: no product solver, controller or corpus gains.
return Probe.Run(args);
[StructLayout(LayoutKind.Sequential)] unsafe struct Parameters { public double R,L,C,G,Length,BreakpointRelativeTolerance,BreakpointAbsoluteTolerance,CompactRelativeTolerance,CompactAbsoluteTolerance; public uint StepLimit,TruncDontCut; }
[StructLayout(LayoutKind.Sequential)] unsafe struct Sample { public double Time;public fixed double V[6]; }
[StructLayout(LayoutKind.Sequential)] unsafe struct Trial {public fixed double A[36];public fixed double B[6];public double Breakpoint,Delay,MaximumStep;}
static unsafe class Probe {
 public static int Run(string[] args) {
  if(args.Length!=3||args[2] is not ("fixed" or "native")||!File.Exists(args[0])||!Directory.Exists(args[1]))throw new ArgumentException("Existing trusted module, output and fixed/native mode required");
  nint module=NativeLibrary.Load(Path.GetFullPath(args[0]));
  try {
   var version=(delegate* unmanaged[Cdecl]<uint>)NativeLibrary.GetExport(module,"spice_ltra_abi_version");
   if(version()!=0x30000)throw new InvalidOperationException("ABI mismatch");
   var eval=(delegate* unmanaged[Cdecl]<Parameters*,Sample*,int,double,Trial*,int>)NativeLibrary.GetExport(module,"spice_ltra_evaluate");
   if(sizeof(Parameters)!=80||sizeof(Sample)!=56||sizeof(Trial)!=360||Marshal.OffsetOf<Trial>(nameof(Trial.MaximumStep)).ToInt32()!=352)throw new InvalidOperationException("ABI3 layout mismatch");
   var results=new List<object>();
   foreach(double resistance in new[]{0d,10d}) {
    var p=new Parameters{R=resistance,L=2.5e-7,C=1e-10,Length=1,BreakpointRelativeTolerance=1,BreakpointAbsoluteTolerance=1,CompactRelativeTolerance=1e-3,CompactAbsoluteTolerance=1e-12,StepLimit=1};
    bool nativeGrid=args[2]=="native";
    var coordinates=nativeGrid?File.ReadLines(Path.Combine(args[1],resistance==0?"lc-ngspice.dat":"rlc-ngspice.dat")).Skip(1).Where(s=>!string.IsNullOrWhiteSpace(s)).Select(s=>double.Parse(s.Split((char[]?)null,StringSplitOptions.RemoveEmptyEntries)[0],CultureInfo.InvariantCulture)).ToArray():Enumerable.Range(0,201).Select(k=>k*1e-10).ToArray();
    var samples=new List<Sample>{new Sample()};double maxResidual=0,maxAnalytical=0;int checks=0;
    string csv=Path.Combine(args[1],(resistance==0?"lc":"rlc")+"-history-"+args[2]+".csv");
    using(var writer=new StreamWriter(csv)) {
     writer.WriteLine("time,input,output,current1,current2");writer.WriteLine("0,0,0,0,0");
     for(int k=1;k<coordinates.Length;k++) {
      double t=coordinates[k],drive=Source(t);var h=samples.ToArray();var trial=new Trial();int code;
      fixed(Sample* history=h)code=eval(&p,history,h.Length,t,&trial);
      if(code!=0)throw new InvalidOperationException($"Trial {k} refused {code}");
      double a=trial.A[24]-trial.A[28]/50,b=trial.A[26]-trial.A[29]/50;
      double c=trial.A[30]-trial.A[34]/50,d=trial.A[32]-trial.A[35]/50;
      double e=trial.B[4]-trial.A[28]*drive/50,f=trial.B[5]-trial.A[34]*drive/50,det=a*d-b*c;
      if(!double.IsFinite(det)||det==0)throw new InvalidOperationException("Singular independent terminated line equations");
      double input=(e*d-b*f)/det,output=(a*f-e*c)/det,i1=(drive-input)/50,i2=-output/50;
      var s=new Sample{Time=t};s.V[0]=input;s.V[2]=output;s.V[4]=i1;s.V[5]=i2;
      for(int row=0;row<6;row++){double residual=-trial.B[row],scale=Math.Abs(trial.B[row]);for(int col=0;col<6;col++){double term=trial.A[row*6+col]*s.V[col];residual+=term;scale+=Math.Abs(term);}if(row>=4){maxResidual=Math.Max(maxResidual,Math.Abs(residual));if(Math.Abs(residual)>1e-11*Math.Max(1,scale))throw new InvalidOperationException("Constitutive residual failed");checks++;}}
      if(resistance==0){double expected=.5*Source(t-5e-9);maxAnalytical=Math.Max(maxAnalytical,Math.Abs(output-expected));}
      samples.Add(s);writer.WriteLine(string.Join(',',new[]{t,input,output,i1,i2}.Select(v=>v.ToString("R",CultureInfo.InvariantCulture))));
     }
    }
    results.Add(new{resistance,accepted_samples=samples.Count,constituent_checks=checks,max_constitutive_residual=maxResidual,max_analytical_error=resistance==0?(double?)maxAnalytical:null,csv});
   }
   File.WriteAllText(Path.Combine(args[1],"native-history-"+args[2]+"-reference.json"),JsonSerializer.Serialize(new{module=Path.GetFullPath(args[0]),sha256=Convert.ToHexStringLower(SHA256.HashData(File.ReadAllBytes(args[0]))),abi_version="0x00030000",controls=new{breakpoint_relative_tolerance=1d,breakpoint_absolute_tolerance=1d,compact_relative_tolerance=1e-3,compact_absolute_tolerance=1e-12,step_limit=1,trunc_dont_cut=0,interpolation="QUAD",accepted_compaction=false},mode=args[2],scope="Independent C# matched-resistor four-port elimination; native mode replays oracle accepted grid, fixed mode uses0.1ns; neither is core runtime or original corpus qualification",results},new JsonSerializerOptions{WriteIndented=true}));return 0;
  }finally{NativeLibrary.Free(module);}
 }
 static double Source(double t)=>t<=.5e-9?0:t>=1e-9?1:(t-.5e-9)/.5e-9;
}
