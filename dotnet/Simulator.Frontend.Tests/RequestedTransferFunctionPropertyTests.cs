using System.Globalization;
using System.Text.Json;
using Simulator.Client;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;

/// <summary>Independent divider identities challenge actual requested TF execution on changing component values.</summary>
public sealed class RequestedTransferFunctionPropertyTests
{
    [TransferProperty]
    public bool Positive_divider_port_quantities_match_independent_network_identities(int a,int b)
    {
        var root=Environment.GetEnvironmentVariable("SPICE_TF_PROPERTY_ROOT")!;
        if(!Directory.Exists(root))throw new DirectoryNotFoundException(root);
        var folder=Path.Combine(root,Guid.NewGuid().ToString("N"));Directory.CreateDirectory(folder);
        var r1=1+(uint)a%10000;var r2=1+(uint)b%10000;
        var text=$"Divider transfer\nV1 in 0 2\nR1 in out {r1.ToString(CultureInfo.InvariantCulture)}\nR2 out 0 {r2.ToString(CultureInfo.InvariantCulture)}\nC1 out 0 1n\n.tf v(out) V1\n.end\n";
        File.WriteAllText(Path.Combine(folder,"input.cir"),text);
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse(text,collectDeclarations:true),backend:"faer");
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        using var deadline=new CancellationTokenSource(TimeSpan.FromSeconds(30));
        var result=RequestedAnalysis.ExecuteAsync(plan,new SimulationClient(Environment.GetEnvironmentVariable("SPICE_TF_ENGINE")!),deadline.Token).GetAwaiter().GetResult().Single();
        File.WriteAllText(Path.Combine(folder,"result.json"),JsonSerializer.Serialize(result));
        Assert.True(result.Success,result.Diagnostic?.Code);Assert.Empty(result.Points);
        var value=result.TransferFunction!;var sum=(double)r1+r2;
        return Math.Abs(value.Gain!.Value-r2/sum)<1e-6&&Math.Abs(value.InputOhms!.Value-sum)<1e-3&&Math.Abs(value.OutputOhms!.Value-r1*(double)r2/sum)<1e-3;
    }
    private sealed class TransferPropertyAttribute:FsCheck.Xunit.PropertyAttribute
    {
        public TransferPropertyAttribute(){MaxTest=32;Replay="8129,2026120101";
            if(!File.Exists(Environment.GetEnvironmentVariable("SPICE_TF_ENGINE"))||!Directory.Exists(Environment.GetEnvironmentVariable("SPICE_TF_PROPERTY_ROOT")))
                Skip="Set SPICE_TF_ENGINE and isolated SPICE_TF_PROPERTY_ROOT";
        }
    }
}
