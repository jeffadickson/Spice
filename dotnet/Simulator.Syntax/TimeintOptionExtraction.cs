using System.Collections.Immutable;
using Antlr4.Runtime;
using Simulator.Syntax.Generated;
namespace Simulator.Syntax;

// One pass over generated parameter contexts. This is not a second text lexer.
// An unknown or malformed companion leaves the entire option card unhandled.
internal static class TimeintOptionExtraction
{
    internal sealed record Profile(ImmutableArray<SpiceParser.AssignmentContext> Options,
        ImmutableArray<SourceSyntax> Breakpoints);

    internal static Profile? Extract(SpiceParser.ParameterContext[] parameters,
        Func<ParserRuleContext, SourceSyntax> capture)
    {
        if (parameters.Length < 2 || parameters[0].value()?.identifier()?.GetText()
            .Equals("timeint", StringComparison.OrdinalIgnoreCase) != true) return null;
        var options = ImmutableArray.CreateBuilder<SpiceParser.AssignmentContext>();
        var points = ImmutableArray.CreateBuilder<SourceSyntax>();
        for (var index = 1; index < parameters.Length; index++)
        {
            if (parameters[index].assignment() is not {} assignment) return null;
            var name = assignment.referenceName()?.GetText().ToLowerInvariant();
            if (name is not ("abstol" or "reltol" or "delmax" or "conststep" or "method"
                or "erroption" or "breakpoints")) return null;
            options.Add(assignment);
            if (name != "breakpoints") continue;
            if (points.Count != 0) return null;
            points.Add(capture((ParserRuleContext)assignment.GetChild(2)));
            while (index + 1 < parameters.Length && parameters[index + 1].COMMA() != null)
            {
                index += 2;
                if (index >= parameters.Length || parameters[index].assignment() != null
                    || parameters[index].COMMA() != null || parameters[index].ChildCount != 1
                    || parameters[index].GetChild(0) is not ParserRuleContext value) return null;
                points.Add(capture(value));
            }
        }
        return new(options.ToImmutable(), points.ToImmutable());
    }
}