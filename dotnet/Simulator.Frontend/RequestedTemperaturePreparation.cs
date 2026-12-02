using System.Collections.Immutable;
using Simulator.Client;
using Simulator.Syntax;
namespace Simulator.Frontend;

/// <summary>Requested root temperature and junction conductance; physical bindings and reporting omissions stay distinct.</summary>
internal static class RequestedTemperaturePreparation
{
    internal sealed record Selection(BridgeLimits Limits,ImmutableHashSet<int> Handled,BridgeDiagnostic? Diagnostic)
    {internal ImmutableArray<OperatingPointOmission> Observations{get;init;}=[];}
    internal static Selection Prepare(DeclarationCatalog catalog,BridgeLimits? requestedLimits)
    {
        var limits=requestedLimits??new BridgeLimits();
        Selection Fail(string code,SourceRange range)=>new(limits,[],new(code,range));
        var physical=catalog.Cards.Where(c=>!c.DevicePhysicalOptions.IsEmpty).ToArray();
        if(physical.FirstOrDefault(c=>c.ScopeId!=0) is {} nested)return Fail("unscoped_device_options",nested.Range);
        var temperatures=new List<(ScopedCard Card,SourceSyntax? Value)>();
        var conductances=new List<(ScopedCard Card,ParameterSyntax Parameter)>();
        foreach(var card in catalog.Cards){
            if(!card.DevicePhysicalOptions.IsEmpty){foreach(var option in card.DevicePhysicalOptions){
                if(option.Name!.Equals("temp",StringComparison.OrdinalIgnoreCase))temperatures.Add((card,option.Value));
                else conductances.Add((card,option));
            }}else if(card.OperatingTemperature!=null||card.Name.Equals(".temp",StringComparison.OrdinalIgnoreCase))temperatures.Add((card,card.OperatingTemperature));
        }
        if(temperatures.Count>1)return Fail("ambiguous_operating_temperature",temperatures[1].Card.Range);
        if(conductances.Count>1)return Fail("ambiguous_device_gmin",conductances[1].Parameter.Range);
        var celsius=limits.TemperatureCelsius;
        if(temperatures.Count==1){
            var (card,syntax)=temperatures[0];
            if(card.ScopeId!=0||syntax==null)return Fail("unsupported_operating_temperature_directive",card.Range);
            var value=ParameterEvaluator.EvaluateValue(catalog,ParameterEvaluator.EvaluateAtTemperature(catalog,27),syntax);
            if(value.Value is not {} t||!double.IsFinite(t)||t<=-273.15)return Fail("invalid_operating_temperature",syntax.Range);
            celsius=t;
            // Existing export/temperature precedence remains a separate contract.
            if(celsius!=27&&catalog.Cards.Any(c=>!c.ControlConstants.IsEmpty||c.DefaultTemperature&&c.Range.Start!=card.Range.Start))return Fail("conflicting_operating_temperature_profile",card.Range);
        }
        double? gmin=limits.DeviceGminSiemens;
        if(conductances.Count==1){
            var syntax=conductances[0].Parameter.Value;
            var value=ParameterEvaluator.EvaluateValue(catalog,ParameterEvaluator.EvaluateAtTemperature(catalog,celsius),syntax);
            if(value.Value is not {} g||!double.IsFinite(g)||g<0)return Fail("invalid_device_gmin",syntax.Range);
            gmin=g;
        }
        var handled=physical.Select(c=>c.Range.Start).Concat(temperatures.Select(t=>t.Card.Range.Start)).ToImmutableHashSet();
        var reports=physical.SelectMany(c=>c.DeviceOptionReports.Select(range=>new OperatingPointOmission(c.ScopeId,c.Kind,c.Name,"reporting_options_not_selected",range))).ToImmutableArray();
        return new(limits with{TemperatureCelsius=celsius,DeviceGminSiemens=gmin},handled,null){Observations=reports};
    }
    // These producers have real temperature handling and no unconnected junction
    // Gmin companions. Other semiconductor families need their own contracts.
    internal static bool Supports(BridgeResult circuit)=>circuit.Request!.Circuit.Elements.All(e=>
        e is Resistor or Voltage or Current or Capacitor or Inductor or MutualInductance or Vcvs or Vccs or Cccs or Ccvs or BehavioralResistor or Bsim482 or Bsim1 or Vbic);
}
