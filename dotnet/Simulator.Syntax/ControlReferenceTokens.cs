using Antlr4.Runtime;
using Simulator.Syntax.Generated;
namespace Simulator.Syntax;

// BODY names may contain arithmetic signs. Relex only composite variable tokens
// with the existing generated arithmetic mode, preserving physical source offsets.
internal static class ControlReferenceTokens
{
    internal static IEnumerable<IToken> Expand(IEnumerable<IToken> tokens)
    {
        foreach(var token in tokens)
        {
            if(token.Type!=SpiceLexer.CONTROL_VARIABLE||ControlReportingVariables.Reference(token.Text)||token.Text.StartsWith("$&",StringComparison.Ordinal))
            {yield return token;continue;}
            var lexer=new SpiceLexer(new AntlrInputStream(token.Text)){ControlSemantic=true};lexer.Mode(SpiceLexer.EXPRESSION);lexer.RemoveErrorListeners();
            var stream=new CommonTokenStream(lexer);stream.Fill();
            var parts=stream.GetTokens().Where(t=>t.Channel==TokenConstants.DefaultChannel&&t.Type!=TokenConstants.EOF).ToArray();
            if(parts.Length is <3 or >64||!parts.Any(t=>t.Type==SpiceLexer.CONTROL_VARIABLE)||parts.Any(t=>t.Type switch
            {
                SpiceLexer.CONTROL_VARIABLE=>!ControlReportingVariables.Reference(t.Text),
                SpiceLexer.PLUS or SpiceLexer.MINUS or SpiceLexer.NUMBER=>false,
                SpiceLexer.WORD=>!ControlIdentityTemplates.IsIdentity(t.Text),
                _=>true
            })) {yield return token;continue;}
            foreach(var part in parts)yield return new CommonToken(part.Type,part.Text)
                {StartIndex=token.StartIndex+part.StartIndex,StopIndex=token.StartIndex+part.StopIndex};
        }
    }
}
