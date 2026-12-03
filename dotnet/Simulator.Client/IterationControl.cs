using System.Text.Json;
using System.Text.Json.Serialization;
namespace Simulator.Client;
/// <summary>Explicit, qualified transient proposal policies; omission retains ordinary integration control.</summary>
[JsonConverter(typeof(IterationControlConverter))]
public enum IterationControl
{
    /// <summary>LTE-disabled OP linear RC specialization with zero Newton iterations and Xyce7.10 proposal constants.</summary>
    Xyce710Linear
}
// Exact strings and no numeric enum fallback match the native serde contract.
internal sealed class IterationControlConverter : JsonConverter<IterationControl>
{
    public override IterationControl Read(ref Utf8JsonReader reader,Type type,JsonSerializerOptions options)
        =>reader.TokenType==JsonTokenType.String&&reader.GetString()=="xyce710_linear"?IterationControl.Xyce710Linear:throw new JsonException("Unknown transient iteration control.");
    public override void Write(Utf8JsonWriter writer,IterationControl value,JsonSerializerOptions options)
    {
        if(value!=IterationControl.Xyce710Linear)throw new JsonException("Unknown transient iteration control.");
        writer.WriteStringValue("xyce710_linear");
    }
}