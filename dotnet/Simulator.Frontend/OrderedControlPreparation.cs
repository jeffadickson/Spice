using System.Collections.Immutable;
using System.Numerics;
using Simulator.Syntax;

namespace Simulator.Frontend;

internal static partial class RequestedControlPreparation
{
    // Analysis arguments remain statically resolved by requested preparation.
    // Reporting branches cannot change dispatch, physical settings or files.
    private static CompiledControlProfile CompileOrdered(DeclarationCatalog catalog,ControlBlockSyntax block,
        IReadOnlyDictionary<string,double> constants)
    {
        CompiledControlProfile Fail(string code,SourceRange range)=>new([],[],"refused",new(code,range));
        var dispatch=block.Commands.Where(c=>c.Kind=="analysis").ToArray();
        if(dispatch.Length is <1 or >128)return Fail("control_analysis_budget",block.Range);
        var first=dispatch[0].Range.Start;var last=dispatch[^1].Range.Start;
        var prefix=block.Commands.Where(c=>c.Range.Start<first).ToArray();
        if(prefix.Any(c=>c.Kind is not ("comment" or "plot_select" or "plot_bookmark" or "string_compare")&&c.Postprocessing?.Kind is not (ControlPostprocessingKind.Let or ControlPostprocessingKind.Define or ControlPostprocessingKind.Compose)))
            return Fail("unsupported_control_prefix_effect",block.Range);
        try{
            var initial=ControlVectorExecution.ExecuteComplex(prefix,new Dictionary<string,Complex[]>(),constants);
            // These are bounded const-plot reporting vectors, not dispatch
            // parameters. The shared evaluator validates finite values and
            // vector limits; named plot storage owns copying and cell budgets.
            if(!initial.Diagnostics.IsEmpty)
                return Fail("unsupported_control_prefix_effect",block.Range);
        }catch(InvalidDataException error){return Fail(error.Message,block.Range);}

        var result=ImmutableArray.CreateBuilder<ControlDirective>();
        var observations=ImmutableArray.CreateBuilder<OperatingPointOmission>();
        var branches=new Stack<bool>();var quit=false;var inLoop=false;string? loopVariable=null;
        var locals=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var namedProfile=block.Commands.Any(c=>c.Analysis?.Kind=="noise")||block.Commands.Any(c=>c.Kind is "plot_select" or "plot_bookmark" or "string_compare" or "identity_set");
        var plotNames=new HashSet<string>(StringComparer.OrdinalIgnoreCase){"const"};
        var plotNumbers=new Dictionary<string,int>(StringComparer.OrdinalIgnoreCase);
        var plotLocals=new Dictionary<string,HashSet<string>>(StringComparer.OrdinalIgnoreCase){["const"]=locals};
        var currentPlot="const";
        var bookmarks=new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase);
        var identityNames=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        void RegisterPlot(string kind)
        {
            var next=plotNumbers.GetValueOrDefault(kind)+1;plotNumbers[kind]=next;
            var name=kind+next.ToString(System.Globalization.CultureInfo.InvariantCulture);
            currentPlot=name;
            plotNames.Add(name);locals=new(StringComparer.OrdinalIgnoreCase);plotLocals.Add(name,locals);
        }
        foreach(var command in block.Commands)
        {
            if(command.Kind=="comment")continue;
            if(command.Diagnostic is {} diagnostic)return Fail(diagnostic,command.Range);
            if(quit)return Fail("unsupported_control_command_after_quit",command.Range);
            switch(command.Kind)
            {
                case "analysis":
                    if(branches.Count!=0||inLoop)return Fail("conditional_analysis_dispatch",command.Range);
                    if(namedProfile){RegisterPlot(command.Analysis!.Kind);if(command.Analysis.Kind=="noise")RegisterPlot("noise");if(plotNames.Count>128)return Fail("control_plot_budget",command.Range);}
                    result.Add(new(command.Analysis!,new("direct",block.Range,command.Range,null)));
                    continue;
                case "plot_select":
                    if(inLoop)return Fail("unsupported_reporting_loop_plot_selection",command.Range);
                    if(command.PlotSelection is not {} selection||!Enum.IsDefined(selection.Kind))return Fail("invalid_control_plot_selection",command.Range);
                    if(selection.Kind==ControlPlotSelectionKind.Create)
                    {
                        if(selection.Name!=null||selection.IsVariable)return Fail("invalid_control_plot_selection",command.Range);
                        // Static dispatch keeps native unknownN labels deterministic.
                        // Conditional creation needs a separate path-sensitive plan.
                        if(branches.Count!=0)return Fail("unsupported_conditional_plot_creation",command.Range);
                        RegisterPlot("unknown");if(plotNames.Count>128)return Fail("control_plot_budget",command.Range);
                    }
                    else if(selection.Name is not {} plotName)return Fail("invalid_control_plot_selection",command.Range);
                    else if(branches.Count!=0)return Fail("unsupported_conditional_plot_selection",command.Range);
                    else if(selection.IsVariable)
                    {
                        if(!plotName.Equals("curplot",StringComparison.OrdinalIgnoreCase))
                        {
                            if(!bookmarks.TryGetValue(plotName,out var savedPlot))return Fail("unsupported_plot_selection_variable",command.Range);
                            currentPlot=savedPlot;locals=plotLocals[savedPlot];
                        }
                    }
                    else if(!plotNames.Contains(plotName))return Fail("unknown_control_plot:"+plotName,command.Range);
                    else {currentPlot=plotName;locals=plotLocals[plotName];}
                    break;
                case "plot_bookmark":
                    // A conditional assignment requires path-sensitive binding;
                    // do not guess which plot a later selector would restore.
                    if(branches.Count!=0||inLoop)return Fail("unsupported_conditional_plot_bookmark",command.Range);
                    if(command.Bookmark is not {} copy)return Fail("invalid_control_bookmark",command.Range);
                    if(copy.Source.Equals("curplot",StringComparison.OrdinalIgnoreCase))bookmarks[copy.Target]=currentPlot;
                    else if(bookmarks.TryGetValue(copy.Source,out var saved))bookmarks[copy.Target]=saved;
                    else return Fail("unknown_control_variable:"+copy.Source,command.Range);
                    break;
                case "string_compare":
                    if(command.StringComparison is not {} compare)return Fail("invalid_control_string_comparison",command.Range);
                    if(inLoop&&compare.Target.Equals(loopVariable,StringComparison.OrdinalIgnoreCase))
                        return Fail("control_loop_variable_assignment",command.Range);
                    if(new[]{compare.Left,compare.Right}.Any(n=>!n.Equals("curplot",StringComparison.OrdinalIgnoreCase)&&!bookmarks.ContainsKey(n)))
                        return Fail("unknown_control_comparison_variable",command.Range);
                    break;
                case "if":
                    if(branches.Count>=8)return Fail("conditional_depth_budget",command.Range);
                    branches.Push(false);break;
                case "else":
                    if(branches.Count==0||branches.Pop())return Fail("invalid_conditional_else",command.Range);
                    branches.Push(true);break;
                case "end":
                    if(branches.Count==0&&inLoop){inLoop=false;loopVariable=null;break;}
                    if(branches.Count==0)return Fail("invalid_conditional_end",command.Range);
                    branches.Pop();break;
                case "foreach":
                    // A reporting loop cannot alter subsequent physical dispatch.
                    // Keep nested/conditional loops outside this bounded profile.
                    if(inLoop||branches.Count!=0||command.Range.Start<=last||command.Foreach==null)
                        return Fail("unsupported_reporting_loop_shape",command.Range);
                    inLoop=true;loopVariable=command.Foreach.Variable;break;
                case "loop_set" when inLoop:break;
                case "identity_set":
                    if(!inLoop||branches.Count!=0||command.IdentityAssignment is not {} assignment)
                        return Fail("unsupported_control_identity_assignment",command.Range);
                    if(assignment.Target.Equals(loopVariable,StringComparison.OrdinalIgnoreCase))return Fail("control_loop_variable_assignment",command.Range);
                    foreach(var fragment in assignment.Fragments.Where(f=>f.IsVariable))
                        if(!fragment.Value.Equals(loopVariable,StringComparison.OrdinalIgnoreCase)
                            &&!fragment.Value.Equals("curplot",StringComparison.OrdinalIgnoreCase)
                            &&!bookmarks.ContainsKey(fragment.Value)&&!identityNames.Contains(fragment.Value))
                            return Fail("unknown_control_identity_variable:"+fragment.Value,command.Range);
                    identityNames.Add(assignment.Target);break;
                case "postprocessing":
                    if(!inLoop&&command.Postprocessing?.Expression?.Text.Contains('$')==true)
                        return Fail("control_loop_reference_outside_loop",command.Range);
                    if(inLoop&&command.Postprocessing?.Kind!=ControlPostprocessingKind.Let)
                        return Fail("unsupported_reporting_loop_declaration",command.Range);
                    if(ControlSuffixAdmission.Admit(command,first-1,locals,allowPrefixDefinition:true,allowPrefixVector:true) is {} invalid)
                        return Fail(invalid,command.Range);
                    break;
                case "report" when command.Name is "echo" or "print":
                case "report_substitution":
                case "report_redirect":break;
                case "quit":case "quit_status":
                    if(inLoop)return Fail("unsupported_reporting_loop_exit",command.Range);
                    if(command.Range.Start<last&&(branches.Count==0||command.Kind!="quit_status"||command.Argument!="1"))
                        return Fail("exit_before_last_analysis",command.Range);
                    quit=branches.Count==0;break;
                default:return Fail("unsupported_ordered_control_effect:"+command.Name,command.Range);
            }
            observations.Add(new(0,"control_ordered_reporting",command.Name,"ordered_reporting_executed_separately",command.Range));
        }
        if(branches.Count!=0||inLoop)return Fail("unclosed_reporting_conditional",block.Range);
        observations.AddRange(catalog.Analyses.Select(a=>new OperatingPointOmission(a.ScopeId,a.Kind,"."+a.Kind,"deck_analysis_not_dispatched_by_control",a.Range)));
        return new(result.ToImmutable(),observations.ToImmutable(),"ordered_direct_commands",null);
    }
}
