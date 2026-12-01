using System.Numerics;
using FsCheck.Xunit;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Syntax.Tests;

public sealed class ControlIdentityTemplateTests
{
    private static ControlCommandSyntax[] Commands(string body)=>DeckParser.Parse(
        "identity templates\n.control\n"+body+"\n.endc\n.end\n",collectDeclarations:true).Declarations!.ControlBlocks.Single().Commands.ToArray();

    [Fact]
    public void Generated_templates_resolve_current_and_saved_complex_vectors_as_data()
    {
        var commands=Commands("setplot new\nset gold=$curplot\nlet first=2\nlet second=3\nop\nlet total=0\nforeach n first second\nset n_test=\"$n\"\nset n_gold=\"{$gold}.$n\"\nlet difference=abs($n_test-$n_gold)\nlet total=total+difference\nend\nprint total");
        Assert.All(commands,c=>Assert.Null(c.Diagnostic));
        var op=commands.Single(c=>c.Kind=="analysis").Range.Start;
        var inputs=new Dictionary<string,Complex[]>{["first"]=[new(2,4)],["second"]=[new(3,0)]};
        var report=ControlVectorExecution.ExecutePlots(commands,new Dictionary<int,IReadOnlyDictionary<string,Complex[]>>{[op]=inputs});
        Assert.Empty(report.Diagnostics);Assert.Equal("total = 4",Assert.Single(report.Output));
        Assert.Equal(new Complex(2,4),inputs["first"][0]);
    }

    [Theory]
    [InlineData("set abstol=\"$n\"")]
    [InlineData("set n_test=\"$n;quit 0\"")]
    [InlineData("set n_gold=\"../../$n\"")]
    [InlineData("set n_gold=\"{$gold\"")]
    public void Physical_options_and_unsafe_templates_do_not_become_identity_assignments(string text)
        =>Assert.NotEqual("identity_set",Assert.Single(Commands(text)).Kind);

    [Theory]
    [InlineData("foreach n first\nset n_test=\"$missing\"\nend","unknown_control_variable:missing")]
    [InlineData("foreach n missing\nset n_test=\"$n\"\nlet result=$n_test\nend","unknown_control_vector:v(missing)")]
    public void Missing_bindings_and_vectors_never_become_zero(string body,string error)
        =>Assert.Equal(error,Assert.Throws<InvalidDataException>(()=>ControlVectorExecution.ExecuteComplex(
            Commands(body),new Dictionary<string,Complex[]>())).Message);

    [Theory]
    [InlineData(false)]
    [InlineData(true)]
    public void Expanded_identity_length_boundary_is_independent_of_source_length(bool overflow)
    {
        var name=new string('a',64);
        var commands=Commands("foreach n "+name+"\nset vector_name=\"$n{$n}"+(overflow?"x":"")+"\"\necho $vector_name\nend");
        if(overflow)Assert.Equal("control_identity_template_budget",Assert.Throws<InvalidDataException>(()=>
            ControlVectorExecution.ExecuteComplex(commands,new Dictionary<string,Complex[]>())).Message);
        else Assert.Equal(new string('a',128),Assert.Single(ControlVectorExecution.ExecuteComplex(commands,new Dictionary<string,Complex[]>()).Output));
    }

    [Property(MaxTest=32,Replay="407,20261201")]
    public void Literal_name_substitution_preserves_the_entire_identity(byte size)
    {
        var value="node"+new string('x',size%30);
        var report=ControlVectorExecution.ExecuteComplex(Commands("foreach n "+value+"\nset vector_name=\"$n\"\necho $vector_name\nend"),new Dictionary<string,Complex[]>());
        Assert.Equal(value,Assert.Single(report.Output));
    }
}
