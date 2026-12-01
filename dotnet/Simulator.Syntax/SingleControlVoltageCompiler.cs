using System.Collections.Immutable;
using Antlr4.Runtime;
using Simulator.Syntax.Generated;
namespace Simulator.Syntax;

/// <summary>Typed scalar-model construction boundary; syntax never depends on a native solver's DTO assembly.</summary>
public interface IBoundedScalarExpressionFactory<T> where T:class
{
    /// <summary>Construct a finite literal.</summary>
    T Constant(double value);
    /// <summary>Construct the scalar input: differential volts for Compile, seconds for CompileTime.</summary>
    T Input();
    /// <summary>Construct an ordered sum.</summary>
    T Add(T left,T right);
    /// <summary>Construct an ordered product.</summary>
    T Multiply(T left,T right);
    /// <summary>Construct a quotient with runtime denominator validation.</summary>
    T Divide(T left,T right);
    /// <summary>Construct a natural exponential.</summary>
    T Exp(T argument);
    /// <summary>Construct a positive-domain natural logarithm.</summary>
    T Log(T argument);
    /// <summary>Construct absolute value with zero derivative at the origin.</summary>
    T Abs(T argument);
    /// <summary>Construct inverse sine in its finite derivative domain.</summary>
    T Asin(T argument);
    /// <summary>Construct inverse cosine in its finite derivative domain.</summary>
    T Acos(T argument);
    /// <summary>Sine of a radian argument.</summary>
    T Sin(T argument);
    /// <summary>Cosine of a radian argument.</summary>
    T Cos(T argument);
    /// <summary>Tangent of a radian argument; nonfinite value or slope is refused.</summary>
    T Tan(T argument);
    /// <summary>Inverse tangent in radians.</summary>
    T Atan(T argument);
    /// <summary>Square root; runtime finite-derivative profile requires a strictly positive argument.</summary>
    T Sqrt(T argument);
    /// <summary>Round toward negative infinity; selected piecewise slope is zero.</summary>
    T Floor(T argument);
    /// <summary>Round toward positive infinity; selected piecewise slope is zero.</summary>
    T Ceil(T argument);
    /// <summary>Round toward zero; selected piecewise slope is zero.</summary>
    T Truncate(T argument);
    /// <summary>Read a finite input-independent scalar.</summary>
    bool TryConstant(T expression,out double value);
}
/// <summary>Optional capability for finite extrema. Existing scalar factories need not claim support for new operators.</summary>
public interface IBoundedExtremaExpressionFactory<T>:IBoundedScalarExpressionFactory<T> where T:class
{
    /// <summary>Construct a minimum with explicit native piecewise tie conventions.</summary>
    T Min(T left,T right);
    /// <summary>Construct a maximum with explicit native piecewise tie conventions.</summary>
    T Max(T left,T right);
}
/// <summary>Optional IEEE nearest-even rounding capability; legacy factories remain supported.</summary>
public interface IBoundedNearestEvenExpressionFactory<T>:IBoundedScalarExpressionFactory<T> where T:class
{
    /// <summary>Round half-integers to the even neighbor with an explicit zero piecewise Newton slope.</summary>
    T NearestEven(T argument);
}
/// <summary>Atomic model lowering result with retained physical control-terminal spellings.</summary>
public sealed record SingleControlVoltageExpression<T>(T? Expression,SourceSyntax? ControlP,SourceSyntax? ControlN,
    ImmutableArray<ParameterDiagnostic> Diagnostics) where T:class
{
    /// <summary>Whether the complete expression fits the bounded single-control profile.</summary>
    public bool Success=>Expression!=null&&ControlP!=null&&ControlN!=null&&Diagnostics.IsEmpty;
}

/// <summary>A bounded independent-time expression; its input is seconds, not a circuit voltage.</summary>
public sealed record TimeScalarExpression<T>(T? Expression,ImmutableArray<ParameterDiagnostic> Diagnostics) where T:class
{
    /// <summary>True only when the complete expression has an actual time dependency and no circuit/runtime dependencies.</summary>
    public bool Success=>Expression!=null&&Diagnostics.IsEmpty;
}

/// <summary>Generated-expression compiler for stateless scalar voltage models and independent time laws, with explicitly separate input modes.</summary>
public static class SingleControlVoltageCompiler
{
    /// <summary>Preserves voltage dependence in a typed tree; only actual parameter leaves are evaluated during preparation.</summary>
    public static SingleControlVoltageExpression<T> Compile<T>(DeclarationCatalog catalog,ParameterEvaluation environment,
        SourceSyntax source,IBoundedScalarExpressionFactory<T> factory) where T:class
        =>CompileCore(catalog,environment,source,factory,false);

    /// <summary>Uses the same generated AST and lexical function binding for a smooth independent TIME law.</summary>
    public static TimeScalarExpression<T> CompileTime<T>(DeclarationCatalog catalog,ParameterEvaluation environment,
        SourceSyntax source,IBoundedScalarExpressionFactory<T> factory) where T:class
    {
        var result=CompileCore(catalog,environment,source,factory,true);
        return new(result.Expression,result.Diagnostics);
    }

