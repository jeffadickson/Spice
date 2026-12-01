using System.Numerics;
using FsCheck.Xunit;
using Simulator.Syntax;
using Xunit;

namespace Simulator.Syntax.Tests;

public sealed class ControlBookmarkTests
{
    private static ControlCommandSyntax[] Commands(string body)=>DeckParser.Parse(
        "bookmarks\n.control\n"+body+"\n.endc\n.end\n",collectDeclarations:true)
        .Declarations!.ControlBlocks.Single().Commands.ToArray();

    [Fact]
    public void Bookmark_survives_plot_change_and_comparison_drives_the_original_branch()
    {
        var program=Commands("setplot new\nset gold = $curplot\nsetplot new\nstrcmp __flag $curplot $gold\nif $__flag = 0\nquit 1\nend\nsetplot $gold\nstrcmp __flag $curplot $gold\nif $__flag != 0\nquit 1\nend\necho $gold\nquit 0");
        Assert.All(program,c=>Assert.Null(c.Diagnostic));
        var report=ControlVectorExecution.ExecuteComplex(program,new Dictionary<string,Complex[]>());
        Assert.Empty(report.Diagnostics);
        Assert.Equal(0,report.ExitCode);
        Assert.Equal(new[]{"unknown1"},report.Output);
    }

    [Theory]
    [InlineData("set gmin = $curplot")]
    [InlineData("set curplot = $curplot")]
    [InlineData("strcmp gmin $curplot $curplot")]
    [InlineData("set gold = $&curplot")]
    [InlineData("set gold = $curplot ; quit 0")]
    public void Unsupported_global_targets_and_injection_are_not_reporting_assignments(string body)
    {
        var command=Assert.Single(Commands(body));
        Assert.NotEqual("plot_bookmark",command.Kind);
        Assert.NotEqual("string_compare",command.Kind);
    }

    [Fact]
    public void Inactive_bookmark_does_not_resolve_missing_variable()
    {
        var report=ControlVectorExecution.ExecuteComplex(Commands(
            "setplot new\nif 0\nset gold = $missing\nend\necho $curplot"),new Dictionary<string,Complex[]>());
        Assert.Empty(report.Diagnostics);
        Assert.Equal("unknown1",Assert.Single(report.Output));
    }

    [Fact]
    public void Negative_ordering_is_a_signed_numeric_atom_in_conditions()
    {
        var commands=Commands("setplot new\nset gold = $curplot\nop\nstrcmp __flag $curplot $gold\nif $__flag >= 0\nquit 1\nend\nif $__flag ^ 2 ne 1\nquit 1\nend\nquit 0");
        var op=commands.Single(c=>c.Kind=="analysis").Range.Start;
        var report=ControlVectorExecution.ExecutePlots(commands,new Dictionary<int,IReadOnlyDictionary<string,Complex[]>>
            {[op]=new Dictionary<string,Complex[]>()});
        Assert.Empty(report.Diagnostics);Assert.Equal(0,report.ExitCode);
    }

    [Property(MaxTest=32,Replay="403,20261201")]
    public void Copied_plot_identity_is_stable_across_later_plot_creation(byte count)
    {
        var later=count%12+1;
        var commands=Commands("setplot new\nset gold = $curplot\n"+
            string.Concat(Enumerable.Repeat("setplot new\n",later))+"setplot $gold\nstrcmp __same $curplot $gold\nif $__same\nquit 1\nend\necho $gold\nquit 0");
        var report=ControlVectorExecution.ExecuteComplex(commands,new Dictionary<string,Complex[]>());
        Assert.Empty(report.Diagnostics);Assert.Equal(0,report.ExitCode);
        Assert.Equal("unknown1",Assert.Single(report.Output));
    }

    [Theory]
    [InlineData(64,false)]
    [InlineData(65,true)]
    public void Reporting_variable_budget_has_an_isolated_representable_boundary(int count,bool refuse)
    {
        var commands=Commands("setplot new\n"+string.Concat(Enumerable.Range(0,count).Select(i=>$"set local_{i} = $curplot\n")));
        if(refuse)Assert.Equal("control_variable_budget",Assert.Throws<InvalidDataException>(()=>
            ControlVectorExecution.ExecuteComplex(commands,new Dictionary<string,Complex[]>())).Message);
        else Assert.Empty(ControlVectorExecution.ExecuteComplex(commands,new Dictionary<string,Complex[]>()).Diagnostics);
    }

    [Theory]
    [InlineData(64,false)]
    [InlineData(65,true)]
    public void Typed_bookmark_name_length_keeps_both_boundary_sides(int length,bool refuse)
    {
        var copy=Commands("set gold = $curplot").Single() with
            {Bookmark=new("local_"+new string('x',length-6),"curplot")};
        if(refuse)Assert.Equal("invalid_control_bookmark",Assert.Throws<InvalidDataException>(()=>
            ControlVectorExecution.ExecuteComplex([copy],new Dictionary<string,Complex[]>())).Message);
        else Assert.Empty(ControlVectorExecution.ExecuteComplex([copy],new Dictionary<string,Complex[]>()).Diagnostics);
    }

    [Theory]
    [InlineData("")]
    [InlineData("1")]
    public void Forged_source_names_fail_validation_before_lookup(string source)
    {
        var copy=Commands("set gold = $curplot").Single() with {Bookmark=new("gold",source)};
        Assert.Equal("invalid_control_bookmark",Assert.Throws<InvalidDataException>(()=>
            ControlVectorExecution.ExecuteComplex([copy],new Dictionary<string,Complex[]>())).Message);
    }

    [Fact]
    public void Comparison_target_requires_a_name_after_the_private_prefix()
    {
        var compare=Commands("strcmp __flag $curplot $curplot").Single() with
            {StringComparison=new("__","curplot","curplot")};
        Assert.Equal("invalid_control_string_comparison",Assert.Throws<InvalidDataException>(()=>
            ControlVectorExecution.ExecuteComplex([compare],new Dictionary<string,Complex[]>())).Message);
    }
}
