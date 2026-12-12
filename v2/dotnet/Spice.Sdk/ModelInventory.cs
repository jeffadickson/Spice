using System.Text.Json;
using System.Text.Json.Serialization;

namespace Spice.Sdk;

/// <summary>One elaboration, including explicit ALTER scenarios. No physical qualification is implied.</summary>
public sealed record ModelInventory(string Schema, bool Elaborated, string Diagnostic,
    ModelCard[] Cards, ModelScenario[] Scenarios);

/// <summary>Definition in elaboration order with inherited assignments before overrides.</summary>
public sealed record ModelCard(string Name, string Type, int Scenario, int Line, ModelParameter[] Parameters);

/// <summary>Original expanded token and parser disposition. Parsed does not establish equation sensitivity.</summary>
public sealed record ModelParameter(string Name, string Token, string Disposition);

/// <summary>Maps source identifiers to cards separately from the resulting lowered circuit.</summary>
public sealed record ModelScenario(string Name, ModelBinding[] Bindings, ModelElement[] Elements);

/// <summary>Card is the zero-based index in the report's Cards array.</summary>
public sealed record ModelBinding(string Id, int Card, string[] IgnoredInstanceFields);

/// <summary>Scalar IR fields in native units. External provider defaults are unavailable until loading.</summary>
public sealed record ModelElement(string Id, string Kind, string Provider, Dictionary<string, JsonElement> Effective,
    string? Profile, string? Dc, string? AcTransientCharge, string? Module, string? Library, JsonElement[][]? Overrides);

[JsonSourceGenerationOptions(PropertyNamingPolicy = JsonKnownNamingPolicy.SnakeCaseLower)]
[JsonSerializable(typeof(ModelInventory))]
internal partial class InventoryJson : JsonSerializerContext;
