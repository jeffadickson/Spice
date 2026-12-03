using System.Text.Json;
using System.Text.Json.Serialization;
namespace Simulator.Client;

/// <summary>Classic native GP DC model. Scalars retain native units and setter identities; TemperatureCelsius retains global ambient Celsius, while authored TEMP/DTEMP remain native-unit instance scalars and TNOM a model scalar. Actual instance Kelvin metadata is queried separately. Gmin is siemens.</summary>
public sealed record GummelPoonModel(
    [property:JsonRequired] int Polarity,
    [property:JsonRequired] double TemperatureCelsius,
    [property:JsonRequired] double GminSiemens,
    [property:JsonRequired,JsonIgnore(Condition=JsonIgnoreCondition.Never),JsonConverter(typeof(GpParameterMapConverter))] Dictionary<string,double> ModelParameters,
    [property:JsonRequired,JsonIgnore(Condition=JsonIgnoreCondition.Never),JsonConverter(typeof(GpParameterMapConverter))] Dictionary<string,double> InstanceParameters,
    [property:JsonRequired] string[] InternalNodeNames);
/// <summary>DC-only full-node GP. P is collector, N emitter; all private and external coordinates are volts. Local order is C/B/E/S followed by actual native setup order.</summary>
public sealed record GummelPoon(
    string Id,int P,int N,
    [property:JsonRequired] int Base,
    [property:JsonRequired] int Substrate,
    [property:JsonRequired] int[] InternalNodes,
    [property:JsonRequired] GummelPoonModel Model):Element(Id,P,N);

// Native catalog admission follows decoding. Raw duplicate keys must not be lost
// before native alias-ID and scalar-type checks, even when case differs.
internal sealed class GpParameterMapConverter:JsonConverter<Dictionary<string,double>>
{
    // Null is engineering data absence, not an empty native parameter catalog.
    public override bool HandleNull => true;
    public override Dictionary<string,double> Read(ref Utf8JsonReader reader,Type type,JsonSerializerOptions options)
    {
        if(reader.TokenType!=JsonTokenType.StartObject)throw new JsonException("GP scalar map required.");
        var result=new Dictionary<string,double>(StringComparer.OrdinalIgnoreCase);
        while(reader.Read()&&reader.TokenType!=JsonTokenType.EndObject){
            if(reader.TokenType!=JsonTokenType.PropertyName)throw new JsonException("GP parameter name required.");
            var name=reader.GetString()!;
            if(name.Length is <1 or >128||!reader.Read()||reader.TokenType!=JsonTokenType.Number||!reader.TryGetDouble(out var value)||!double.IsFinite(value)||result.Count>=2048||!result.TryAdd(name,value))throw new JsonException("Invalid or duplicate GP scalar parameter.");
        }
        if(reader.TokenType!=JsonTokenType.EndObject)throw new JsonException("Incomplete GP scalar map.");return result;
    }
    public override void Write(Utf8JsonWriter writer,Dictionary<string,double> value,JsonSerializerOptions options)
    {
        if(value is null||value.Count>2048)throw new JsonException("GP scalar map required within entry budget.");
        var names=new HashSet<string>(StringComparer.OrdinalIgnoreCase);writer.WriteStartObject();
        foreach(var pair in value){if(pair.Key.Length is <1 or >128||!double.IsFinite(pair.Value)||!names.Add(pair.Key))throw new JsonException("Invalid or duplicate GP scalar parameter.");writer.WriteNumber(pair.Key,pair.Value);}writer.WriteEndObject();
    }
}
