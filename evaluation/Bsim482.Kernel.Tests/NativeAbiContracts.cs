using System.Runtime.InteropServices;
using System.Diagnostics;
using System.Globalization;
using System.Text;
using FsCheck.Xunit;
using Xunit;

/// <summary>Checks the real opaque native interface, not a managed model substitute.</summary>
public sealed class NativeAbiContracts
{
    private static readonly Lazy<nint> Library=new(()=>NativeLibrary.Load(Environment.GetEnvironmentVariable("SPICE_BSIM482_PROVIDER")??throw new InvalidOperationException("Set trusted native provider")));
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate uint Version();
    [Fact] public void Version_identifies_DC_only_ABI_1()
    { var version=Marshal.GetDelegateForFunctionPointer<Version>(NativeLibrary.GetExport(Library.Value,"bsim482_abi_version"));Assert.Equal(0x00010001u,version());
      var lineage=Bind<Version>("source_lineage")();Assert.Contains(lineage,new uint[]{0x00000482u,0x00470483u}); }

    [Theory]
    [InlineData(4.8)]
    [InlineData(4.82)]
    [InlineData(4.83)]
    public void Card_version_aliases_preserve_the_selected_compiled_lineage(double version)
    {
        using var c=new Model();var lineage=Bind<Version>("source_lineage")();
        var supported=version==4.82||lineage==0x00470483u;
        Assert.Equal(supported?0:4,c.Real(0,"version",version));
        c.Ready();Assert.True(c.Trial([1,1,0,0]).F[0]>0);
        Assert.Equal(lineage,Bind<Version>("source_lineage")());
    }
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(int polarity,[MarshalAs(UnmanagedType.LPUTF8Str)]string path,out nint handle);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate void Destroy(nint handle);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Real(nint h,int scope,[MarshalAs(UnmanagedType.LPUTF8Str)]string name,double value);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Integer(nint h,int scope,[MarshalAs(UnmanagedType.LPUTF8Str)]string name,int value);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Prepare(nint h,double temperature,double gmin,ref uint nodes);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(int scope,ref uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Info(int scope,uint index,[Out]byte[] name,uint capacity,ref int kind);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Node(nint h,uint index,[Out]byte[] name,uint capacity);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Evaluate(nint h,[In]double[] bias,uint count,[Out]double[] f,uint fCount,[Out]double[] g,uint gCount);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Error(nint h,[Out]byte[] message,uint capacity);
    private static T Bind<T>(string name) where T:Delegate=>Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(Library.Value,"bsim482_"+name));

    [Fact] public void Metadata_contains_real_input_types_and_checks_buffers()
    {
        foreach(var scope in new[]{0,1})
        {
            uint count=0;Assert.Equal(0,Bind<Count>("parameter_count")(scope,ref count));Assert.True(count>10);
            var names=new HashSet<string>();
            for(uint i=0;i<count;i++){byte[] text=new byte[128];int kind=0;Assert.Equal(0,Bind<Info>("parameter_info")(scope,i,text,128,ref kind));Assert.InRange(kind,1,3);Assert.True(names.Add(Text(text)));}
            Assert.Contains(scope==0?"version":"l",names);
            byte[] sentinel=[42];int old=77;Assert.Equal(3,Bind<Info>("parameter_info")(scope,0,sentinel,1,ref old));Assert.Equal(42,sentinel[0]);Assert.Equal(77,old);
            Assert.Equal(1,Bind<Info>("parameter_info")(scope,count,new byte[128],128,ref old));
        }
        uint unchanged=91;Assert.Equal(1,Bind<Count>("parameter_count")(9,ref unchanged));Assert.Equal(91u,unchanged);
    }

