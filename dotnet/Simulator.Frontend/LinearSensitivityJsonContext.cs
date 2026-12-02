using System.Collections.Immutable;
using System.Text.Json.Serialization;
namespace Simulator.Frontend;

// The fingerprint has an explicit source-generated wire shape. The embedded
// request uses the client's own generated serialization, not reflection.
internal sealed record LinearSensitivityFingerprint(string Domain,string RequestJson,string? Positive,string? Negative,double? Frequency,
    ImmutableArray<LinearSensitivityParameter> Parameters,KeyValuePair<string,double>[] Phases);
[JsonSerializable(typeof(LinearSensitivityFingerprint))]
internal sealed partial class LinearSensitivityJsonContext:JsonSerializerContext;
