using System.Diagnostics;
using System.Globalization;
using System.Text.Json;
using FsCheck.Xunit;
using Xunit;
[assembly:CollectionBehavior(DisableTestParallelization=true)]

/// <summary>Finite-difference and independent-oracle contracts for a model-only extraction.</summary>
public sealed class KernelContracts
{
    [Theory]
    [InlineData("model typo 1",29)]
    [InlineData("model version 4.81",24)]
    [InlineData("model vth0 NaN",25)]
    [InlineData("model rgateMod 1.5",29)] // Transport keywords are the exact lowercase metadata names.
    [InlineData("model rgatemod 1.5",26)]
    [InlineData("model trnqsmod 1",32)]
    [InlineData("wrong vth0 1",23)]
    [InlineData("model vth0 1 extra",22)]
    public void Invalid_parameters_never_publish_results(string parameters,int exit)
    { using var c=new Case(parameters);Assert.Equal(exit,c.Run(1,1,0));Assert.False(File.Exists(c.Output)); }

    [Theory]
    [InlineData(0,"")]
    [InlineData(1,"")]
    [InlineData(2,"")]
    [InlineData(0,"NaN")]
    [InlineData(1,"Infinity")]
    public void Missing_or_nonfinite_bias_is_refused(int index,string invalid)
    { using var c=new Case("model version 4.82");string[] values=["1","1","0"];values[index]=invalid;Assert.Equal(31,c.Child(Environment.GetEnvironmentVariable("SPICE_BSIM482_KERNEL")!,[c.ParametersPath,values[0],values[1],values[2],c.Output],"bias"));Assert.False(File.Exists(c.Output)); }

    [Fact] public void Gate_resistance_preserves_an_internal_unknown()
    { using var c=new Case("model version 4.82\nmodel rgatemod 1");Assert.Equal(0,c.Run(1,1,0));Assert.Equal(5,c.Result.GetProperty("nodes").GetInt32());Assert.Equal(25,c.Array("g").Length); }

    [Fact] public void Existing_output_is_preserved()
    { using var c=new Case("model version 4.82");File.WriteAllText(c.Output,"sentinel");Assert.Equal(34,c.Child(Environment.GetEnvironmentVariable("SPICE_BSIM482_KERNEL")!,[c.ParametersPath,"1","1","0",c.Output],"preserve"));Assert.Equal("sentinel",File.ReadAllText(c.Output)); }

    [Fact] public void Scratch_outside_artifact_root_is_refused_before_creation()
    {
        var previous=Environment.GetEnvironmentVariable("SPICE_BSIM482_TEST_ROOT");
        try { Environment.SetEnvironmentVariable("SPICE_BSIM482_TEST_ROOT",Environment.GetFolderPath(Environment.SpecialFolder.UserProfile));Assert.Throws<InvalidOperationException>(()=>new Case("model version 4.82")); }
        finally { Environment.SetEnvironmentVariable("SPICE_BSIM482_TEST_ROOT",previous); }
    }

    [Theory]
    [InlineData(false,-1.0,1.0,0.0)]
    [InlineData(true,-1.0,-1.0,0.0)]
    public void One_load_preserves_requested_reverse_and_polarity_bias(bool pmos,double vd,double vg,double vb)
    {
        using var c=new Case("model version 4.82"+(pmos?"\nmodel pmos 1":""));Assert.Equal(0,c.Run(vd,vg,vb));
        var actual=c.Array("evaluatedBias");Close(vd,actual[0],1e-12,0);Close(vg,actual[1],1e-12,0);Close(vb,actual[2],1e-12,0);
    }