    [Fact] public void Preparation_freezes_parameters_and_invalid_values_preserve_readiness()
    {
        using var c=new Model();Assert.Equal(4,c.Real(0,"typo",1));Assert.Equal(1,c.Real(0,"rgatemod",1));Assert.Equal(4,c.Real(0,"version",4.81));Assert.Equal(1,c.Real(1,"l",-1));Assert.Equal(1,c.Real(0,"vth0",double.NaN));
        Assert.Equal(0,c.Integer(0,"trnqsmod",1));uint n=97;Assert.Equal(4,c.Prepare(27,1e-12,ref n));Assert.Equal(97u,n);Assert.Equal(0,c.Integer(0,"trnqsmod",0));
        Assert.Equal(0,c.Prepare(27,1e-12,ref n));Assert.Equal(4u,n);Assert.Equal(2,c.Real(0,"vth0",.5));Assert.Equal(2,c.Prepare(27,1e-12,ref n));
        double[] f=Enumerable.Repeat(42d,4).ToArray(),g=Enumerable.Repeat(42d,16).ToArray();
        Assert.Equal(1,c.Evaluate([double.NaN,1,0,0],f,g));Assert.All(f,x=>Assert.Equal(42,x));Assert.All(g,x=>Assert.Equal(42,x));
        Assert.Equal(0,c.Evaluate([1,1,0,0],f,g));Assert.True(f[0]>0);
    }

    [Fact] public void Topology_preserves_every_series_gate_and_body_unknown()
    {
        using var c=new Model();Assert.Equal(0,c.Integer(0,"rgatemod",3));Assert.Equal(0,c.Integer(0,"rbodymod",1));Assert.Equal(0,c.Integer(0,"rdsmod",1));c.Ready();
        Assert.Equal(new[]{"d","g","s","b","drain","source","gate","midgate","dbody","body","sbody"},c.Names());
        double[] f=Enumerable.Repeat(42d,11).ToArray(),g=Enumerable.Repeat(42d,121).ToArray();
        Assert.Equal(3,c.Evaluate([1,1,0,0],f,g));Assert.All(f,x=>Assert.Equal(42,x));
    }

    [Property(MaxTest=16,Replay="7093,2026113013")]
    public void Full_internal_gate_Jacobian_matches_differences_without_history_leak(int seed)
    {
        using var c=new Model();Assert.Equal(0,c.Integer(0,"rgatemod",1));c.Ready();Assert.Equal(5u,c.Nodes);
        var bias=new[]{.5+Math.Abs((long)seed%401)/1000,1.1,0,-.1,.9};
        var baseline=c.Trial(bias);Close(0,baseline.F.Sum(),1e-12,0);
        for(var column=0;column<5;column++)
        {
            const double delta=1e-5;var plus=(double[])bias.Clone();var minus=(double[])bias.Clone();plus[column]+=delta;minus[column]-=delta;
            var a=c.Trial(plus);var b=c.Trial(minus);
            for(var row=0;row<5;row++)Close(baseline.G[row*5+column],(a.F[row]-b.F[row])/(2*delta),1e-10,1e-4);
        }
        var repeated=c.Trial(bias);for(var i=0;i<5;i++)Close(baseline.F[i],repeated.F[i],1e-15,1e-12);
        var shifted=c.Trial(bias.Select(x=>x+2).ToArray());for(var i=0;i<5;i++)Close(baseline.F[i],shifted.F[i],1e-12,1e-10);
    }

