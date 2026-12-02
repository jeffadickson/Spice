using System.Numerics;
using FsCheck.Xunit;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Syntax.Tests;

public sealed class ComplexPairReportingTests
{
    private static ControlCommandSyntax[] Commands(string body)=>DeckParser.Parse("complex pair\n.control\n"+body+"\n.endc\n.end\n",collectDeclarations:true).Declarations!.ControlBlocks.Single().Commands.ToArray();

    [Theory]
    [InlineData("(1,(0,2))")]
    [InlineData("(vector(3),2)")]
    public void Pair_components_must_be_real_scalars(string expression)
        =>Assert.Throws<InvalidDataException>(()=>ControlVectorExecution.ExecuteComplex(Commands("let z="+expression),new Dictionary<string,Complex[]>()));

    [Fact]
    public void Real_reporting_does_not_acquire_implicit_complex_values()
        =>Assert.Throws<InvalidDataException>(()=>ControlVectorExecution.Execute(Commands("let z=(1,2)"),new Dictionary<string,double[]>()));

    [Property(MaxTest=32,Replay="409,20261203")]
    public void Complex_square_matches_independent_cartesian_identity(byte first,byte second)
    {
        var a=first%16-8;var b=second%16-8;
        var report=ControlVectorExecution.ExecuteComplex(Commands($"let z=({a},{b})\nlet square=z^2"),new Dictionary<string,Complex[]>());
        var actual=Assert.Single(report.Locals["square"]);
        Assert.True(Complex.Abs(new Complex(actual.Real,actual.Imag)-new Complex(a*a-b*b,2*a*b))<1e-10);
    }
}
