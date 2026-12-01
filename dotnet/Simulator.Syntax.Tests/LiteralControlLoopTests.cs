using System.Numerics;
using System.Collections.Immutable;
using FsCheck.Xunit;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Syntax.Tests;

public sealed class LiteralControlLoopTests
{
    private static ControlCommandSyntax[] Commands(string body)=>DeckParser.Parse(
        "literal loop\n.control\n"+body+"\n.endc\n.end\n",collectDeclarations:true).Declarations!.ControlBlocks.Single().Commands.ToArray();

    [Fact]
    public void Literal_names_select_copied_vectors_in_original_order_and_execute_branches()
    {
        var commands=Commands("let count=0\nforeach n first second first\nif v($n) ne 0\nlet count=count+1\nend\necho $n\nend\nprint count");
        Assert.All(commands,c=>Assert.Null(c.Diagnostic));
        var inputs=new Dictionary<string,Complex[]>{["v(first)"]=[1],["v(second)"]=[2]};
        var report=ControlVectorExecution.ExecuteComplex(commands,inputs);
        Assert.Empty(report.Diagnostics);Assert.Equal(new[]{"first","second","first","count = 3"},report.Output);
        Assert.Equal(Complex.One,inputs["v(first)"][0]);
    }

    [Property(MaxTest=32,Replay="405,20261201")]
    public void Literal_loop_repeats_each_declared_item_once(byte repeats)
    {
        var n=repeats%20+1;
        var commands=Commands("foreach item "+string.Join(' ',Enumerable.Repeat("node",n))+"\necho $item\nend");
        var report=ControlVectorExecution.ExecuteComplex(commands,new Dictionary<string,Complex[]>());
        Assert.Equal(Enumerable.Repeat("node",n),report.Output);
    }

    [Theory]
    [InlineData("foreach n $&nodes first")]
    [InlineData("foreach n first; quit 0")]
    [InlineData("foreach n ../outside")]
    [InlineData("foreach n")]
    public void Mixed_or_unsafe_literal_headers_remain_unqualified(string text)
        =>Assert.NotNull(Assert.Single(Commands(text)).Diagnostic);

    [Theory]
    [InlineData(256,false)]
    [InlineData(257,true)]
    public void Typed_literal_loop_budget_is_inclusive_without_parser_token_interference(int count,bool refuse)
    {
        var commands=Commands("foreach n node\necho $n\nend");
        commands[0]=commands[0] with{Foreach=new("n",""){LiteralItems=Enumerable.Repeat("node",count).ToImmutableArray()}};
        if(refuse)Assert.Equal("control_loop_items",Assert.Throws<InvalidDataException>(()=>
            ControlVectorExecution.ExecuteComplex(commands,new Dictionary<string,Complex[]>())).Message);
        else Assert.Equal(count,ControlVectorExecution.ExecuteComplex(commands,new Dictionary<string,Complex[]>()).Output.Length);
    }

    [Theory]
    [InlineData("curplot")]
    [InlineData("")]
    public void Readonly_or_invalid_loop_variable_cannot_replace_session_state(string name)
    {
        var commands=Commands("foreach n node\necho $n\nend");
        commands[0]=commands[0] with{Foreach=new(name,""){LiteralItems=["node"]}};
        Assert.Equal("unsupported_reporting_loop_shape",Assert.Throws<InvalidDataException>(()=>
            ControlVectorExecution.ExecuteComplex(commands,new Dictionary<string,Complex[]>())).Message);
    }

    [Fact]
    public void Mixed_typed_sources_refuse_instead_of_discarding_one_source()
    {
        var commands=Commands("foreach n node\necho $n\nend");
        commands[0]=commands[0] with{Foreach=new("n","numbers"){LiteralItems=["node"]}};
        Assert.Equal("control_loop_items",Assert.Throws<InvalidDataException>(()=>
            ControlVectorExecution.ExecuteComplex(commands,new Dictionary<string,Complex[]>())).Message);
    }

    [Theory]
    [InlineData(null)]
    [InlineData("")]
    [InlineData("../outside")]
    [InlineData("node;quit")]
    public void Malformed_typed_items_are_domain_failures_before_iteration(string? item)
    {
        var commands=Commands("foreach n node\necho $n\nend");
        commands[0]=commands[0] with{Foreach=new("n",""){LiteralItems=["good",item!]}};
        Assert.Equal("control_loop_items",Assert.Throws<InvalidDataException>(()=>
            ControlVectorExecution.ExecuteComplex(commands,new Dictionary<string,Complex[]>())).Message);
    }

    [Fact]
    public void Comparison_cannot_shadow_the_active_iterator_between_iterations()
    {
        var commands=Commands("setplot new\nforeach __item first second\necho $__item\nstrcmp __item $curplot $curplot\nend");
        Assert.Equal("control_loop_variable_assignment",Assert.Throws<InvalidDataException>(()=>
            ControlVectorExecution.ExecuteComplex(commands,new Dictionary<string,Complex[]>())).Message);
    }

    [Theory]
    [InlineData("strcmp __probe $curplot $curplot\nforeach n node\nset __probe=\"p{$n}\"\nend")]
    [InlineData("foreach n node\nset __probe=\"p{$n}\"\nstrcmp __probe $curplot $curplot\nend")]
    public void String_and_numeric_command_variables_cannot_silently_shadow_each_other(string body)
    {
        Assert.Equal("control_variable_type_conflict",Assert.Throws<InvalidDataException>(()=>
            ControlVectorExecution.ExecuteComplex(Commands("setplot new\n"+body),new Dictionary<string,Complex[]>())).Message);
    }
}