    [Theory]
    [InlineData(1,1.0,1.0,27.0,1.0)]
    [InlineData(-1,-1.0,-1.0,27.0,1.0)]
    [InlineData(1,-.4,1.0,27.0,1.0)]
    [InlineData(1,1.0,1.0,100.0,5.0)]
    [InlineData(-1,-1.0,-1.0,-55.0,1.0)]
    public async Task DC_terminal_currents_agree_with_independent_ngspice(int polarity,double vd,double vg,double temperature,double fingers)
    {
        using var c=new Model(polarity);Assert.Equal(0,c.Real(1,"nf",fingers));c.Ready(temperature);var trial=c.Trial([vd,vg,0,0]);
        var deck=Path.Combine(c.Directory,"reference.cir");
        File.WriteAllText(deck,FormattableString.Invariant($"""
            Opaque ABI fixed-bias reference
            Vd d 0 {vd:R}
            Vg g 0 {vg:R}
            Vs s 0 0
            Vb b 0 0
            M1 d g s b model l=1u w=10u nf={fingers:R}
            .model model {(polarity==1?"nmos":"pmos")} level=14 version=4.82
            .temp {temperature:R}
            .control
            set wr_singlescale
            set wr_vecnames
            set numdgt=17
            op
            wrdata currents.txt i(vd) i(vg) i(vs) i(vb)
            quit
            .endc
            .end
            """));
        var start=new ProcessStartInfo(Environment.GetEnvironmentVariable("SPICE_BSIM482_ORACLE")!){WorkingDirectory=c.Directory,UseShellExecute=false,CreateNoWindow=true,RedirectStandardOutput=true,RedirectStandardError=true};start.ArgumentList.Add("-b");start.ArgumentList.Add(deck);
        using var process=Process.Start(start)!;var stdout=process.StandardOutput.ReadToEndAsync();var stderr=process.StandardError.ReadToEndAsync();using var deadline=new CancellationTokenSource(TimeSpan.FromSeconds(30));
        try { await process.WaitForExitAsync(deadline.Token); }catch(OperationCanceledException){process.Kill(true);await process.WaitForExitAsync();throw new TimeoutException();}
        File.WriteAllText(Path.Combine(c.Directory,"oracle.stdout"),await stdout);File.WriteAllText(Path.Combine(c.Directory,"oracle.stderr"),await stderr);Assert.Equal(0,process.ExitCode);
        var values=File.ReadAllLines(Path.Combine(c.Directory,"currents.txt"))[1].Split((char[]?)null,StringSplitOptions.RemoveEmptyEntries).Skip(1).Select(x=>double.Parse(x,CultureInfo.InvariantCulture)).ToArray();Assert.Equal(4,values.Length);
        for(var i=0;i<4;i++)Close(-values[i],trial.F[i],1e-12,1e-7);
    }

    [Fact] public void Independent_handles_and_repeated_lifecycle_do_not_share_stamps()
    {
        for(var iteration=0;iteration<16;iteration++)
        { using var a=new Model();using var b=new Model(-1);a.Ready();b.Ready();var first=a.Trial([1,1,0,0]);b.Trial([-1,-1,0,0]);var again=a.Trial([1,1,0,0]);Assert.Equal(first.F,again.F); }
    }

    [Theory]
    [InlineData(1)]
    [InlineData(-1)]
    public void All_eleven_nodes_have_current_Jacobians_for_supplied_internal_bias(int polarity)
    {
        using var c=new Model(polarity);Assert.Equal(0,c.Integer(0,"rgatemod",3));Assert.Equal(0,c.Integer(0,"rbodymod",1));Assert.Equal(0,c.Integer(0,"rdsmod",1));c.Ready();Assert.Equal(11u,c.Nodes);
        var bias=new[]{.8,1.1,0,-.1,.75,.02,.95,1.0,-.05,-.08,-.1}.Select(x=>x*polarity).ToArray();var baseline=c.Trial(bias);Close(0,baseline.F.Sum(),1e-11,0);
        for(var column=0;column<11;column++)
        {
            const double step=1e-6;var plus=(double[])bias.Clone();var minus=(double[])bias.Clone();plus[column]+=step;minus[column]-=step;var a=c.Trial(plus);var b=c.Trial(minus);
            for(var row=0;row<11;row++)Close(baseline.G[row*11+column],(a.F[row]-b.F[row])/(2*step),1e-9,1e-4);
        }
    }

    [Fact] public void Existing_diagnostic_file_is_preserved_and_failed_model_is_not_ready()
    {
        using var c=new Model();File.WriteAllText(c.Log,"sentinel");uint n=55;Assert.Equal(6,c.Prepare(27,1e-12,ref n));Assert.Equal(55u,n);Assert.Equal("sentinel",File.ReadAllText(c.Log));Assert.Equal(2,c.Evaluate([1,1,0,0],new double[4],new double[16]));
    }

    [Fact] public void Invalid_effective_geometry_faults_setup_and_retains_a_structured_error()
    {
        using var c=new Model();Assert.Equal(0,c.Real(0,"lint",1e-6));uint nodes=91;
        Assert.Equal(5,c.Prepare(27,1e-12,ref nodes));Assert.Equal(91u,nodes);Assert.Contains("setup",c.LastError());Assert.Equal(2,c.Real(1,"l",2e-6));
        double[] f=[42,42,42,42];Assert.Equal(2,c.Evaluate([1,1,0,0],f,new double[16]));Assert.All(f,x=>Assert.Equal(42,x));
    }

