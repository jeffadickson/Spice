using System.Diagnostics.CodeAnalysis;
using Antlr4.Runtime;
namespace Simulator.Syntax;
/// <summary>Checks generated AST coverage without trimming away physical source offsets.</summary>
internal static class GeneratedExpressionCoverage
{
    internal static bool CoversBody([NotNullWhen(true)] ParserRuleContext? expression,string body,int prefixLength)
    {
        if(expression is null||expression.Start is null||expression.Stop is null)return false;
        // Leave the wrapper/body unchanged so consumers can map token offsets
        // back to the original deck. Only unconsumed surrounding whitespace is legal.
        var leading=body.Length-body.AsSpan().TrimStart().Length;
        var end=body.AsSpan().TrimEnd().Length;
        return expression.Start.StartIndex==prefixLength+leading&&
            expression.Stop.StopIndex==prefixLength+end-1;
    }
}
