using System.Text.Json;
using Simulator.RequestedQualification;
using Xunit;

namespace Simulator.Frontend.Tests;

/// <summary>Independent, authored charge witnesses; these never count as additional original corpus repairs.</summary>
public sealed class SidewallDynamicNativeTests
{
    [RequestedNativeFact]
    public Task Sparse_sidewall_ac_and_transient_keep_all_native_charge_observables() => Verify("faer");

    [RequestedNativeFact]
    public Task Dense_sidewall_ac_and_transient_keep_all_native_charge_observables() => Verify("lu");

    private static async Task Verify(string backend)
    {
        var root=Directory.GetParent(Path.GetDirectoryName(SourceFile())!)!.Parent!.FullName;
        var parent=Environment.GetEnvironmentVariable("SPICE_REQUESTED_ARTIFACTS")!;
        Assert.True(Directory.Exists(parent));
        var output=Path.Combine(parent,"sidewall-"+backend+"-"+Guid.NewGuid().ToString("N"));
        var inventory=Path.Combine(root,"compat","ngspice","diode-sidewall-dynamics-inventory.json");
        await RequestedCorpus.RunAsync([root,root,Environment.GetEnvironmentVariable("SPICE_CORPUS_ENGINE")!,
            Environment.GetEnvironmentVariable("SPICE_CORPUS_NGSPICE")!,inventory,output,"240",backend,"100000"]);
        using var report=JsonDocument.Parse(await File.ReadAllTextAsync(Path.Combine(output,"summary.json")));
        Assert.True(report.RootElement.GetProperty("provenance_valid").GetBoolean());
        var rows=report.RootElement.GetProperty("rows");
        Assert.Equal(2,rows.GetArrayLength());
        var rowIndex=0;
        foreach(var row in rows.EnumerateArray())
        {
            Assert.True(row.GetProperty("requested_executed").GetBoolean(),row.GetRawText());
            Assert.True(row.GetProperty("native_agreed").ValueKind==JsonValueKind.True,row.GetRawText());
            var operation=Assert.Single(row.GetProperty("operations").EnumerateArray());
            var capacitance=Assert.Single(operation.GetProperty("comparison").GetProperty("observables")
                .EnumerateArray(),o=>o.GetProperty("unit").GetString()=="F");
            Assert.Equal(0,capacitance.GetProperty("failed").GetInt32());
            Assert.True(capacitance.GetProperty("points").GetInt32()>1);
            if(operation.GetProperty("kind").GetString()=="tran")
            {
                Assert.Equal(1e-12,operation.GetProperty("output_start_s").GetDouble());
                var raw=AsciiRaw.Read(await File.ReadAllTextAsync(Path.Combine(output,"cases",rowIndex.ToString("D4"),"requested_0","native.raw")));
                Assert.True(raw.Points[0][0].Real>0); // The declared reporting window excludes unavailable native Cd at zero.
                var voltage=Enumerable.Range(0,raw.Variables.Length).Single(i=>raw.Variables[i].Name=="v(anode)");
                var current=Enumerable.Range(0,raw.Variables.Length).Single(i=>raw.Variables[i].Name=="i(vmon)");
                // Independent KVL recovers the junction voltage behind the authored10ohm RS.
                // The sidewall depletion continuation changes branch at PHP*FCS=.2V.
                var junction=raw.Points.Select(p=>p[voltage].Real-10*p[current].Real).ToArray();
                Assert.True(junction.Min()<.2&&junction.Max()>.2);
            }
            rowIndex++;
        }
    }

    private static string SourceFile([System.Runtime.CompilerServices.CallerFilePath]string path="")=>path;
}