    [Fact] public void Overflowing_voltage_difference_is_input_error_and_preserves_ready_state()
    {
        using var c=new Model();c.Ready();double[] f=[42,42,42,42];var g=Enumerable.Repeat(42d,16).ToArray();
        Assert.Equal(1,c.Evaluate([double.MaxValue,1,-double.MaxValue,0],f,g));Assert.All(f,x=>Assert.Equal(42,x));Assert.All(g,x=>Assert.Equal(42,x));
        Assert.Equal(0,c.Evaluate([1,1,0,0],f,g));
    }

    private static string Text(byte[] text)=>Encoding.UTF8.GetString(text.TakeWhile(x=>x!=0).ToArray());
    private static void Close(double expected,double actual,double absolute,double relative)
    { Assert.True(double.IsFinite(actual));Assert.True(Math.Abs(expected-actual)<=absolute+relative*Math.Abs(expected),$"expected {expected:R}, actual {actual:R}"); }
    private sealed class Model:IDisposable
    {
        public string Directory{get;}public string Log=>Path.Combine(Directory,"model.log");private nint handle;public uint Nodes{get;private set;}
        public Model(int polarity=1)
        {
            var root=Path.GetFullPath(Environment.GetEnvironmentVariable("SPICE_BSIM482_TEST_ROOT")!);var artifacts=Path.GetFullPath(Environment.GetEnvironmentVariable("CODEX_ARTIFACT_ROOT")??"E:/Artifacts").TrimEnd(Path.DirectorySeparatorChar);
            if(!root.StartsWith(artifacts+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase)||!System.IO.Directory.Exists(root))throw new InvalidOperationException("Use existing artifact child");
            Directory=Path.Combine(root,"abi-"+Guid.NewGuid().ToString("N"));System.IO.Directory.CreateDirectory(Directory);
            Assert.Equal(0,Bind<Create>("create")(polarity,Log,out handle));Assert.Equal(0,Real(0,"version",4.82));Assert.Equal(0,Real(1,"l",1e-6));Assert.Equal(0,Real(1,"w",1e-5));
        }
        public int Real(int scope,string name,double value)=>Bind<Real>("set_real")(handle,scope,name,value);
        public int Integer(int scope,string name,int value)=>Bind<Integer>("set_integer")(handle,scope,name,value);
        public int Prepare(double temperature,double gmin,ref uint n){var status=Bind<Prepare>("prepare")(handle,temperature,gmin,ref n);if(status==0)Nodes=n;return status;}
        public void Ready(double temperature=27){uint n=0;Assert.Equal(0,Prepare(temperature,1e-12,ref n));}
        public string[] Names()=>Enumerable.Range(0,(int)Nodes).Select(i=>{byte[] name=new byte[64];Assert.Equal(0,Bind<Node>("node_name")(handle,(uint)i,name,64));return Text(name);}).ToArray();
        public string LastError(){byte[] message=new byte[512];Assert.Equal(0,Bind<Error>("last_error")(handle,message,512));return Text(message);}
        public int Evaluate(double[] bias,double[] f,double[] g)=>Bind<Evaluate>("evaluate_dc")(handle,bias,(uint)bias.Length,f,(uint)f.Length,g,(uint)g.Length);
        public (double[] F,double[] G) Trial(double[] bias)
        {
            // Poison every slot so a missing native write cannot masquerade as
            // a legitimate zero current or zero Jacobian coefficient.
            var f=Enumerable.Repeat(double.NaN,(int)Nodes).ToArray();var g=Enumerable.Repeat(double.NaN,(int)(Nodes*Nodes)).ToArray();
            Assert.Equal(0,Evaluate(bias,f,g));Assert.All(f,x=>Assert.True(double.IsFinite(x)));Assert.All(g,x=>Assert.True(double.IsFinite(x)));return(f,g);
        }
        public void Dispose(){if(handle!=0){Bind<Destroy>("destroy")(handle);handle=0;}}
    }
}
