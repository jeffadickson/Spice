using Xunit;
namespace Simulator.Syntax.Tests;
/// <summary>Surrounding whitespace is not an unconsumed expression tail; physical probe positions must survive.</summary>
public sealed class ExpressionWhitespaceTests
{
    private static (string Text,DeclarationCatalog Catalog,ParameterEvaluation Environment,SourceSyntax Expression) Context(string expression)
    {
        var text=$"Whitespace\n.param gain=2\nBcopy out 0 V='{expression}'\n.end\n";
        var catalog=DeckParser.Parse(text,collectDeclarations:true).Declarations!;
        return(text,catalog,ParameterEvaluator.Evaluate(catalog),Assert.Single(catalog.BehavioralSources).Expression!);
    }
    [Theory]
    [InlineData(" 2*v(probe)+1 ")][InlineData("\t2*v(probe)+1\t")]
    public void Affine_voltage_uses_whole_semantic_body_and_original_probe_range(string expression)
    {
        var c=Context(expression);var result=AffineVoltageExpressionEvaluator.Evaluate(c.Catalog,c.Environment,c.Expression);
        Assert.Empty(result.Diagnostics);Assert.NotNull(result.Form);Assert.Equal(1,result.Form.Offset);
        var term=Assert.Single(result.Form.Terms);Assert.Equal(2,term.Coefficient);Assert.Equal(c.Text.IndexOf("probe",StringComparison.Ordinal),term.Node.Range.Start);Assert.Equal("probe",c.Text.Substring(term.Node.Range.Start,term.Node.Range.Length));
    }
    [Fact]
    public void Current_reference_range_survives_padding()
    {
        var c=Context(" \t3*i(Vsense) + 1  ");var result=AffineVoltageExpressionEvaluator.EvaluateBranchCurrents(c.Catalog,c.Environment,c.Expression);
        Assert.Empty(result.Diagnostics);var term=Assert.Single(result.Form!.Terms);Assert.Equal(c.Text.IndexOf("Vsense",StringComparison.Ordinal),term.Branch.Range.Start);
    }
    [Fact]
    public void Bilinear_probe_ranges_survive_padding()
    {
        var c=Context(" \tv(left)*v(right)  ");var result=BilinearVoltageExpressionEvaluator.Evaluate(c.Catalog,c.Environment,c.Expression);
        Assert.Empty(result.Diagnostics);var product=Assert.Single(result.Form!.Products);
        Assert.Equal(c.Text.IndexOf("left",StringComparison.Ordinal),Assert.Single(product.Left.Terms).Node.Range.Start);
        Assert.Equal(c.Text.IndexOf("right",StringComparison.Ordinal),Assert.Single(product.Right.Terms).Node.Range.Start);
    }
    [Theory]
    [InlineData(" 1} .param hidden={2 ")][InlineData(" 1 2 ")][InlineData("  ")]
    public void Whitespace_admission_does_not_accept_unconsumed_tokens(string expression)
    {
        var c=Context("1");var bad=new SourceSyntax(expression,c.Expression.Range);Assert.Null(AffineVoltageExpressionEvaluator.Evaluate(c.Catalog,c.Environment,bad).Form);
        Assert.Null(BilinearVoltageExpressionEvaluator.Evaluate(c.Catalog,c.Environment,bad).Form);
    }
    [Theory]
    [InlineData(" (1?2:3)+100 ",102)]
    [InlineData(" (1>2?2*4:1+2*3)+100 ",107)]
    public void Constant_conditionals_reuse_the_parameter_evaluator(string expression,double expected)
    {
        var c=Context(expression);var result=AffineVoltageExpressionEvaluator.Evaluate(c.Catalog,c.Environment,c.Expression);
        Assert.Empty(result.Diagnostics);Assert.Equal(expected,result.Form!.Offset);Assert.Empty(result.Form.Terms);
    }}
