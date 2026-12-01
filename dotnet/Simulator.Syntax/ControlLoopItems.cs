namespace Simulator.Syntax;

// Literal items are immutable names, never evaluated expressions. Validate the
// whole source before taking an owned copy so malformed typed commands fail
// before an iteration can publish output or overwrite a session variable.
internal static class ControlLoopItems
{
    internal static string[] Literals(ControlForeachSyntax header,int limit)
    {
        // ExecuteCore has already selected a nondefault, nonempty literal list.
        if(header.Vector is not {Length:0}||header.LiteralItems.Length>limit
            ||header.LiteralItems.Any(v=>v is null||!ControlReportingVariables.Simple(v)))
            throw new InvalidDataException("control_loop_items");
        return header.LiteralItems.ToArray();
    }
}