    [Theory]
    [InlineData(1.0,1.0,false)]
    [InlineData(-1.0,1.0,false)]
    [InlineData(-1.0,-1.0,true)]
    public void Default_fixed_bias_agrees_with_independent_ngspice(double vd,double vg,bool pmos)
    {
        using var c=new Case("model version 4.82"+(pmos?"\nmodel pmos 1":""));Assert.Equal(0,c.Run(vd,vg,0));
        var oracle=Environment.GetEnvironmentVariable("SPICE_BSIM482_ORACLE")??throw new InvalidOperationException("Set oracle executable");
        var deck=Path.Combine(c.Directory,"oracle.cir");
        File.WriteAllText(deck,"""
            BSIM4 fixed-bias independent reference
            Vd d 0 1
            Vg g 0 1
            Vs s 0 0
            Vb b 0 0
            M1 d g s b mod l=1u w=10u
            .model mod nmos level=14 version=4.82
            .control
            set wr_singlescale
            set wr_vecnames
            set numdgt=17
            op
            wrdata oracle.txt @m1[id] @m1[gm] @m1[gds] @m1[gmbs] @m1[qg] @m1[qd] @m1[qb]
            quit
            .endc
            .end
            """.Replace("Vd d 0 1","Vd d 0 "+vd.ToString("R",CultureInfo.InvariantCulture)).Replace("Vg g 0 1","Vg g 0 "+vg.ToString("R",CultureInfo.InvariantCulture)).Replace("mod nmos","mod "+(pmos?"pmos":"nmos")));
        Assert.Equal(0,c.Child(oracle,["-b",deck],"oracle"));
        var reference=File.ReadAllLines(Path.Combine(c.Directory,"oracle.txt"))[1].Split((char[]?)null,StringSplitOptions.RemoveEmptyEntries).Select(x=>double.Parse(x,CultureInfo.InvariantCulture)).Skip(1).ToArray();
        var intrinsic=c.Array("intrinsicQ");
        var actual=new[]{c.Number("cd"),c.Number("gm"),c.Number("gds"),c.Number("gmbs"),intrinsic[0],intrinsic[1],intrinsic[2]};
        Assert.Equal(7,reference.Length);
        for(var i=0;i<7;i++)Close(reference[i],actual[i],i<4?1e-12:1e-22,1e-7);
        // Terminal history includes overlap/depletion charge; @m[qg] is intrinsic charge.
        Assert.True(Math.Abs(c.Array("statesQ")[0]-intrinsic[0])>1e-15);
    }

    [Property(MaxTest=32,Replay="7091,2026113011")]
    public void Fixed_bias_jacobians_match_independent_finite_differences(int seed)
    {
        double vd=.1+Math.Abs((long)seed%901)/1000,vg=.5+Math.Abs((long)seed%701)/1000,vb=-.1;
        VerifyJacobians(vd,vg,vb,false);
    }

    [Theory]
    [InlineData(-.4,1.0,-.1,false)]
    [InlineData(-1.0,-1.0,.1,true)]
    public void Signed_jacobians_match_independent_finite_differences(double vd,double vg,double vb,bool pmos)
    { VerifyJacobians(vd,vg,vb,pmos); }

    private static void VerifyJacobians(double vd,double vg,double vb,bool pmos)
    {
        using var c=new Case("model version 4.82"+(pmos?"\nmodel pmos 1":""));Assert.Equal(0,c.Run(vd,vg,vb));
        var g=c.Array("g");var cap=c.Array("c");var f=c.Array("f");
        Close(0,f.Sum(),1e-14,0);Assert.Equal(0,c.Result.GetProperty("integrations").GetInt32());
        foreach(int column in new[]{0,1,3})
        {
            const double delta=1e-5;
            Assert.Equal(0,c.Run(vd+(column==0?delta:0),vg+(column==1?delta:0),vb+(column==3?delta:0)));
            var plusF=c.Array("f");var plusQ=c.PhysicalQ();
            Assert.Equal(0,c.Run(vd-(column==0?delta:0),vg-(column==1?delta:0),vb-(column==3?delta:0)));
            var minusF=c.Array("f");var minusQ=c.PhysicalQ();
            for(var row=0;row<4;row++)
            {
                Close(g[row*4+column],(plusF[row]-minusF[row])/(2*delta),1e-11,1e-4);
                Close(cap[row*4+column],(plusQ[row]-minusQ[row])/(2*delta),1e-20,1e-4);
            }
        }
        for(var i=0;i<4;i++)
        {
            Close(0,Enumerable.Range(0,4).Sum(j=>g[i*4+j]),1e-12,0);
            Close(0,Enumerable.Range(0,4).Sum(j=>cap[j*4+i]),1e-25,0);
        }
    }

