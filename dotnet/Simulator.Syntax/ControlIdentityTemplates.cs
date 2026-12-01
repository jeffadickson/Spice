using System.Collections.Immutable;
using System.Text;
using Antlr4.Runtime;
using Antlr4.Runtime.Misc;
using Simulator.Syntax.Generated;
namespace Simulator.Syntax;

// ANTLR owns tokenization/structure. These checks enforce data budgets and bind
// typed variable fragments; no resulting text is interpreted as a command.
internal static class ControlIdentityTemplates
{
    internal static bool TryParse(string quoted,out ImmutableArray<ControlIdentityFragment> fragments)
    {
        fragments=[];
        if(quoted.Length is <3 or >130||quoted[0]!='"'||quoted[^1]!='"')return false;
        var parser=Parser(quoted[1..^1]);
        try
        {
            var tree=parser.template();var parts=tree.part();
            if(parts.Length>64)return false;
            fragments=parts.Select(p=>p.Start.Type switch
            {
                ControlIdentityLexer.VARIABLE=>new ControlIdentityFragment(true,p.GetText()[1..]),
                ControlIdentityLexer.BRACED_VARIABLE=>new ControlIdentityFragment(true,p.GetText()[2..^1]),
                _=>new ControlIdentityFragment(false,p.GetText())
            }).ToImmutableArray();
            return true;
        }
        catch(ParseCanceledException){return false;}
    }

    internal static bool IsIdentity(string value)
    {
        if(value.Length is <1 or >128)return false;
        try{Parser(value).identity();return true;}catch(ParseCanceledException){return false;}
    }

    internal static string Expand(ImmutableArray<ControlIdentityFragment> fragments,Func<string,string> variable)
    {
        if(fragments.IsDefaultOrEmpty||fragments.Length>64)throw new InvalidDataException("control_identity_template_budget");
        var text=new StringBuilder();
        foreach(var fragment in fragments)
        {
            if(fragment is null||fragment.Value is null)throw new InvalidDataException("invalid_control_identity_template");
            if(fragment.IsVariable&&!ControlReportingVariables.Simple(fragment.Value))throw new InvalidDataException("invalid_control_identity_template");
            text.Append(fragment.IsVariable?variable(fragment.Value):fragment.Value);
            if(text.Length>128)throw new InvalidDataException("control_identity_template_budget");
        }
        var identity=text.ToString();
        if(!IsIdentity(identity))throw new InvalidDataException("invalid_control_vector_identity");
        return identity;
    }

    private static ControlIdentityParser Parser(string value)
    {
        var lexer=new ControlIdentityLexer(new AntlrInputStream(value));lexer.RemoveErrorListeners();
        var parser=new ControlIdentityParser(new CommonTokenStream(lexer)){ErrorHandler=new BailErrorStrategy()};
        parser.RemoveErrorListeners();return parser;
    }
}
