using System.Collections.Immutable;
using Antlr4.Runtime;
using Antlr4.Runtime.Tree;
using Simulator.Syntax.Generated;
namespace Simulator.Syntax;

/// <summary>Signed current-law coefficient in farads multiplying d(Control volts)/dt.</summary>
public sealed record VoltageDerivativeForm(AffineVoltageForm Control,double Farads);
/// <summary>Generated-tree derivative recognition, kept separate from stateless affine semantics.</summary>
public sealed record VoltageDerivativeEvaluation(VoltageDerivativeForm? Form,bool ContainsDerivative,ImmutableArray<ParameterDiagnostic> Diagnostics);
/// <summary>Recognizes a scaled single DDT of an affine voltage using existing generated syntax and lexical binding.</summary>
public static class VoltageDerivativeExpressionEvaluator
{
    /// <summary>Admits signed nonzero constant products/divisors around one derivative; nested, nonlinear and mixed laws refuse.</summary>
    public static VoltageDerivativeEvaluation Evaluate(DeclarationCatalog catalog,ParameterEvaluation environment,SourceSyntax source)
    {
        ArgumentNullException.ThrowIfNull(catalog);ArgumentNullException.ThrowIfNull(environment);ArgumentNullException.ThrowIfNull(source);
        VoltageDerivativeEvaluation Fail(string code,bool found=true)=>new(null,found,[new(code,"",source.Range)]);
        if(source.Text.Length>4096)return Fail("expression_budget");
        var expansion=AffineFunctionExpansion.Expand(catalog,environment,source);
        if(expansion.Error is {} error)return Fail(error,false);
        const string prefix="Derivative expression\n.param __derivative={";
        var body=expansion.Text;var text=prefix+body+"}\n.end\n";
        if(DeckParser.Parse(text).Status!="accepted_structure")return Fail("unsupported_voltage_derivative",false);
        var lexer=new SpiceLexer(new AntlrInputStream(text));lexer.RemoveErrorListeners();
        var parser=new SpiceParser(new CommonTokenStream(lexer));parser.RemoveErrorListeners();var deck=parser.deck();
        var root=deck.statement(0).paramCard()?.assignment().SingleOrDefault()?.value()?.expression();
        if(!GeneratedExpressionCoverage.CoversBody(root,body,prefix.Length))return Fail("unsupported_voltage_derivative",false);
        var calls=new List<SpiceParser.ExpressionContext>();var pending=new Stack<IParseTree>();pending.Push(root!);var visited=0;
        while(pending.TryPop(out var node))
        {
            if(++visited>1024)return Fail("expression_budget");
            if(node is SpiceParser.ExpressionContext expression&&expression.identifier()?.GetText().Equals("ddt",StringComparison.OrdinalIgnoreCase)==true&&expression.LPAREN()!=null)calls.Add(expression);
            for(var i=0;i<node.ChildCount;i++)pending.Push(node.GetChild(i));
        }
        if(calls.Count==0)return new(null,false,[]);
        if(calls.Count!=1||calls[0].expression().Length!=1)return Fail("unsupported_voltage_derivative");
        var call=calls[0];var inner=AffineVoltageExpressionEvaluator.Evaluate(catalog,environment,Capture(call.expression(0)));
        if(inner.Form is not {Terms.IsEmpty:false} form)return Fail("unsupported_voltage_derivative_argument");
        var steps=0;
        try
        {
            var scale=Coefficient(root!,0);
            if(!double.IsFinite(scale)||scale==0)return Fail("invalid_voltage_derivative_coefficient");
            return new(new(form,scale),true,[]);
        }
        catch(InvalidDataException failure){return Fail(failure.Message);}

        bool Contains(SpiceParser.ExpressionContext node)=>node.Start.StartIndex<=call.Start.StartIndex&&node.Stop.StopIndex>=call.Stop.StopIndex;
        double Scalar(SpiceParser.ExpressionContext node)
        {
            var result=ParameterEvaluator.EvaluateBehavioralValue(catalog,environment,Capture(node));
            return result.Value??throw new InvalidDataException("unsupported_voltage_derivative_coefficient");
        }
        double Coefficient(SpiceParser.ExpressionContext node,int depth)
        {
            if(++steps>1024||depth>64)throw new InvalidDataException("expression_budget");
            if(ReferenceEquals(node,call))return 1;
            var children=node.expression();
            if(children.Length==1&&node.ChildCount==3&&node.GetChild(0).GetText() is "(" or "{")return Coefficient(children[0],depth+1);
            if(children.Length==1&&node.ChildCount==2)return node.GetChild(0).GetText() switch{"+"=>Coefficient(children[0],depth+1),"-"=>-Coefficient(children[0],depth+1),_=>throw new InvalidDataException("unsupported_voltage_derivative")};
            if(children.Length==2&&node.ChildCount==3)
            {
                var left=Contains(children[0]);var right=Contains(children[1]);var op=node.GetChild(1).GetText();
                if(op=="*"&&left&&!right)return Coefficient(children[0],depth+1)*Scalar(children[1]);
                if(op=="*"&&right&&!left)return Scalar(children[0])*Coefficient(children[1],depth+1);
                if(op=="/"&&left&&!right){var divisor=Scalar(children[1]);if(divisor!=0)return Coefficient(children[0],depth+1)/divisor;}
            }
            throw new InvalidDataException("unsupported_voltage_derivative");
        }
        SourceSyntax Capture(ParserRuleContext node)
        {
            var start=node.Start.StartIndex-prefix.Length;var length=node.Stop.StopIndex-node.Start.StartIndex+1;
            if(expansion.Expanded)return new(body.Substring(start,length),source.Range);
            var positions=new DeckParser.PhysicalPositions(source.Text);var (line,column)=positions.At(start);
            return new(source.Text.Substring(start,length),new(source.Range.Start+start,length,source.Range.Line+line-1,line==1?source.Range.Column+column-1:column));
        }
    }
}
