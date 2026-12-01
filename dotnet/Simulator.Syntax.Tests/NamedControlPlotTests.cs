using System.Numerics;
using FsCheck.Xunit;
using Simulator.Syntax;
using Xunit;

namespace Simulator.Syntax.Tests;

public sealed class NamedControlPlotTests
{
    private static ControlCommandSyntax[] Commands(string text) =>
        DeckParser.Parse("plots\nV1 out 0 1\n.control\n"+text+"\n.endc\n.end\n",collectDeclarations:true)
            .Declarations!.ControlBlocks.Single().Commands.ToArray();

    [Fact]
    public void Creates_a_user_plot_and_resolves_its_saved_vector_after_analysis()
    {
        var commands=Commands("setplot new\nlet golden = 42\nop\nprint unknown1.golden\necho $curplot");
        Assert.All(commands,c=>Assert.Null(c.Diagnostic));
        var at=commands.Single(c=>c.Kind=="analysis").Range.Start;
        var report=ControlVectorExecution.ExecutePlots(commands,new Dictionary<int,IReadOnlyDictionary<string,Complex[]>>
            {[at]=new Dictionary<string,Complex[]> {["v(out)"]=[Complex.One]}});
        Assert.Equal(new[]{"unknown1.golden = 42","op1"},report.Output);
        Assert.DoesNotContain("golden",report.Locals.Keys);
    }

    [Property(MaxTest=32,Replay="401,20261201")]
    public void Selecting_an_earlier_plot_restores_its_inputs_and_locals(int first,int second)
    {
        var a=first%1000;var b=second%1000;
        var commands=Commands("op\nlet saved = v(out)\nop\nlet saved = v(out)\nsetplot op1\nprint saved\necho $curplot");
        var analyses=commands.Where(c=>c.Kind=="analysis").ToArray();
        var original=new Complex[]{a};
        var report=ControlVectorExecution.ExecutePlots(commands,new Dictionary<int,IReadOnlyDictionary<string,Complex[]>>
        {
            [analyses[0].Range.Start]=new Dictionary<string,Complex[]> {["v(out)"]=original},
            [analyses[1].Range.Start]=new Dictionary<string,Complex[]> {["v(out)"]=[new Complex(b,0)]}
        });
        Assert.Equal(new[]{"saved = "+a.ToString(System.Globalization.CultureInfo.InvariantCulture),"op1"},report.Output);
        Assert.Equal(new Complex(a,0),original[0]);
        original[0]=99999;
        Assert.Equal(a,report.Locals["saved"][0].Real);
    }

    [Fact]
    public void Unknown_selection_fails_without_mutating_borrowed_inputs()
    {
        var input=new Complex[]{new(3,4)};
        var error=Assert.Throws<InvalidDataException>(()=>ControlVectorExecution.ExecuteComplex(
            Commands("setplot missing"),new Dictionary<string,Complex[]> {["observed"]=input}));
        Assert.Equal("unknown_control_plot:missing",error.Message);
        Assert.Equal(new Complex(3,4),input[0]);
    }

    [Fact]
    public void Complex_saved_vectors_are_plot_local_and_case_insensitive()
    {
        var commands=Commands("ac lin 1 1 1\nlet saved = v(out)\nac lin 1 2 2\nlet saved = v(out)\nsetplot AC1\necho $curplot");
        var analyses=commands.Where(c=>c.Kind=="analysis").ToArray();
        var report=ControlVectorExecution.ExecutePlots(commands,new Dictionary<int,IReadOnlyDictionary<string,Complex[]>>
        {
            [analyses[0].Range.Start]=new Dictionary<string,Complex[]> {["v(out)"]=[new(3,4)]},
            [analyses[1].Range.Start]=new Dictionary<string,Complex[]> {["v(out)"]=[new(-7,9)]}
        });
        Assert.Equal("ac1",Assert.Single(report.Output));
        Assert.Equal(new ControlComplexValue(3,4),Assert.Single(report.Locals["saved"]));
    }

    [Fact]
    public void Both_qualified_physical_probe_spellings_read_the_saved_plot()
    {
        var commands=Commands("op\nop\nsetplot op2\nlet a=op1.v(out)\nlet b=v(op1.out)\nlet c=op1.i(V1)\nlet d=i(op1.V1)");
        var analyses=commands.Where(c=>c.Kind=="analysis").ToArray();
        var report=ControlVectorExecution.ExecutePlots(commands,new Dictionary<int,IReadOnlyDictionary<string,Complex[]>>
        {
            [analyses[0].Range.Start]=new Dictionary<string,Complex[]> {["v(out)"]=[new(3,4)],["i(V1)"]=[new(-5,6)]},
            [analyses[1].Range.Start]=new Dictionary<string,Complex[]> {["v(out)"]=[new(7,8)],["i(V1)"]=[new(9,10)]}
        });
        Assert.Equal(new ControlComplexValue(3,4),Assert.Single(report.Locals["a"]));
        Assert.Equal(report.Locals["a"].ToArray(),report.Locals["b"].ToArray());
        Assert.Equal(new ControlComplexValue(-5,6),Assert.Single(report.Locals["c"]));
        Assert.Equal(report.Locals["c"].ToArray(),report.Locals["d"].ToArray());
    }