    private static SingleControlVoltageExpression<T> CompileCore<T>(DeclarationCatalog catalog,ParameterEvaluation environment,
        SourceSyntax source,IBoundedScalarExpressionFactory<T> factory,bool timeInput) where T:class
    {
        ArgumentNullException.ThrowIfNull(catalog);ArgumentNullException.ThrowIfNull(environment);
        ArgumentNullException.ThrowIfNull(source);ArgumentNullException.ThrowIfNull(factory);
        SingleControlVoltageExpression<T> Fail(string code)=>new(null,null,null,[new(code,"",source.Range)]);
        if(source.Text.Length>4096)return Fail("expression_budget");
        var identity=ParameterEvaluator.EvaluateValue(catalog,environment,new("0",source.Range));
        if(identity.Value==null)return new(null,null,null,identity.Diagnostics);
        const string prefix="Behavior expression\n.param __behavior={";
        SourceSyntax? cp=null,cn=null;var visited=0;var activeCalls=0;var usesTime=false;
        var parsedBodies=new Dictionary<ScalarFunctionSyntax,SpiceParser.ExpressionContext>();
        var empty=ImmutableDictionary.Create<string,Lazy<T>>(StringComparer.OrdinalIgnoreCase);
        try
        {
            var expression=Eval(Parse(source),0,source,environment.ScopeId,empty);
            return timeInput
                ?usesTime?new(expression,null,null,[]):Fail("no_time_dependency")
                :cp==null?Fail("unsupported_behavior_control_count"):new(expression,cp,cn,[]);
        }
        catch(CompileFailure error){return Fail(error.Code);}

        SpiceParser.ExpressionContext Parse(SourceSyntax origin)
        {
            if(origin.Text.Length>4096)throw new CompileFailure("expression_budget");
            var text=prefix+origin.Text+"}\n.end\n";
            if(DeckParser.Parse(text).Status!="accepted_structure")throw new CompileFailure("unsupported_behavior_expression");
            var lexer=new SpiceLexer(new AntlrInputStream(text));lexer.RemoveErrorListeners();
            var parser=new SpiceParser(new CommonTokenStream(lexer));parser.RemoveErrorListeners();
            var deck=parser.deck();
            if(deck.statement().Length!=2||deck.statement(0).paramCard()?.assignment().Length!=1)throw new CompileFailure("unsupported_behavior_expression");
            var root=deck.statement(0).paramCard().assignment(0).value()?.expression();
            if(!GeneratedExpressionCoverage.CoversBody(root,origin.Text,prefix.Length))throw new CompileFailure("unsupported_behavior_expression");
            return root;
        }
        T Eval(SpiceParser.ExpressionContext node,int depth,SourceSyntax origin,int lookupScope,ImmutableDictionary<string,Lazy<T>> bindings)
        {
            if(++visited>1024||depth>64)throw new CompileFailure("expression_budget");
            var children=node.expression();
            T Child(int index)=>Eval(children[index],depth+1,origin,lookupScope,bindings);
            if(node.voltageReference() is {} reference)
            {
                if(timeInput)throw new CompileFailure("unsupported_time_circuit_dependency");
                var terminals=reference.referenceNode();
                if(terminals.Any(n=>n.WORD()==null))throw new CompileFailure("unsupported_behavior_node");
                var p=Capture(terminals[0],origin);var n=terminals.Length==2?Capture(terminals[1],origin):new SourceSyntax("0",p.Range);
                if(cp==null){cp=p;cn=n;return factory.Input();}
                bool Same(SourceSyntax a,SourceSyntax b)=>a.Text.Equals(b.Text,StringComparison.OrdinalIgnoreCase);
                if(Same(cp,p)&&Same(cn!,n))return factory.Input();
                if(Same(cp,n)&&Same(cn!,p))return factory.Multiply(factory.Constant(-1),factory.Input());
                throw new CompileFailure("unsupported_behavior_control_count");
            }
            if(node.identifier()!=null&&node.LPAREN()!=null)
            {
                var name=node.identifier().GetText();ScalarFunctionSyntax? function=null;
                for(int? scope=lookupScope;scope!=null;scope=catalog.Scopes[scope.Value].ParentId)
                {
                    var matches=catalog.Functions.Where(f=>f.ScopeId==scope&&f.Name.Equals(name,StringComparison.OrdinalIgnoreCase)).ToArray();
                    if(matches.Length==0)continue;
                    if(matches.Length!=1)throw new CompileFailure("ambiguous_function");
                    function=matches[0];break;
                }
                if(function!=null)
                {
                    if(function.Arguments.Length!=children.Length||function.Arguments.Distinct(StringComparer.OrdinalIgnoreCase).Count()!=children.Length)
                        throw new CompileFailure("invalid_function_arguments");
                    if(activeCalls>=32)throw new CompileFailure("function_depth");
                    var frame=bindings.ToBuilder();
                    for(var i=0;i<children.Length;i++)
                    {
                        var argument=children[i];
                        // Bind AST arguments, not text. Lazy immutable values retain
                        // source ranges and do not introduce unused control inputs.
                        frame[function.Arguments[i]]=new(()=>Eval(argument,depth+1,origin,lookupScope,bindings));
                    }
                    if(!parsedBodies.TryGetValue(function,out var body)){body=Parse(function.Body);parsedBodies.Add(function,body);}
                    activeCalls++;
                    try{return Eval(body,depth+1,function.Body,function.ScopeId,frame.ToImmutable());}
                    finally{activeCalls--;}
                }
                if(name.ToLowerInvariant() is "min" or "max")
                {
                    if(timeInput)throw new CompileFailure("unsupported_time_discontinuity");
                    if(children.Length!=2||factory is not IBoundedExtremaExpressionFactory<T> extrema)throw new CompileFailure("unsupported_behavior_function");
                    var left=Child(0);var right=Child(1);
                    return name.Equals("min",StringComparison.OrdinalIgnoreCase)?extrema.Min(left,right):extrema.Max(left,right);
                }
                if(children.Length!=1)throw new CompileFailure("unsupported_behavior_function");
                // Piecewise operators need a separate breakpoint contract. Do
                // not conceal their corners in a supposedly smooth source law.
                if(timeInput&&name.ToLowerInvariant() is "abs" or "floor" or "ceil" or "int" or "nint")
                    throw new CompileFailure("unsupported_time_discontinuity");
                var argumentValue=Child(0);
                return name.ToLowerInvariant() switch
                {
                    "ln" or "log"=>factory.Log(argumentValue),"exp"=>factory.Exp(argumentValue),
                    "abs"=>factory.Abs(argumentValue),"asin"=>factory.Asin(argumentValue),"acos"=>factory.Acos(argumentValue),
                    "sin"=>factory.Sin(argumentValue),
                    "cos"=>factory.Cos(argumentValue),
                    "tan"=>factory.Tan(argumentValue),
                    "atan" or "arctan"=>factory.Atan(argumentValue),
                    "sqrt"=>factory.Sqrt(argumentValue),
                    "floor"=>factory.Floor(argumentValue),
                    "ceil"=>factory.Ceil(argumentValue),
                    "int"=>factory.Truncate(argumentValue),
                    "nint" when factory is IBoundedNearestEvenExpressionFactory<T> rounding=>rounding.NearestEven(argumentValue),
                    "log10"=>factory.Divide(factory.Log(argumentValue),factory.Constant(Math.Log(10))),
                    _=>throw new CompileFailure("unsupported_behavior_function")
                };
            }
            if(node.ChildCount==1)
            {
                var name=node.identifier()?.GetText();
                if(name!=null&&bindings.TryGetValue(name,out var bound))return bound.Value;
                if(timeInput&&name?.Equals("time",StringComparison.OrdinalIgnoreCase)==true){usesTime=true;return factory.Input();}
                if(name?.ToLowerInvariant() is "time" or "temper" or "hertz")throw new CompileFailure("unsupported_behavior_runtime");
                var value=ParameterEvaluator.EvaluateValue(catalog,environment,Capture(node,origin));
                if(value.Value is not {} scalar)throw new CompileFailure(value.Diagnostics[0].Code);
                return factory.Constant(scalar);
            }
            if(children.Length==1&&node.ChildCount==3)return Child(0);
            if(children.Length==1&&node.ChildCount==2)
            {
                var child=Child(0);
                return node.GetChild(0).GetText() switch {"+"=>child,"-"=>factory.Multiply(factory.Constant(-1),child),_=>throw new CompileFailure("unsupported_behavior_expression")};
            }
            if(children.Length==2&&node.ChildCount==3)
            {
                var left=Child(0);var right=Child(1);
                return node.GetChild(1).GetText() switch
                {
                    "+"=>factory.Add(left,right),"-"=>factory.Add(left,factory.Multiply(factory.Constant(-1),right)),
                    "*"=>factory.Multiply(left,right),"/"=>factory.Divide(left,right),
                    "**" or "^"=>Power(left,right),
                    _=>throw new CompileFailure("unsupported_behavior_expression")
                };
            }
            throw new CompileFailure("unsupported_behavior_expression");
        }
        T Power(T value,T exponent) {
            if(!factory.TryConstant(exponent,out var n)||n!=Math.Truncate(n)||Math.Abs(n)>16)throw new CompileFailure("unsupported_behavior_power");
            T product=factory.Constant(1);
            for(var i=0;i<Math.Abs(n);i++)product=factory.Multiply(product,value);
            return n<0?factory.Divide(factory.Constant(1),product):product;
        }
        SourceSyntax Capture(ParserRuleContext node,SourceSyntax origin)
        {
            var start=node.Start.StartIndex-prefix.Length;var length=node.Stop.StopIndex-node.Start.StartIndex+1;
            var (line,column)=new DeckParser.PhysicalPositions(origin.Text).At(start);
            return new(origin.Text.Substring(start,length),new(origin.Range.Start+start,length,
                origin.Range.Line+line-1,line==1?origin.Range.Column+column-1:column));
        }
    }
    private sealed class CompileFailure(string code):Exception { internal string Code{get;}=code; }
}
