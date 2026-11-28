using Simulator.Client;
using Simulator.Syntax;
using System.Text.Json;
using Xunit;

namespace Simulator.Frontend.Tests;

public sealed class TimeSourceTests
{
    [Theory]
    [InlineData("V","2*time",0)]
    [InlineData("I","10*time*exp(-5*time)",0)]
    [InlineData("I","law(time)",0)]
    [InlineData("V","exp(time)",1)]
    [InlineData("I","time+2",2)]
    public void Pure_time_sources_keep_their_runtime_tree_and_zero_time_bias(string quantity,string expression,double initial)
    {
        var syntax=DeckParser.Parse("Time\n.param gain=10\n.func law(t) {gain*t*exp(-5*t)}\nV1 a 0 DC 0 AC 1\nR1 a 0 1k\nB1 out 0 "+quantity+"={"+expression+"}\nR2 out 0 1\n.op\n.dc V1 0 1 1\n.ac lin 2 10 20\n.tran 100u 20m\n.end\n",collectDeclarations:true);
        var plan=RequestedAnalysis.Prepare(syntax);
        Assert.True(plan.Success,string.Join(',',plan.Diagnostics.Select(d=>d.Code)));
        Assert.Equal(4,plan.Operations.Length);
        var wire=plan.CircuitPreparation!.Origins.Single(o=>o.LocalName=="B1").WireId;
        var bias=plan.Operations[0].Requests[0].Circuit.Elements.Single(e=>e.Id==wire);
        Assert.Equal(initial,quantity=="V"?Assert.IsType<Voltage>(bias).Volts:Assert.IsType<Current>(bias).Amps);
        var phasor=Assert.Single(Assert.IsType<Ac>(plan.Operations[2].Requests[0].Analysis).SourcePhasors!,p=>p.Id==wire);
        Assert.Equal(0,phasor.Real);Assert.Equal(0,phasor.Imag);
        var transient=Assert.IsType<TransientConfigured>(Assert.Single(plan.Operations[3].Requests).Analysis);
        Assert.True(transient.Options.LinearTrapezoidalRestarts);
        using var json=JsonDocument.Parse(JsonSerializer.Serialize(transient.Options.Sources,WireFormat.Options));
        var source=Assert.Single(json.RootElement.EnumerateArray());
        Assert.Equal("time_expression",source.GetProperty("waveform").GetProperty("kind").GetString());
        Assert.False(OperatingPointBridge.Lower(syntax).Success);
    }

    [Theory]
    [InlineData("time+v(a)")]
    [InlineData("floor(time)")]
    [InlineData("abs(time)")]
    [InlineData("time+hertz")]
    [InlineData("ln(time)")]
    [InlineData("exp(time+1000)")]
    public void Unsupported_dependencies_discontinuities_and_invalid_initial_values_refuse_atomically(string expression)
    {
        var syntax=DeckParser.Parse("Bad time\nV1 a 0 1\nB1 out 0 V={"+expression+"}\nR1 out 0 1\n.tran 1u 10u\n.end\n",collectDeclarations:true);
        var plan=RequestedAnalysis.Prepare(syntax);Assert.False(plan.Success);Assert.Empty(plan.Operations);
    }

    [Fact]
    public void Default_typed_configuration_preserves_the_older_linear_wire_contract()
    {
        var options=new TransientConfiguration(1,.1,Method:"trapezoidal");
        using var oldWire=JsonDocument.Parse(JsonSerializer.Serialize(options,WireFormat.Options));
        Assert.False(oldWire.RootElement.TryGetProperty("linear_trapezoidal_restarts",out _));
        using var opted=JsonDocument.Parse(JsonSerializer.Serialize(options with{LinearTrapezoidalRestarts=true},WireFormat.Options));
        Assert.True(opted.RootElement.GetProperty("linear_trapezoidal_restarts").GetBoolean());
    }
}