    [Theory]
    [InlineData("setplot new\nsetplot $curplot\necho $curplot","unknown1")]
    [InlineData("if 0\nsetplot missing\nend\necho $curplot","const")]
    public void Current_identity_and_inactive_selection_use_the_same_typed_runtime(string body,string identity)
    {
        var commands=Commands(body);
        Assert.All(commands,c=>Assert.Null(c.Diagnostic));
        Assert.Equal(identity,Assert.Single(ControlVectorExecution.ExecuteComplex(commands,new Dictionary<string,Complex[]>()).Output));
    }

    [Theory]
    [InlineData("setplot $missing","unknown_control_variable:missing")]
    [InlineData("setplot new\nprint unknown1.missing","unknown_control_vector:unknown1.missing")]
    public void Missing_plot_variables_and_vectors_are_not_zero(string body,string error)
        =>Assert.Equal(error,Assert.Throws<InvalidDataException>(()=>ControlVectorExecution.ExecuteComplex(
            Commands(body),new Dictionary<string,Complex[]>())).Message);

    [Theory]
    [InlineData(false)]
    [InlineData(true)]
    public void Aggregate_cell_budget_counts_the_saved_constant_plot(bool addOneCell)
    {
        var inputs=Enumerable.Range(0,256).ToDictionary(i=>"observed"+i,_=>new Complex[4096]);
        var commands=Commands("setplot new"+(addOneCell?"\nlet extra = 1":""));
        if(addOneCell)Assert.Equal("control_plot_budget",Assert.Throws<InvalidDataException>(()=>
            ControlVectorExecution.ExecuteComplex(commands,inputs)).Message);
        else Assert.Empty(ControlVectorExecution.ExecuteComplex(commands,inputs).Output);
    }

    [Fact]
    public void Analysis_scoped_scalars_do_not_leak_to_the_next_named_plot()
    {
        var commands=Commands("op\nlet private_value = 1\nop\nsetplot op2\nprint private_value");
        var plots=commands.Where(c=>c.Kind=="analysis").ToDictionary(c=>c.Range.Start,
            _=>(IReadOnlyDictionary<string,Complex[]>)new Dictionary<string,Complex[]>());
        Assert.Equal("unknown_control_vector:private_value",Assert.Throws<InvalidDataException>(()=>
            ControlVectorExecution.ExecutePlots(commands,plots)).Message);
    }

    [Theory]
    [InlineData("setplot op1; echo unsafe")]
    [InlineData("setplot $&name")]
    [InlineData("setplot ../outside")]
    public void Unsafe_plot_selection_does_not_become_a_typed_operation(string body)
        =>Assert.NotNull(Assert.Single(Commands(body)).Diagnostic);

    [Theory]
    [InlineData(64,"unknown_control_plot:")]
    [InlineData(65,"invalid_control_plot_selection")]
    public void Typed_selection_validates_names_even_when_bypassing_generated_extraction(int length,string error)
    {
        var name=new string('x',length);
        var command=Commands("setplot new").Single() with
        {PlotSelection=new(ControlPlotSelectionKind.Select,name)};
        var failure=Assert.Throws<InvalidDataException>(()=>ControlVectorExecution.ExecuteComplex(
            [command],new Dictionary<string,Complex[]>()));
        Assert.Equal(length==64?error+name:error,failure.Message);
    }

    [Theory]
    [InlineData(0)]
    [InlineData(1)]
    [InlineData(2)]
    [InlineData(3)]
    public void Malformed_typed_plot_operations_are_rejected(int variant)
    {
        var command=Commands("setplot new").Single() with {PlotSelection=variant switch
        {
            0=>null,
            1=>new((ControlPlotSelectionKind)99),
            2=>new(ControlPlotSelectionKind.Create,"op1"),
            _=>new(ControlPlotSelectionKind.Create,null,true)
        }};
        Assert.Equal("invalid_control_plot_selection",Assert.Throws<InvalidDataException>(()=>
            ControlVectorExecution.ExecuteComplex([command],new Dictionary<string,Complex[]>())).Message);
    }

    [Theory]
    [InlineData(127,false)]
    [InlineData(128,true)]
    public void Named_plot_count_includes_the_initial_constant_plot(int created,bool refuse)
    {
        var commands=Commands(string.Join('\n',Enumerable.Repeat("setplot new",created)));
        if(refuse)Assert.Equal("control_plot_budget",Assert.Throws<InvalidDataException>(()=>
            ControlVectorExecution.ExecuteComplex(commands,new Dictionary<string,Complex[]>())).Message);
        else Assert.Empty(ControlVectorExecution.ExecuteComplex(commands,new Dictionary<string,Complex[]>()).Output);
    }
}