    private static void Close(double expected,double actual,double absolute,double relative)
    { Assert.True(double.IsFinite(expected)&&double.IsFinite(actual));Assert.True(Math.Abs(expected-actual)<=absolute+relative*Math.Abs(expected),$"expected {expected:R}, actual {actual:R}"); }

    private sealed class Case:IDisposable
    {
        public string Directory{get;}public string Output=>Path.Combine(Directory,"result.json");
        private string Parameters=>Path.Combine(Directory,"parameters.txt");
        public string ParametersPath=>Parameters;
        public JsonElement Result{get{using var doc=JsonDocument.Parse(File.ReadAllText(Output));return doc.RootElement.Clone();}}
        public Case(string parameters)
        {
            var root=Path.GetFullPath(Environment.GetEnvironmentVariable("SPICE_BSIM482_TEST_ROOT")??throw new InvalidOperationException("Set E: test root"));
            var artifacts=Path.GetFullPath(Environment.GetEnvironmentVariable("CODEX_ARTIFACT_ROOT")??"E:/Artifacts").TrimEnd(Path.DirectorySeparatorChar,Path.AltDirectorySeparatorChar);
            if(!root.Equals(artifacts,StringComparison.OrdinalIgnoreCase)&&!root.StartsWith(artifacts+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase))throw new InvalidOperationException("Test scratch must stay under artifact root");
            if(!System.IO.Directory.Exists(root))throw new DirectoryNotFoundException(root);
            Directory=Path.Combine(root,Guid.NewGuid().ToString("N"));System.IO.Directory.CreateDirectory(Directory);File.WriteAllText(Parameters,parameters+"\n");
        }
        public int Run(double d,double g,double b){if(File.Exists(Output))File.Delete(Output);return Child(Environment.GetEnvironmentVariable("SPICE_BSIM482_KERNEL")??throw new InvalidOperationException("Set kernel executable"),[Parameters,d.ToString("R",CultureInfo.InvariantCulture),g.ToString("R",CultureInfo.InvariantCulture),b.ToString("R",CultureInfo.InvariantCulture),Output],"kernel");}
        public int Child(string exe,string[] arguments,string label)
        {
            var info=new ProcessStartInfo(exe){WorkingDirectory=Directory,UseShellExecute=false,CreateNoWindow=true,RedirectStandardOutput=true,RedirectStandardError=true};foreach(var arg in arguments)info.ArgumentList.Add(arg);
            using var process=Process.Start(info)??throw new InvalidOperationException("Child unavailable");var stdout=process.StandardOutput.ReadToEndAsync();var stderr=process.StandardError.ReadToEndAsync();
            if(!process.WaitForExit(30000)){process.Kill(true);process.WaitForExit();throw new TimeoutException("Fixed-bias child exceeded 30 seconds");}
            File.AppendAllText(Path.Combine(Directory,label+".stdout"),stdout.GetAwaiter().GetResult());File.AppendAllText(Path.Combine(Directory,label+".stderr"),stderr.GetAwaiter().GetResult());return process.ExitCode;
        }
        public double Number(string name)=>Result.GetProperty(name).GetDouble();
        public double[] Array(string name)=>Result.GetProperty(name).EnumerateArray().Select(v=>v.GetDouble()).ToArray();
        public double[] PhysicalQ(){var q=Array("statesQ");return [q[1],q[0],-q.Sum(),q[2]];}
        // Raw results intentionally remain available to reproduce counterexamples.
        public void Dispose(){}
    }
}
