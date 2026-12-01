using System.Diagnostics;
using System.Globalization;
using System.Text.Json;
using Xunit;
namespace Simulator.Frontend.Tests;

/// <summary>Independent RC roots must survive the compiled normal command's archive boundary.</summary>
public sealed class RequestedAnalyticArchivePropertyTests
{
    [ArchiveProperty]
    public bool Every_admitted_positive_RC_has_an_explicit_archived_pole(int input)
    {
        var root=Environment.GetEnvironmentVariable("SPICE_ARCHIVE_PROPERTY_ROOT")!;
        var runner=Environment.GetEnvironmentVariable("SPICE_ARCHIVE_RUNNER")!;
        var engine=Environment.GetEnvironmentVariable("SPICE_ENGINE_EXE")!;
        if(!Directory.Exists(root))throw new DirectoryNotFoundException(root);
        var folder=Path.Combine(root,"case-"+Guid.NewGuid().ToString("N"));Directory.CreateDirectory(folder);
        var source=Path.Combine(folder,"rc.cir");var output=Path.Combine(folder,"output");
        var ohms=1+(uint)input%10000;
        File.WriteAllText(source,$"RC root\nV1 in 0 1\nR1 in out {ohms.ToString(CultureInfo.InvariantCulture)}\nC1 out 0 1n\n.control\npz in 0 out 0 vol pz\n.endc\n.end\n");
        var start=new ProcessStartInfo("dotnet"){UseShellExecute=false,CreateNoWindow=true,RedirectStandardOutput=true,RedirectStandardError=true};
        foreach(var value in new[]{runner,source,engine,output})start.ArgumentList.Add(value);
        using var child=Process.Start(start)??throw new InvalidOperationException("Command did not start");
        var stdout=child.StandardOutput.ReadToEndAsync();var stderr=child.StandardError.ReadToEndAsync();
        if(!child.WaitForExit(30000)){
            // Only this positively owned child tree is cancelled on a timeout.
            child.Kill(entireProcessTree:true);child.WaitForExit();
            throw new TimeoutException(folder);
        }
        File.WriteAllText(Path.Combine(folder,"stdout.log"),stdout.GetAwaiter().GetResult());
        File.WriteAllText(Path.Combine(folder,"stderr.log"),stderr.GetAwaiter().GetResult());
        Assert.Equal(0,child.ExitCode);
        using var summary=JsonDocument.Parse(File.ReadAllText(Path.Combine(output,"summary.json")));
        var operation=summary.RootElement.GetProperty("operations")[0];
        Assert.Equal("executed",summary.RootElement.GetProperty("status").GetString());
        Assert.Equal(0,operation.GetProperty("requested_points").GetInt32());
        Assert.Empty(operation.GetProperty("points").EnumerateArray());
        var analytic=operation.GetProperty("analytic");Assert.Equal("executed",analytic.GetProperty("status").GetString());
        using var result=JsonDocument.Parse(File.ReadAllText(Path.Combine(output,analytic.GetProperty("result").GetString()!)));
        var roots=result.RootElement.GetProperty("pole_zero");Assert.True(roots.GetProperty("success").GetBoolean());
        var poles=roots.GetProperty("poles");Assert.Equal(1,poles.GetArrayLength());Assert.Empty(roots.GetProperty("zeros").EnumerateArray());
        var expected=-1/(ohms*1e-9);
        return Math.Abs(poles[0].GetDouble()-expected)<=1e-6+1e-10*Math.Abs(expected);
    }

    /// <summary>Native command coverage is explicit opt-in; missing executables are a skip, not a pass.</summary>
    private sealed class ArchivePropertyAttribute:FsCheck.Xunit.PropertyAttribute
    {
        public ArchivePropertyAttribute()
        {
            MaxTest=64;Replay="8123,2026113031";
            if(!File.Exists(Environment.GetEnvironmentVariable("SPICE_ARCHIVE_RUNNER"))||
               !File.Exists(Environment.GetEnvironmentVariable("SPICE_ENGINE_EXE"))||
               !Directory.Exists(Environment.GetEnvironmentVariable("SPICE_ARCHIVE_PROPERTY_ROOT")))
                Skip="Set compiled SPICE_ARCHIVE_RUNNER, SPICE_ENGINE_EXE and isolated SPICE_ARCHIVE_PROPERTY_ROOT";
        }
    }
}
