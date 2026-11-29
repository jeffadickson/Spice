using Simulator.Client;
namespace Simulator.Frontend;

// A memoryless solve has zero step-doubling error even when the curve between
// endpoints is poorly resolved. Select the runtime's midpoint interpolation
// estimate and prevent a known sinusoid from aliasing an entire trial interval.
internal static class RequestedSourceResolution
{
    internal static TransientConfiguration Prepare(TransientConfiguration options, Circuit circuit)
    {
        if(options.Adaptive!=null || options.Sources==null || circuit.Elements.Any(e=>
            e is not (Resistor or Voltage or Current or Vccs or Vcvs or Cccs or Ccvs or BehavioralVoltage)))return options;
        var frequencies=options.Sources.Select(s=>s.Waveform switch{
            Sine sine when sine.Amplitude!=0=>sine.FrequencyHz,
            DampedSine sine when sine.Amplitude!=0=>sine.FrequencyHz,
            _=>0.0}).Where(f=>f>0).ToArray();
        if(frequencies.Length==0&&!circuit.Elements.Any(e=>e is BehavioralVoltage))return options;
        var ceiling=frequencies.Length==0?options.MaxStepS:Math.Min(options.MaxStepS,1/frequencies.Max()/8);
        // Algebraic B-source correction noise must be smaller than the output
        // estimate. These are separately declared SI bounds, not an implicit
        // conversion between amperes and volts through an assumed load.
        var voltage=options.VoltageAbsoluteTolerance;
        if(circuit.Elements.Any(e=>e is BehavioralVoltage))voltage=Math.Min(voltage??1e-12,1e-12);
        // A real SQRT boundary can need arbitrarily small initial intervals.
        // Let bounded attempts and representable-progress checks decide the
        // attainable floor, rather than imposing a nominal-step ratio.
        var minimum=circuit.Elements.Any(e=>e is BehavioralVoltage)?double.Epsilon:Math.Max(double.Epsilon,ceiling/1e9);
        return options with{MaxStepS=ceiling,RetainAdaptiveMidpoints=true,VoltageAbsoluteTolerance=voltage,
            Adaptive=new AdaptiveOptions(1e-5,1e-7,1e-10,
                minimum,4*options.MaxSteps)};
    }
}
