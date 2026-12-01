using Simulator.RequestedQualification;
using Xunit;
namespace Simulator.Frontend.Tests;

/// <summary>Missing/extra port values and native container labels cannot silently become TF agreement.</summary>
public sealed class TransferFunctionQualificationTests
{
    private const string Raw="Title: TF\nPlotname: Transfer Function\nFlags: real\nNo. Variables: 3\nNo. Points: 1\nVariables:\n0 v(Transfer_function) voltage\n1 v(v1#Input_impedance) voltage\n2 v(output_impedance_at_V(out)) voltage\nValues:\n0 0.6666666666666666\n6000\n1333.3333333333333\n";
    private static VoltageTransfer Operation()=>new("V1",new(0,1,1,1)){Output="v(out)"};
    [Fact]
    public void All_three_port_values_agree_with_explicit_physical_units()
    {
        var result=TransferFunctionQualification.Compare(Operation(),new(2d/3,6000,4000d/3,null),AsciiRaw.Read(Raw));
        Assert.True(result.Agreed);Assert.Equal(new[]{"V/V","ohm","ohm"},result.Observables.Select(o=>o.Unit));
    }
    [Theory]
    [InlineData("v1#Input_impedance","other#Input_impedance")]
    [InlineData("output_impedance_at_V(out)","output_impedance_at_V(other)")]
    [InlineData("Plotname: Transfer Function","Plotname: Operating Point")]
    public void Wrong_or_missing_identity_refuses(string from,string to)
    {
        Assert.False(TransferFunctionQualification.Compare(Operation(),new(2d/3,6000,4000d/3,null),AsciiRaw.Read(Raw.Replace(from,to))).Agreed);
    }
    [Fact]
    public void Open_input_impedance_is_not_coerced_to_zero_or_a_finite_native_sentinel()
    {
        var result=TransferFunctionQualification.Compare(Operation(),new(2d/3,null,4000d/3,null),AsciiRaw.Read(Raw));
        Assert.False(result.Agreed);Assert.NotEmpty(result.Gaps);
    }
    [Fact]
    public void A_wrong_finite_gain_is_a_numerical_failure()
    {
        var result=TransferFunctionQualification.Compare(Operation(),new(.7,6000,4000d/3,null),AsciiRaw.Read(Raw));
        Assert.Equal("numerical_disagreement",result.Status);Assert.Equal(1,result.Observables[0].Failed);
    }
    [Fact]
    public void Exact_absolute_boundary_is_inclusive()
    {
        // Zero reference makes the declared absolute boundary exactly reproducible in binary arithmetic.
        var raw=AsciiRaw.Read(Raw.Replace("0 0.6666666666666666", "0 0"));
        Assert.True(TransferFunctionQualification.Compare(Operation(),new(1e-6,6000,4000d/3,null),raw).Agreed);
        Assert.False(TransferFunctionQualification.Compare(Operation(),new(Math.BitIncrement(1e-6),6000,4000d/3,null),raw).Agreed);
    }
    [Fact]
    public void Relative_allowance_scales_with_large_physical_impedance()
    {
        // Half the 0.600001-ohm allowance passes; reciprocal scaling would incorrectly reject it.
        Assert.True(TransferFunctionQualification.Compare(Operation(),new(2d/3,6000.3,4000d/3,null),AsciiRaw.Read(Raw)).Agreed);
        Assert.False(TransferFunctionQualification.Compare(Operation(),new(2d/3,6000.7,4000d/3,null),AsciiRaw.Read(Raw)).Agreed);
    }}
