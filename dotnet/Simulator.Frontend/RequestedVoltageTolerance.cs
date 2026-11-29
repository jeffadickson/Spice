using System.Collections.Immutable;
using Simulator.Syntax;

namespace Simulator.Frontend;

// Owns the dimensional option boundary. Generated metadata identifies whole
// cards; this adapter neither tokenizes netlist text nor changes device physics.
internal static class RequestedVoltageTolerance
{
    internal sealed record Settings(double? Volts, ImmutableHashSet<int> Handled, BridgeDiagnostic? Error);

    internal static Settings Prepare(DeclarationCatalog catalog, bool hasTransient, bool transientOnly, double celsius)
    {
        var cards = catalog.Cards.Where(c => hasTransient && c.ScopeId == 0 && c.TransientVntolOption != null).ToArray();
        if (cards.Length == 0) return new(null, [], null);
        if (cards.Length > 1) return new(null, [], new("ambiguous_transient_vntol", cards[1].Range));
        if (!transientOnly) return new(null, [], new("unsupported_mixed_vntol_analyses", cards[0].Range));
        var syntax = cards[0].TransientVntolOption!;
        var environment = ParameterEvaluator.EvaluateAtTemperature(catalog, celsius);
        var evaluated = ParameterEvaluator.EvaluateValue(catalog, environment, syntax);
        double? value = evaluated.Value;
        if (!value.HasValue || !double.IsFinite(value.GetValueOrDefault()) || value.GetValueOrDefault() <= 0)
            return new(null, [], new("invalid_transient_vntol", syntax.Range));
        return new(value, [cards[0].Range.Start], null);
    }
}
