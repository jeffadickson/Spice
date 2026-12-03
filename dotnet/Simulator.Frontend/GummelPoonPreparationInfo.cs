namespace Simulator.Frontend;
/// <summary>Actual fixed-bias model preparation metadata, not guessed topology or a circuit solve. EffectiveTemperatureKelvin is the queried actual instance operating temperature: explicit TEMP wins, otherwise global ambient plus DTEMP. NominalTemperatureKelvin is the independent model TNOM. Both are kelvin; resistance is ohms and Gmin siemens; every local coordinate is volts.</summary>
public sealed record GummelPoonPreparationInfo(string ModulePath,string ModuleSha256,uint Abi,uint Lineage,string SourcePin,
    string[] NodeNames,uint[] IntrinsicNodes,uint StateSlots,double EffectiveRbOhms,double EffectiveRbmOhms,
    double EffectiveTemperatureKelvin,double NominalTemperatureKelvin,double GminSiemens,string SelectorOrigin);
