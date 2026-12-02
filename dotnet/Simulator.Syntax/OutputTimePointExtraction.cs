using System.Collections.Immutable;
using Antlr4.Runtime;
using Simulator.Syntax.Generated;
namespace Simulator.Syntax;

// Consume only complete generated parameters. A comma list is not another
// text parser, and an unknown companion must keep the whole card unhandled.
internal static class OutputTimePointExtraction
{
    internal static ImmutableArray<SourceSyntax> Extract(SpiceParser.ParameterContext[] parameters,Func<ParserRuleContext,SourceSyntax> capture)
    {
        if(parameters.Length<2||(parameters.Length-2)%2!=0||
           parameters[0].value()?.identifier()?.GetText().Equals("output",StringComparison.OrdinalIgnoreCase)!=true||
           parameters[1].assignment()?.referenceName()?.GetText().Equals("outputtimepoints",StringComparison.OrdinalIgnoreCase)!=true||
           parameters[1].assignment()?.value() is not {} first)return [];
        var points=ImmutableArray.CreateBuilder<SourceSyntax>();points.Add(capture(first));
        for(var index=2;index<parameters.Length;index+=2)
        {
            if(parameters[index].COMMA()==null||parameters[index+1].value() is not {} value)return [];
            points.Add(capture(value));
        }
        return points.ToImmutable();
    }
}
