using System.Collections.Immutable;
namespace Simulator.Syntax;
/// <summary>Generated reporting-only setting candidate; validation decides the exact supported names and literal values.</summary>
public sealed record ControlSettingSyntax(string? Name,SourceSyntax? Value,string? LiteralIdentifier,bool LiteralNumber,SourceRange Range);
/// <summary>One generated control command; unknown effects remain explicit diagnostics.</summary>
public sealed record ControlCommandSyntax(string Name,string Kind,AnalysisSyntax? Analysis,ImmutableArray<ControlSettingSyntax> Settings,SourceRange Range,string? Diagnostic=null)
{
    /// <summary>Exact generated semantic production, or unclassified when lexical admission fails.</summary>
    public string GrammarRule { get; init; } = "unclassified";
    /// <summary>Original condition or reporting argument, preserved for bounded evaluation.</summary>
    public string? Argument { get; init; }
    /// <summary>Validated logical destination for an isolated reporting capture.</summary>
    public string? RedirectTarget { get; init; }
    /// <summary>Unevaluated local declaration candidate; null for other commands.</summary>
    public ControlPostprocessingSyntax? Postprocessing { get; init; }
    /// <summary>Qualified reporting loop variable and source vector names.</summary>
    public ControlForeachSyntax? Foreach { get; init; }
    /// <summary>Typed source-parameter operation; no physical dispatch occurs during reporting.</summary>
    public ControlSourceParameterAlterSyntax? SourceParameterAlteration { get; init; }
    /// <summary>Typed selection of a stored reporting plot, without physical dispatch.</summary>
    public ControlPlotSelectionSyntax? PlotSelection { get; init; }
    /// <summary>Copy of an existing reporting string variable; no command-text evaluation.</summary>
    public ControlBookmarkSyntax? Bookmark { get; init; }
    /// <summary>Ordinal string comparison with a numeric command-variable result.</summary>
    public ControlStringComparisonSyntax? StringComparison { get; init; }
    /// <summary>Generated data-only vector identity assignment, independent of simulator options.</summary>
    public ControlIdentityAssignmentSyntax? IdentityAssignment {get;init;}
}
/// <summary>One literal or variable fragment from the generated identity grammar.</summary>
public sealed record ControlIdentityFragment(bool IsVariable,string Value);
/// <summary>A bounded reporting string target and immutable identity fragments.</summary>
public sealed record ControlIdentityAssignmentSyntax(string Target,ImmutableArray<ControlIdentityFragment> Fragments);
/// <summary>Reporting-only target and source variable names, without dollar prefixes.</summary>
public sealed record ControlBookmarkSyntax(string Target,string Source);
/// <summary>Comparison result variable and two reporting string variable names.</summary>
public sealed record ControlStringComparisonSyntax(string Target,string Left,string Right);
/// <summary>Supported reporting plot operations; renaming and deletion are outside this profile.</summary>
public enum ControlPlotSelectionKind
{
    /// <summary>Create the next empty user plot, using the native unknownN identity.</summary>
    Create,
    /// <summary>Select an existing plot by literal identity or a string variable.</summary>
    Select
}
/// <summary>A bounded plot identity. Variable names omit the leading dollar sign.</summary>
public sealed record ControlPlotSelectionSyntax(ControlPlotSelectionKind Kind,string? Name=null,bool IsVariable=false);
/// <summary>Bounded foreach over a named real vector or an explicit literal-name list.</summary>
public sealed record ControlForeachSyntax(string Variable,string Vector)
{
    /// <summary>Ordered literal items, preserving duplicates. Nonempty requires an empty Vector; no expression or shell expansion occurs.</summary>
    public ImmutableArray<string> LiteralItems {get;init;}=[];
}
/// <summary>Recognized local result declarations, independent of any evaluation support.</summary>
public enum ControlPostprocessingKind
{
    /// <summary>Assign a result expression to a simple vector name.</summary>
    Let,
    /// <summary>Declare a named function with simple formal arguments.</summary>
    Define,
    /// <summary>Remove explicitly named local result vectors.</summary>
    Unlet,
    /// <summary>Build a real vector from ordered scalar value expressions.</summary>
    Compose
}
/// <summary>Names contains the let target, the function name followed by formals,
/// unlet targets, or the compose target. Expression/Values preserve physical
/// spelling; syntax extraction does not evaluate them.</summary>
public sealed record ControlPostprocessingSyntax(ControlPostprocessingKind Kind,ImmutableArray<string> Names,SourceSyntax? Expression)
{
    /// <summary>Ordered physical expressions for compose-values; never an implicit vector concatenation.</summary>
    public ImmutableArray<SourceSyntax> Values { get; init; } = [];
}
/// <summary>One original control envelope and ordered physical command records.</summary>
public sealed record ControlBlockSyntax(int ScopeId,SourceRange Range,SourceRange OpenRange,SourceRange CloseRange,ImmutableArray<ControlCommandSyntax> Commands,string? Diagnostic=null);

/// <summary>Source parameters supported by the bounded post-OP operation.</summary>
public enum ControlSourceParameterKind
{
    /// <summary>Seven raw pulse parameters: two amplitudes in source units, then five times in seconds.</summary>
    Pulse
}
/// <summary>Source identity and complete source-located replacement literals.</summary>
public sealed record ControlSourceParameterAlterSyntax(string SourceName,ControlSourceParameterKind Parameter,
    ImmutableArray<SourceSyntax> Values,SourceRange Range)
{
    /// <summary>Canonical expression key for the qualified pulse parameter vector.</summary>
    public string Target=>"@"+SourceName+"[pulse]";
}
