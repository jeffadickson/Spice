namespace Simulator.Syntax;

// Keep the reporting namespace disjoint from physical/global simulator options.
// Native scripts use gold for the reference plot and __ names for strcmp flags.
// Additional arbitrary set targets remain unsupported rather than ignored.
internal static class ControlReportingVariables
{
    internal static bool Simple(string name)=>name.Length is >0 and <=64
        &&(char.IsAsciiLetter(name[0])||name[0]=='_')
        &&name.All(c=>char.IsAsciiLetterOrDigit(c)||c=='_');
    internal static bool Bookmark(string name)=>Simple(name)&&(name.Equals("gold",StringComparison.OrdinalIgnoreCase)
        ||name.StartsWith("local_",StringComparison.OrdinalIgnoreCase)||name.StartsWith("testvar_",StringComparison.OrdinalIgnoreCase));
    internal static bool Flag(string name)=>Simple(name)&&name.StartsWith("__",StringComparison.Ordinal)&&name.Length>2;
    internal static bool Reference(string text)=>text.StartsWith('$')&&Simple(text[1..]);
    internal static bool IdentityTarget(string name)=>Simple(name)&&(name.Equals("n_test",StringComparison.OrdinalIgnoreCase)
        ||name.Equals("n_gold",StringComparison.OrdinalIgnoreCase)||name.StartsWith("vector_",StringComparison.OrdinalIgnoreCase));
}
