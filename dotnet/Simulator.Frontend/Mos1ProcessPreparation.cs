namespace Simulator.Frontend;

/// <summary>Nominal-temperature MOS1 process defaults, evaluated once before circuit lowering.</summary>
internal static class Mos1ProcessPreparation
{
    internal sealed record Effective(double Length,double Kp,double Gamma,double Phi,double Threshold);

    // Model/instance precedence and expression scope have already been resolved
    // into values. This adapter shares the existing channel and Meyer Q kernel.
    internal static bool TryDerive(IReadOnlyDictionary<string,double> values,bool pmos,
        double length,double oxidePerArea,out Effective? effective)
    {
        effective=null;
        double V(string name,double fallback)=>values.TryGetValue(name,out var value)?value:fallback;
        var mobility=V("UO",600);var diffusion=V("LD",0);var doping=V("NSUB",0);
        var surfaceStates=V("NSS",0);var gateType=V("TPG",1);
        var leff=length-2*diffusion;
        if(values.Values.Any(v=>!double.IsFinite(v))||mobility<=0||diffusion<0||leff<=0||!double.IsFinite(leff)
            ||surfaceStates<0||gateType is not (-1 or 0 or 1)||V("RSH",0)!=0
            ||values.ContainsKey("NSUB")&&doping<=0)return false;
        var kp=V("KP",oxidePerArea>0?mobility*1e-4*oxidePerArea:2e-5);
        var phi=V("PHI",.6);var gamma=V("GAMMA",0);var threshold=V("VTO",0);
        // cm^-3 -> m^-3, cm^-2 -> m^-2. Keep the existing engine's
        // nominal thermal constants; independent numerical oracles qualify it.
        const double electronCharge=1.6021766208e-19;
        const double thermalVoltage=1.38064852e-23/electronCharge*300.15;
        const double siliconPermittivity=11.7*8.854214871e-12;
        if(values.ContainsKey("NSUB")&&oxidePerArea>0)
        {
            var perCubicMetre=doping*1e6;
            if(doping<=1.45e10||!double.IsFinite(perCubicMetre))return false;
            if(!values.ContainsKey("PHI"))phi=Math.Max(.1,2*thermalVoltage*Math.Log(doping/1.45e10));
            if(!values.ContainsKey("GAMMA"))gamma=Math.Sqrt(2*siliconPermittivity*electronCharge*perCubicMetre)/oxidePerArea;
            if(!values.ContainsKey("VTO"))
            {
                var polarity=pmos?-1d:1d;
                const double nominalKelvin=300.15;
                var bandgap=1.16-7.02e-4*nominalKelvin*nominalKelvin/(nominalKelvin+1108);
                var gateWorkFunction=gateType==0?3.2:3.25+.5*bandgap-polarity*gateType*.5*bandgap;
                var difference=gateWorkFunction-(3.25+.5*bandgap+polarity*.5*phi);
                var flatBand=difference-surfaceStates*1e4*electronCharge/oxidePerArea;
                threshold=flatBand+polarity*(gamma*Math.Sqrt(phi)+phi);
            }
        }
        if(kp<=0||phi<=0||gamma<0||!double.IsFinite(kp)||!double.IsFinite(phi)||!double.IsFinite(gamma)||!double.IsFinite(threshold))return false;
        effective=new(leff,kp,gamma,phi,threshold);return true;
    }
}
