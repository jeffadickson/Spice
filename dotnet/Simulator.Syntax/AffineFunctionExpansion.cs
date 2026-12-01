using System.Globalization;
using System.Text;
using Antlr4.Runtime;
using Antlr4.Runtime.Tree;
using Simulator.Syntax.Generated;
namespace Simulator.Syntax;

/// <summary>Preparation-only macro adapter using the existing generated grammar and scalar evaluator.</summary>
internal static class AffineFunctionExpansion
{
    // Expanded text has no independent physical location. The caller maps all
    // expanded diagnostics/probes to the original call expression, never to
    // invented offsets in the synthetic wrapper or a different declaration.
    internal static (string Text,bool Expanded,string? Error) Expand(DeclarationCatalog catalog,ParameterEvaluation environment,SourceSyntax source)
    {
        if(catalog.Functions.IsEmpty)return(source.Text,false,null);
        var visited=0;var expanded=false;
        var bodies=new Dictionary<ScalarFunctionSyntax,SpiceParser.ExpressionContext>();
        try
        {
            var result=Render(Parse(source.Text),environment.ScopeId,new(StringComparer.OrdinalIgnoreCase),0,0);
            if(result.Text.Length>4096)throw new ExpansionFailure("expression_budget");
            return(expanded?result.Text:source.Text,expanded,null);
        }
        catch(ExpansionFailure e){return(source.Text,false,e.Message);}

        SpiceParser.ExpressionContext Parse(string value)
        {
            value=value.Trim();
            if(value.Length>=2&&((value[0]=='\''&&value[^1]=='\'')||(value[0]=='{'&&value[^1]=='}')))value=value[1..^1].Trim();
            if(value.Length>4096)throw new ExpansionFailure("expression_budget");
            const string prefix="Macro expression\n.param __macro={";
            var text=prefix+value+"}\n.end\n";
            if(DeckParser.Parse(text).Status!="accepted_structure")throw new ExpansionFailure("unsupported_behavior_expression");
            var lexer=new SpiceLexer(new AntlrInputStream(text));lexer.RemoveErrorListeners();
            var parser=new SpiceParser(new CommonTokenStream(lexer));parser.RemoveErrorListeners();
            var deck=parser.deck();
            if(deck.statement().Length!=2||deck.statement(0).paramCard()?.assignment().Length!=1)throw new ExpansionFailure("unsupported_behavior_expression");
            var node=deck.statement(0).paramCard().assignment(0).value()?.expression();
            if(node==null||node.Start.StartIndex!=prefix.Length||node.Stop.StopIndex!=prefix.Length+value.Length-1)throw new ExpansionFailure("unsupported_behavior_expression");
            return node;
        }

        (string Text,bool Probe) Render(IParseTree node,int scope,Dictionary<string,double> bindings,int calls,int depth)
        {
            if(++visited>8192||depth>64)throw new ExpansionFailure("expression_budget");
            if(node is SpiceParser.VoltageReferenceContext)return(node.GetText(),true);
            if(node is SpiceParser.ExpressionContext expression)
            {
                // Probe arguments inhabit the physical node/branch namespace,
                // not the macro's scalar namespace. Do not substitute formals.
                if(expression.identifier()?.GetText().Equals("i",StringComparison.OrdinalIgnoreCase)==true&&expression.LPAREN()!=null)return(expression.GetText(),true);
                if(expression.ChildCount==1&&expression.identifier() is {} identifier&&bindings.TryGetValue(identifier.GetText(),out var bound))return(Literal(bound),false);
                // Do not eagerly visit inactive scalar branches. First inspect
                // the entire transitive macro syntax for probes; only genuinely
                // scalar subtrees may use the existing short-circuit evaluator.
                if((calls>0||expression.identifier()!=null&&expression.LPAREN()!=null)&&!HasRuntime(expression,scope,new(),bindings.Keys.ToHashSet(StringComparer.OrdinalIgnoreCase),0))
                {
                    var scalar=ParameterEvaluator.EvaluateMacroScalar(catalog,environment,new(expression.GetText(),source.Range),scope,bindings,behavioral:true);
                    if(scalar.Value is not {} value)throw new ExpansionFailure(scalar.Diagnostics[0].Code);
                    expanded=true;return(Literal(value),false);
                }
                if(expression.identifier() is {} name&&expression.LPAREN()!=null)
                {
                    ScalarFunctionSyntax? function=null;
                    for(int? visible=scope;visible!=null;visible=catalog.Scopes[visible.Value].ParentId)
                    {
                        var matches=catalog.Functions.Where(f=>f.ScopeId==visible&&f.Name.Equals(name.GetText(),StringComparison.OrdinalIgnoreCase)).ToArray();
                        if(matches.Length==0)continue;
                        if(matches.Length!=1)throw new ExpansionFailure("ambiguous_function");
                        function=matches[0];break;
                    }
                    if(function!=null)
                    {
                        if(calls>=32)throw new ExpansionFailure("function_depth");
                        var args=expression.expression();
                        if(args.Length!=function.Arguments.Length||function.Arguments.Distinct(StringComparer.OrdinalIgnoreCase).Count()!=args.Length)throw new ExpansionFailure("invalid_function_arguments");
                        var callee=new Dictionary<string,double>(bindings,StringComparer.OrdinalIgnoreCase);
                        for(var i=0;i<args.Length;i++)
                        {
                            var actual=Render(args[i],scope,bindings,calls,depth+1);
                            // Preserve dispatch to the already qualified
                            // single-control nonlinear compiler. This affine
                            // adapter does not claim runtime argument support.
                            if(actual.Probe)throw new ExpansionFailure("non_affine_behavior");
                            callee[function.Arguments[i]]=Scalar(actual.Text,scope,bindings);
                        }
                        expanded=true;
                        var body=Render(Body(function),function.ScopeId,callee,calls+1,depth+1);
                        // Scalar conditionals remain the scalar evaluator's
                        // responsibility. Runtime branches are left visible to
                        // the affine evaluator's structural refusal checks.
                        return body.Probe?("("+body.Text+")",true):(Literal(Scalar(body.Text,function.ScopeId,callee)),false);
                    }
                }
            }
            if(node.ChildCount==0)return(node.GetText(),false);
            var text=new StringBuilder();var probe=false;
            for(var i=0;i<node.ChildCount;i++)
            {
                var child=Render(node.GetChild(i),scope,bindings,calls,depth+1);text.Append(child.Text);probe|=child.Probe;
                if(text.Length>4096)throw new ExpansionFailure("expression_budget");
            }
            return(text.ToString(),probe);
        }
        SpiceParser.ExpressionContext Body(ScalarFunctionSyntax function)
        {
            if(!bodies.TryGetValue(function,out var body))bodies[function]=body=Parse(function.Body.Text);
            return body;
        }
        bool HasRuntime(IParseTree node,int scope,HashSet<ScalarFunctionSyntax> active,HashSet<string> formals,int depth)
        {
            if(++visited>8192||depth>64)throw new ExpansionFailure("expression_budget");
            if(node is SpiceParser.VoltageReferenceContext)return true;
            if(node is SpiceParser.ExpressionContext e&&e.identifier() is {} id)
            {
                if(!formals.Contains(id.GetText())&&id.GetText().ToLowerInvariant() is "time" or "temper" or "hertz")return true;
                if(e.LPAREN()!=null)
                {
                    if(id.GetText().Equals("i",StringComparison.OrdinalIgnoreCase))return true;
                    for(int? visible=scope;visible!=null;visible=catalog.Scopes[visible.Value].ParentId)
                    {
                        var matches=catalog.Functions.Where(f=>f.ScopeId==visible&&f.Name.Equals(id.GetText(),StringComparison.OrdinalIgnoreCase)).ToArray();
                        if(matches.Length==0)continue;
                        if(matches.Length!=1)throw new ExpansionFailure("ambiguous_function");
                        var f=matches[0];
                        if(active.Add(f))
                        {
                            var calleeFormals=new HashSet<string>(formals,StringComparer.OrdinalIgnoreCase);calleeFormals.UnionWith(f.Arguments);
                            try{if(HasRuntime(Body(f),f.ScopeId,active,calleeFormals,depth+1))return true;}
                            finally{active.Remove(f);}
                        }
                        break;
                    }
                }
            }
            for(var i=0;i<node.ChildCount;i++)if(HasRuntime(node.GetChild(i),scope,active,formals,depth+1))return true;
            return false;
        }
        double Scalar(string text,int scope,IReadOnlyDictionary<string,double> bindings)
        {
            var result=ParameterEvaluator.EvaluateMacroScalar(catalog,environment,new(text,source.Range),scope,bindings,behavioral:true);
            return result.Value??throw new ExpansionFailure(result.Diagnostics[0].Code);
        }
    }
    private static string Literal(double value)=>"("+value.ToString("R",CultureInfo.InvariantCulture)+")";
    private sealed class ExpansionFailure(string code):Exception(code);
}
