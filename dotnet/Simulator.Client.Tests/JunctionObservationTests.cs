using System.Text.Json;
using Xunit;
namespace Simulator.Client.Tests;
/// <summary>Typed optional observable wire contract; model validation remains native.</summary>
public sealed class JunctionObservationTests
{
 [Fact] public void Explicit_probe_is_typed_and_absent_probe_does_not_change_legacy_wire(){
  var absent=JsonSerializer.SerializeToElement(new Experiment([],[]),WireFormat.Options);
  Assert.False(absent.TryGetProperty("observables",out _));
  var supplied=JsonSerializer.SerializeToElement(new Experiment([],[]){Observables=[new JunctionCapacitanceObservable("D",["bottom","sidewall"])]},WireFormat.Options);
  var probe=Assert.Single(supplied.GetProperty("observables").EnumerateArray());
  Assert.Equal("junction_capacitance",probe.GetProperty("kind").GetString());Assert.Equal("D",probe.GetProperty("id").GetString());
  Assert.Equal(new[]{"bottom","sidewall"},probe.GetProperty("elements").EnumerateArray().Select(v=>v.GetString()).ToArray());
 }
}
