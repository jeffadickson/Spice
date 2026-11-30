using Simulator.RequestedQualification;
using System.Globalization;
using FsCheck;
using FsCheck.Xunit;
using Xunit;

namespace Simulator.Frontend.Tests;

/// <summary>ngspice exports real model capacitance vectors alongside complex AC phasors.</summary>
public sealed class MixedScalarRawTests
{
    private const string Mixed="Title: scalar capacitance\nPlotname: AC Analysis\nFlags: complex\nNo. Variables: 3\nNo. Points: 1\nVariables:\n0 frequency frequency\n1 v(a) voltage\n2 @d1[cd] capacitance\nValues:\n0 100,0\n1,-2\n2e-9\n";

    [Fact]
    public void Real_capacitance_is_an_explicit_bias_scalar_in_a_complex_plot()
    {
        var raw=AsciiRaw.Read(Mixed);
        Assert.True(raw.Complex);
        Assert.Equal(2e-9,raw.Points[0][2].Real);
        Assert.Equal(0,raw.Points[0][2].Imag);
        Assert.Equal(-2,raw.Points[0][1].Imag);
    }

    [Theory]
    [InlineData("voltage")]
    [InlineData("current")]
    [InlineData("unknown")]
    public void A_missing_phasor_component_is_not_invented_for_other_dimensions(string dimension) =>
        Assert.Throws<InvalidDataException>(()=>AsciiRaw.Read(Mixed.Replace("@d1[cd] capacitance","@d1[cd] "+dimension)));

    [Theory]
    [InlineData("NaN")]
    [InlineData("Infinity")]
    [InlineData("2e-9,0,0")]
    [InlineData("2e-9,")]
    public void Malformed_or_nonfinite_scalars_refuse(string value) =>
        Assert.Throws<InvalidDataException>(()=>AsciiRaw.Read(Mixed.Replace("2e-9\n",value+"\n")));

    [Fact]
    public void Explicit_complex_capacitance_is_retained_without_discarding_its_imaginary_part()
    {
        var raw=AsciiRaw.Read(Mixed.Replace("2e-9\n","2e-9,3e-9\n"));
        Assert.Equal(3e-9,raw.Points[0][2].Imag);
    }

    [Property(MaxTest=128,Replay="3841,2026113003")]
    public bool Scalar_and_explicit_real_quadrature_encodings_roundtrip(int value)
    {
        var number=value*1e-18;
        var text=number.ToString("R",CultureInfo.InvariantCulture);
        var scalar=AsciiRaw.Read(Mixed.Replace("2e-9\n",text+"\n")).Points[0][2];
        var padded=AsciiRaw.Read(Mixed.Replace("2e-9\n",text+",0\n")).Points[0][2];
        return scalar.Real==number&&scalar.Imag==0&&scalar==padded;
    }

    [Property(MaxTest=128,Replay="7741,2026113003")]
    public bool Nonwhite_fuzzed_tails_never_become_successful_data(NonNull<string> input)
    {
        var suffix=input.Get.Length>256?input.Get[..256]:input.Get;
        if(string.IsNullOrWhiteSpace(suffix))return true;
        try{AsciiRaw.Read(Mixed+suffix);return false;}
        catch(InvalidDataException){return true;}
    }
}
