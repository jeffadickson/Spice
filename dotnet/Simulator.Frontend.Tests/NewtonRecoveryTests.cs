using System.Text.Json;
using Simulator.Client;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;

public sealed class NewtonRecoveryTests
{
    private static TransientConfigured Prepare(string body)
    {
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse("Recovery policy\n"+body+"\n.tran 1n 10n\n.end\n",collectDeclarations:true));
        Assert.Empty(plan.Diagnostics);
        return Assert.IsType<TransientConfigured>(Assert.Single(Assert.Single(plan.Operations).Requests).Analysis);
    }
    [Fact]
    public void Ordinary_bipolar_transient_selects_named_pn_recovery_on_the_wire()
    {
        var result=Prepare("V1 c 0 3\nV2 b 0 .6\nQ1 c b 0 mm\n.model mm npn(bf=75 rb=100 cje=1p cjc=3p)");
        var options=Assert.IsType<NewtonOptions>(result.Options.InitialNewton);
        Assert.Equal(NewtonRecoveryProfile.PnCriticalToleranceBand,options.RecoveryProfile);
        Assert.Equal(50,options.MaxIterations);
        Assert.Equal(1e-12,options.CurrentAbsoluteTolerance);
        using var json=JsonDocument.Parse(JsonSerializer.Serialize(result,WireFormat.Options));
        Assert.Equal("pn_critical_tolerance_band",json.RootElement.GetProperty("options")
            .GetProperty("initial_newton").GetProperty("recovery_profile").GetString());
    }
    [Theory]
    [InlineData("bf=75 rb=100 cje=1p cjc=3p",true)]
    [InlineData("bf=75 tf=1n",true)]
    [InlineData("bf=75",false)]
    public void Requested_pn_charge_requires_bounded_local_error_control(string model,bool charge)
    {
        var result=Prepare("V1 c 0 3\nV2 b 0 .6\nQ1 c b 0 mm\n.model mm npn("+model+")");
        Assert.Equal(charge,result.Options.Adaptive is not null);
        if(charge){
            Assert.Equal(1e-7,result.Options.Adaptive!.Relative);
            Assert.Equal(4*result.Options.MaxSteps,result.Options.Adaptive.MaxAttempts);
            Assert.InRange(result.Options.Adaptive.MinStepS,double.Epsilon,result.Options.MaxStepS);
        }
    }
    [Fact]
    public void Mos_bias_retains_its_existing_gmin_and_recovery_policy()
    {
        var result=Prepare("V1 d 0 3\nV2 g 0 1\nM1 d g 0 0 mm\n.model mm nmos(level=1 vto=.7 kp=100u)");
        var options=Assert.IsType<NewtonOptions>(result.Options.InitialNewton);
        Assert.NotNull(options.GminContinuation);
        Assert.Null(options.RecoveryProfile);
    }
    [Fact]
    public void Legacy_client_options_do_not_add_a_recovery_field()
    {
        using var json=JsonDocument.Parse(JsonSerializer.Serialize(new OperatingPointNewton(new NewtonOptions()),WireFormat.Options));
        Assert.False(json.RootElement.GetProperty("options").TryGetProperty("recovery_profile",out _));
    }
    [Theory]
    [InlineData("V1 a 0 1\nR1 b 0 50\nO1 a 0 b 0 line\n.model line ltra(r=2 l=3u c=4n len=5)",false)]
    [InlineData("V1 c 0 1\nV2 b 0 .6\nQ1 c b 0 mm\n.model mm npn(level=4 td=20p cje=1p cjc=2p)",true)]
    [InlineData("V1 d 0 3\nV2 g 0 1\nM1 d g 0 0 mm\n.model mm nmos(level=1 vto=.7 kp=100u)",false)]
    public void Excluded_families_and_mixed_pn_graphs_preserve_their_startup_policy(string body,bool fullSource)
    {
        // A PN element must not accidentally enable the profile for a mixed
        // circuit whose native/MOS/line startup policy was qualified separately.
        var result=Prepare(body+"\nDextra spare 0 dd\nRextra spare 0 1k\n.model dd d(is=1e-14)");
        var options=Assert.IsType<NewtonOptions>(result.Options.InitialNewton);
        Assert.Null(options.RecoveryProfile);
        if(fullSource){Assert.Null(options.Continuation);Assert.Null(options.GminContinuation);}
        else if(body.Contains("M1",StringComparison.Ordinal)){Assert.NotNull(options.GminContinuation);Assert.Null(options.Continuation);}
        else {Assert.NotNull(options.Continuation);Assert.Null(options.GminContinuation);}
    }
    [Theory]
    [InlineData("","trapezoidal")]
    [InlineData(".options method=trap\n","trapezoidal")]
    [InlineData(".options method=gear maxord=1\n","backward_euler")]
    public void Bipolar_requested_transient_uses_the_spice_default_and_preserves_override(string setting,string method)
    {
        var result=Prepare("V1 c 0 3\nV2 b 0 .6\nQ1 c b 0 mm\n.model mm npn(bf=75 rb=100 cje=1p cjc=3p)\n"+setting);
        Assert.Equal(method,result.Options.Method);
    }
}
