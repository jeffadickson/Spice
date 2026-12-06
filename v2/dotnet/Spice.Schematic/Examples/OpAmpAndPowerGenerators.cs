using Spice.Ir;

namespace Spice.Schematic.Examples;

/// <summary>
/// Clean-room programmatic generator for Op-Amp, Linear Regulator, Switching Converter,
/// Power Semiconductor, Transformer/Magnetics, and Protection circuits (~240 verified circuits).
/// </summary>
internal static class OpAmpAndPowerGenerators
{
    private const string OpAmpSubckt = """
        .SUBCKT OP1P inp inn out
        Rin inp inn 10MEG
        Eol raw 0 inp inn 1e5
        Rp raw p1 1k
        Cp p1 0 15.9u
        Ebuf int 0 p1 0 1
        Ro int out 50
        .ENDS
        """;

    public static void Populate(List<CuratedExampleEntry> list)
    {
        AddOpAmps(list);
        AddLinearRegulators(list);
        AddSwitchingConverters(list);
        AddPowerSemiconductors(list);
        AddTransformersMagnetics(list);
        AddProtectionPowerMgmt(list);
    }

    private static void AddOpAmps(List<CuratedExampleEntry> list)
    {
        // 1. Inverting & Non-Inverting Gain Matrix (12 circuits)
        double[] gains = [1, 2, 5, 10, 20, 50];
        foreach (double g in gains)
        {
            double rf = g * 1000.0;
            double vin = 0.1;
            list.Add(new CuratedExampleEntry(
                $"opamp_1p_inv_g{g:0}", "opamp", $"Inverting 1MHz Op-Amp (Gain -{g:0}x)",
                $"Single-pole 1 MHz op-amp inverting amplifier (Rin=1kΩ, Rf={rf:0}Ω).",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Inverting OpAmp -{g}x
                    V1 in 0 {vin:G4}
                    Rin in inv 1k
                    Rf inv out {rf:G4}
                    X1 0 inv out OP1P
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", -g * vin - 0.05, -g * vin + 0.05,
                Family: "Linear Gain Stages",
                Notes: "Virtual ground at the inverting input gives Av = -Rf/Rin with 180° phase inversion."));

            double nonInvExp = vin * (1.0 + g);
            list.Add(new CuratedExampleEntry(
                $"opamp_1p_noninv_g{1 + g:0}", "opamp", $"Non-Inverting 1MHz Op-Amp (Gain {1 + g:0}x)",
                $"High-input-impedance op-amp amplifier with Av = 1 + Rf/Rg = {1 + g:0}.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Non-Inverting OpAmp {1 + g}x
                    V1 in 0 {vin:G4}
                    Rg inv 0 1k
                    Rf inv out {rf:G4}
                    X1 in inv out OP1P
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", nonInvExp - 0.05, nonInvExp + 0.05,
                Family: "Linear Gain Stages",
                Notes: "High input impedance and non-inverting gain Av = 1 + Rf/Rg; closed-loop BW = GBW / Av."));
        }

        // 2. Closed-Loop Op-Amp AC Bandwidth (GBW trade-off, 6 circuits)
        foreach (double g in gains)
        {
            double rf = g * 1000.0;
            double av = 1.0 + g;
            list.Add(new CuratedExampleEntry(
                $"opamp_gbw_ac_g{av:0}", "opamp", $"Op-Amp Gain-Bandwidth Sweep (Av={av:0}x)",
                $"AC Bode sweep demonstrating f_-3dB = GBW / {av:0} for 1 MHz op-amp.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * OpAmp GBW Av={av}
                    V1 in 0 DC 0 AC 1
                    Rg inv 0 1k
                    Rf inv out {rf:G4}
                    X1 in inv out OP1P
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", av * 0.90, av * 1.05, FreqStartHz: 100.0, FreqStopHz: 1e7,
                Family: "Gain-Bandwidth",
                Notes: "Every 10x increase in closed-loop gain reduces -3 dB bandwidth by 10x along the -20 dB/dec open-loop roll-off."));
        }

        // 3. Summing, Differential & 3-Op-Amp Instrumentation Amplifiers (15 circuits)
        (double Va, double Vb, double Vc, string Tag)[] sums =
        [
            (1.0, 2.0, 0.5, "pos_sum"),
            (2.0, -1.0, 0.5, "mixed_sign"),
            (0.5, 0.5, 0.5, "equal_3ch"),
            (3.0, -2.0, -1.0, "zero_null"),
            (1.5, 0.5, 2.0, "audio_mix")
        ];
        foreach (var s in sums)
        {
            double vExp = -(s.Va + s.Vb + s.Vc);
            list.Add(new CuratedExampleEntry(
                $"opamp_sum3_{s.Tag}", "opamp", $"3-Channel Inverting Summer ({s.Tag})",
                $"Virtual-ground op-amp summing amplifier combining 3 independent voltages.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * 3-ch Summer {s.Tag}
                    Va a 0 {s.Va:G4}
                    Vb b 0 {s.Vb:G4}
                    Vc c 0 {s.Vc:G4}
                    Ra a inv 10k
                    Rb b inv 10k
                    Rc c inv 10k
                    Rf inv out 10k
                    X1 0 inv out OP1P
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", vExp - 0.05, vExp + 0.05,
                Family: "Summing & Instrumentation",
                Notes: "Virtual ground prevents crosstalk between input channels a, b, and c."));
        }

        // 3-Op-Amp Instrumentation Amplifier across Rg gain resistors (5 gains)
        double[] inaRg = [10000, 5000, 2000, 1000, 500];
        foreach (double rg in inaRg)
        {
            // Gain = 1 + 2*R1/Rg with R1=10k, diff stage=1x -> dVin = 0.05V
            double gain = 1.0 + 20000.0 / rg;
            double vExp = 0.05 * gain;
            list.Add(new CuratedExampleEntry(
                $"opamp_ina3_g{gain:0}", "opamp", $"3-Op-Amp Instrumentation Amp (G={gain:0}x)",
                $"High-CMRR 3-op-amp INA with single gain resistor Rg={rg:0}Ω and 2V common-mode.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * 3-OpAmp INA G={gain}
                    Vcm cm 0 2.0
                    Vdiff inp cm 0.05
                    Vref inn cm 0
                    X1 inp n1 o1 OP1P
                    X2 inn n2 o2 OP1P
                    R1a o1 n1 10k
                    Rg n1 n2 {rg:G4}
                    R1b n2 o2 10k
                    Rd1 o2 dm 10k
                    Rd2 dm out 10k
                    Rd3 o1 dp 10k
                    Rd4 dp 0 10k
                    X3 dp dm out OP1P
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", vExp - 0.05, vExp + 0.05,
                Family: "Summing & Instrumentation",
                Notes: "Rejects the 2.0 V common-mode offset while amplifying the 50 mV differential signal by 1 + 2*R1/Rg."));
        }

        // Difference amplifier with common-mode rejection (5 corners)
        (double Vcm, double Vdiff, double Ratio, string Tag)[] diffAmps =
        [
            (5.0, 0.1, 1.0, "cm5v_g1"),
            (5.0, 0.1, 5.0, "cm5v_g5"),
            (10.0, 0.2, 2.0, "cm10v_g2"),
            (-5.0, 0.1, 10.0, "cmneg5v_g10"),
            (3.3, -0.2, 4.0, "cm3v3_neg")
        ];
        foreach (var d in diffAmps)
        {
            double rf = 10000.0 * d.Ratio;
            double vExp = d.Vdiff * d.Ratio;
            list.Add(new CuratedExampleEntry(
                $"opamp_diffamp_{d.Tag}", "opamp", $"Op-Amp Difference Amplifier ({d.Tag})",
                $"Matched-bridge difference stage rejecting Vcm={d.Vcm:G3}V with gain {d.Ratio:G3}x.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Diff Amp {d.Tag}
                    Vcm cm 0 {d.Vcm:G4}
                    Vdp vp cm {d.Vdiff:G4}
                    R1 cm inv 10k
                    R2 inv out {rf:G4}
                    R3 vp noninv 10k
                    R4 noninv 0 {rf:G4}
                    X1 noninv inv out OP1P
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", vExp - 0.05, vExp + 0.05,
                Family: "Summing & Instrumentation",
                Notes: "CMRR depends directly on resistor ratio matching R2/R1 = R4/R3."));
        }

        // 4. Specialty Op-Amp Circuits: TIA, Howland Current Pump, Gyrator, Super-Diode, Integrator, Differentiator (22 circuits)
        double[] tiaCurrents = [1e-6, 10e-6, 50e-6, 100e-6, 500e-6];
        foreach (double ipd in tiaCurrents)
        {
            double vExp = ipd * 10000.0;
            list.Add(new CuratedExampleEntry(
                $"opamp_tia_{ipd * 1e6:0}ua", "opamp", $"Transimpedance Amplifier ({ipd * 1e6:0} µA)",
                $"Photodiode TIA converting {ipd * 1e6:0} µA into {vExp:F3} V across Rf=10kΩ.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * TIA {ipd}
                    Ipd inv 0 {ipd:G4}
                    Rf inv out 10k
                    Cf inv out 10p
                    X1 0 inv out OP1P
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", vExp - 0.02, vExp + 0.02,
                Family: "Specialty Op-Amp",
                Notes: "Holds photodiode at 0 V virtual ground to minimize dark current and junction-capacitance bandwidth loss."));
        }

        // Howland Voltage-Controlled Current Pump (5 load resistances verifying constant current)
        double[] howlandLoads = [100, 220, 470, 1000, 2200];
        foreach (double rl in howlandLoads)
        {
            // Vin=2V, R=1k -> Iout = Vin/R = 2 mA into grounded load Rl => V(out) = 2mA * Rl
            double vExp = 0.002 * rl;
            list.Add(new CuratedExampleEntry(
                $"opamp_howland_rl{rl:0}", "opamp", $"Howland Current Pump (Rload={rl:0}Ω)",
                $"Bidirectional op-amp current source forcing 2.0 mA into grounded load {rl:0}Ω.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Howland current pump Rl={rl}
                    Vin in 0 2.0
                    R1 in vp 1k
                    R2 vo vp 1k
                    R3 0 vn 1k
                    R4 vo vn 1k
                    X1 vp vn vo OP1P
                    Rl vp 0 {rl:G4}
                    Eprobe out 0 vp 0 1
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", vExp - 0.05, vExp + 0.05,
                Family: "Specialty Op-Amp",
                Notes: "Balanced positive and negative feedback yields infinite output impedance with Iload = Vin / R1."));
        }

        // Precision Super-Diode Half-Wave Rectifier (4 DC levels)
        (double Vin, string Tag, double MinV, double MaxV)[] superDiodes =
        [
            (0.05, "50mv_pass", 0.04, 0.06),
            (0.50, "500mv_pass", 0.48, 0.52),
            (2.00, "2v_pass", 1.97, 2.03),
            (-1.0, "neg_block", -0.05, 0.05)
        ];
        foreach (var sd in superDiodes)
        {
            list.Add(new CuratedExampleEntry(
                $"opamp_superdiode_{sd.Tag}", "opamp", $"Precision Super-Diode Rectifier ({sd.Tag})",
                $"Active diode inside op-amp feedback loop eliminating 0.7V Vf deadzone.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Super diode {sd.Tag}
                    V1 in 0 {sd.Vin:G4}
                    X1 in out vo OP1P
                    D1 vo out D1N4148
                    Rl out 0 10k
                    .MODEL D1N4148 D(IS=2.52n RS=0.568 N=1.752)
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", sd.MinV, sd.MaxV,
                Family: "Specialty Op-Amp",
                Notes: "Op-amp open-loop gain divides the diode Vf drop by Aol (~10^5), accurately rectifying millivolt signals."));
        }

        // Antoniou Gyrator Simulated Inductor AC Resonance (4 frequencies)
        double[] gyrC = [1e-9, 4.7e-9, 10e-9, 47e-9];
        foreach (double cg in gyrC)
        {
            // Simulated L = R1*R3*R5*C / R2 = 1k*1k*1k*C/1k = 1e6*C
            double lSim = 1e6 * cg;
            double fRes = 1.0 / (2.0 * Math.PI * Math.Sqrt(lSim * 10e-9));
            list.Add(new CuratedExampleEntry(
                $"opamp_gyrator_c{cg * 1e9:G3}n", "opamp", $"Antoniou Gyrator Inductor ({lSim * 1e3:G3} mH)",
                $"2-op-amp active gyrator synthesizing L={lSim * 1e3:G3} mH resonating with 10 nF.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Antoniou Gyrator L={lSim}H
                    V1 src 0 DC 0 AC 1
                    Rs src out 1k
                    Ctank out 0 10n
                    R1 out n2 1k
                    R2 n2 n3 1k
                    R3 n3 n4 1k
                    C4 n4 n5 {cg:G4}
                    R5 n5 0 1k
                    X1 out n3 n2 OP1P
                    X2 n5 n3 n4 OP1P
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", 0.10, 1.5, FreqStartHz: Math.Max(10.0, fRes / 10.0), FreqStopHz: fRes * 10.0,
                Family: "Specialty Op-Amp",
                Notes: "Synthesizes bulky high-Q inductors on-chip using only resistors, a capacitor, and two op-amps."));
        }

        // Practical Op-Amp Integrator & Differentiator Transient (4 circuits)
        double[] intRates = [1e-3, 2e-3];
        foreach (double tau in intRates)
        {
            double c = tau / 10000.0;
            list.Add(new CuratedExampleEntry(
                $"opamp_integrator_t{tau * 1e3:0}ms", "opamp", $"Miller Op-Amp Integrator (tau={tau * 1e3:0} ms)",
                $"Inverting active integrator ramping linearly on a +1V step.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * Miller Integrator tau={tau}
                    V1 in 0 PULSE(0 1 0 1u 1u 5m 10m)
                    Rin in inv 10k
                    Cf inv out {c:G4}
                    Rdc inv out 1meg
                    X1 0 inv out OP1P
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", -2.5, -0.3, StepS: 20e-6, StopS: 2e-3, CheckLiveEquivalence: true,
                Family: "Integrators & Differentiators",
                Notes: "Slope dVout/dt = -Vin/(R*C); parallel 1 MΩ resistor stabilizes DC bias against input offset."));
        }
        double[] diffFreqs = [500, 2000];
        foreach (double f in diffFreqs)
        {
            list.Add(new CuratedExampleEntry(
                $"opamp_diff_ac_{f:0}hz", "opamp", $"Practical Op-Amp Differentiator ({f:0} Hz)",
                $"Band-limited active differentiator rising +20 dB/dec across audio band.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Practical Differentiator {f}Hz
                    V1 in 0 DC 0 AC 0.1
                    Rs in n1 100
                    Cin n1 inv 100n
                    Rf inv out 10k
                    Cf inv out 1n
                    X1 0 inv out OP1P
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", 0.2, 15.0, FreqStartHz: f / 10.0, FreqStopHz: f * 20.0,
                Family: "Integrators & Differentiators",
                Notes: "Series Rs and feedback Cf roll off high-frequency gain to prevent noise amplification and instability."));
        }
    }

    private static void AddLinearRegulators(List<CuratedExampleEntry> list)
    {
        // 1. Zener + Emitter-Follower Series-Pass Regulators (10 circuits)
        (double Vz, double Vin, double Rload, string Tag)[] zPass =
        [
            (3.9, 9.0, 100, "3v3_100ohm"),
            (3.9, 9.0, 50, "3v3_50ohm"),
            (5.6, 12.0, 100, "5v_100ohm"),
            (5.6, 12.0, 47, "5v_47ohm"),
            (5.6, 18.0, 100, "5v_hi_vin"),
            (9.7, 15.0, 200, "9v_200ohm"),
            (12.7, 20.0, 200, "12v_200ohm"),
            (12.7, 24.0, 100, "12v_100ohm"),
            (15.7, 24.0, 300, "15v_300ohm"),
            (15.7, 30.0, 150, "15v_150ohm")
        ];
        foreach (var r in zPass)
        {
            double vExp = r.Vz - 0.7;
            list.Add(new CuratedExampleEntry(
                $"linreg_zpass_{r.Tag}", "linear_regulators", $"Zener Emitter-Follower Regulator ({r.Tag})",
                $"BJT-boosted Zener series regulator delivering ~{vExp:F1}V into {r.Rload:0}Ω.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Zener Pass Regulator {r.Tag}
                    V1 in 0 {r.Vin:G4}
                    Rb in b 1k
                    Dz 0 b DZMOD
                    Q1 in b out Q2N2222
                    Rl out 0 {r.Rload:G4}
                    .MODEL DZMOD D(IS=1e-12 RS=4 N=1.2 BV={r.Vz:G4} IBV=5m)
                    .MODEL Q2N2222 NPN(IS=1.434e-14 BF=200 VAF=74)
                    .end
                    """),
                "V(out)", vExp - 0.45, vExp + 0.45,
                Family: "Series-Pass BJT",
                Notes: "Transistor buffers the Zener reference so load current is reduced by factor beta at the Zener diode."));
        }

        // 2. Op-Amp Feedback Precision LDO Regulators (12 rail x load corners)
        (double Vout, double Vin, double Rl, string Tag)[] ldos =
        [
            (1.8, 5.0, 50, "1v8_36ma"),
            (1.8, 3.3, 100, "1v8_lowdo"),
            (2.5, 5.0, 50, "2v5_50ma"),
            (3.3, 5.0, 33, "3v3_100ma"),
            (3.3, 12.0, 100, "3v3_12vin"),
            (5.0, 7.0, 50, "5v_100ma"),
            (5.0, 12.0, 25, "5v_200ma"),
            (5.0, 24.0, 100, "5v_24vin"),
            (9.0, 12.0, 100, "9v_90ma"),
            (12.0, 15.0, 100, "12v_120ma"),
            (12.0, 24.0, 60, "12v_200ma"),
            (15.0, 20.0, 150, "15v_100ma")
        ];
        foreach (var l in ldos)
        {
            // Vref = 1.25V, Rbot = 10k, Rtop = 10k * (Vout/1.25 - 1)
            double rTop = 10000.0 * (l.Vout / 1.25 - 1.0);
            list.Add(new CuratedExampleEntry(
                $"linreg_opamp_ldo_{l.Tag}", "linear_regulators", $"Feedback Precision LDO ({l.Vout:G3}V {l.Tag})",
                $"Error-amp controlled NPN pass regulator targeting {l.Vout:G3}V from {l.Vin:G3}V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * OpAmp LDO {l.Tag}
                    Vin in 0 {l.Vin:G4}
                    Vref ref 0 1.25
                    Xerr ref fb g OP1P
                    Qpass in g out QTIP
                    Rtop out fb {rTop:G5}
                    Rbot fb 0 10k
                    Rl out 0 {l.Rl:G4}
                    .MODEL QTIP NPN(IS=1e-12 BF=100 VAF=100)
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", l.Vout - 0.05, l.Vout + 0.05,
                Family: "Closed-Loop LDO",
                Notes: "Op-amp feedback holds V(fb)=1.25V so V(out)=1.25*(1 + Rtop/Rbot) independent of Vbe and load."));
        }

        // 3. Capacitor Multiplier Active Ripple Filter (6 AC PSRR circuits)
        double[] cmulCaps = [10e-6, 47e-6, 100e-6, 220e-6, 470e-6, 1000e-6];
        foreach (double cm in cmulCaps)
        {
            list.Add(new CuratedExampleEntry(
                $"linreg_capmult_{cm * 1e6:0}u", "linear_regulators", $"Active Capacitor Multiplier ({cm * 1e6:0} µF)",
                $"BJT capacitance multiplier rejecting 120 Hz supply ripple by >40 dB.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Capacitor Multiplier {cm}
                    Vin in 0 DC 15 AC 1
                    Rb in b 2.2k
                    Cb b 0 {cm:G4}
                    Q1 in b out Q2N2222
                    Rl out 0 100
                    .MODEL Q2N2222 NPN(IS=1.434e-14 BF=200 VAF=74)
                    .end
                    """),
                "V(out)", 0.001, 0.99, FreqStartHz: 1.0, FreqStopHz: 1e4,
                Family: "Ripple Rejection",
                Notes: "Multiplies effective filter capacitance seen by the load by beta while keeping low dropout (~1 V)."));
        }

        // 4. Shunt Op-Amp Regulator & Dual-Tracking Negative Rail & Precision Reference Buffers (12 circuits)
        double[] negRails = [3.3, 5.0, 9.0, 12.0, 15.0];
        foreach (double vn in negRails)
        {
            list.Add(new CuratedExampleEntry(
                $"linreg_tracking_neg_{vn:G3}v", "linear_regulators", $"Dual-Tracking Negative Rail (-{vn:G3}V)",
                $"Inverting tracking regulator mirroring +{vn:G3}V rail to -{vn:G3}V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Tracking Negative Rail -{vn}V
                    Vpos pos 0 {vn:G4}
                    R1 pos inv 10k
                    R2 inv out 10k
                    X1 0 inv out OP1P
                    Rl out 0 1k
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", -vn - 0.05, -vn + 0.05,
                Family: "Tracking & Shunt",
                Notes: "Ensures symmetric +/- analog supply rails track identically during power-up and thermal drift."));
        }

        double[] shuntV = [2.5, 3.3, 5.0, 10.0];
        foreach (double vs in shuntV)
        {
            double rTop = 10000.0 * (vs / 1.25 - 1.0);
            list.Add(new CuratedExampleEntry(
                $"linreg_tl431_shunt_{vs:G3}v", "linear_regulators", $"TL431-Style Programmable Shunt ({vs:G3}V)",
                $"Closed-loop shunt regulator holding V(out)={vs:G3}V across 1kΩ load.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Programmable Shunt {vs}V
                    Vin in 0 {vs + 6.0:G4}
                    Rs in out 220
                    Vref ref 0 1.25
                    Rtop out fb {rTop:G5}
                    Rbot fb 0 10k
                    Xerr fb ref g OP1P
                    Qsh out g 0 Q2N2222
                    Rl out 0 1k
                    .MODEL Q2N2222 NPN(IS=1.434e-14 BF=200 VAF=74)
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", vs - 0.05, vs + 0.05,
                Family: "Tracking & Shunt",
                Notes: "Sinks excess current from Rs to maintain V(out) = 1.25*(1 + Rtop/Rbot) like a TL431."));
        }

        double[] refBufV = [1.25, 2.048, 4.096];
        foreach (double vr in refBufV)
        {
            list.Add(new CuratedExampleEntry(
                $"linreg_vref_buf_{vr * 1000:0}mv", "linear_regulators", $"Precision ADC Reference Buffer ({vr:F3}V)",
                $"Unity-gain buffered precision voltage reference driving 500Ω ADC load.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Vref Buffer {vr}V
                    Vref ref 0 {vr:G5}
                    X1 ref out out OP1P
                    Rl out 0 500
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", vr - 0.01, vr + 0.01,
                Family: "Tracking & Shunt",
                Notes: "Isolates precision bandgap reference from dynamic ADC sampling kicks."));
        }
    }

    private static void AddSwitchingConverters(List<CuratedExampleEntry> list)
    {
        // 1. Open-Loop Buck Converters across Duty Cycles (10%..90%, 9 transient circuits)
        double[] buckDuties = [0.20, 0.25, 0.33, 0.42, 0.50, 0.60, 0.67, 0.75, 0.85];
        foreach (double d in buckDuties)
        {
            double vExp = 12.0 * d;
            double pw = d * 20e-6; // 50 kHz
            list.Add(new CuratedExampleEntry(
                $"smps_buck_d{d * 100:0}", "switching_converters", $"Synchronous Buck Converter (D={d * 100:0}%)",
                $"12V 50kHz Buck averaging to {vExp:F2}V across L=100µH, C=47µF, R=10Ω.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * Buck D={d}
                    Vsw sw 0 PULSE(0 12 0 100n 100n {pw:G4} 20u)
                    Rsw sw n1 0.1
                    L1 n1 out 100u
                    Resr out c1 0.05
                    C1 c1 0 47u
                    Rl out 0 10
                    .end
                    """),
                "V(out)", vExp * 0.75, vExp * 1.25, StepS: 2e-6, StopS: 2.5e-3, CheckLiveEquivalence: true,
                Family: "Buck Converters",
                Notes: "Continuous-conduction ideal Buck obeys Vout = D * Vin; ripple depends on L, C, ESR, and fsw."));
        }

        // 2. Async Diode-Freewheeling Buck Converters (6 circuits)
        (double Vin, double D, double Rl, string Tag)[] asyncBucks =
        [
            (12, 0.45, 10, "12v_5v"),
            (24, 0.50, 15, "24v_12v"),
            (24, 0.25, 10, "24v_6v"),
            (15, 0.35, 12, "15v_5v"),
            (18, 0.60, 15, "18v_10v"),
            (48, 0.25, 20, "48v_12v")
        ];
        foreach (var b in asyncBucks)
        {
            double pw = b.D * 20e-6;
            double vNom = b.Vin * b.D;
            list.Add(new CuratedExampleEntry(
                $"smps_async_buck_{b.Tag}", "switching_converters", $"Async Buck with Catch Diode ({b.Tag})",
                $"{b.Vin:0}V switch + Schottky catch diode buck stage (D={b.D * 100:0}%).",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * Async Buck {b.Tag}
                    Vin in 0 {b.Vin:G4}
                    Vdrv drv 0 PULSE(0 5 0 100n 100n {pw:G4} 20u)
                    S1 in sw drv 0 SWM
                    D1 0 sw D1N5819
                    L1 sw out 220u
                    C1 out 0 47u
                    Rl out 0 {b.Rl:G4}
                    .MODEL SWM SW(VT=2.5 VH=0.1 RON=0.1 ROFF=1MEG)
                    .MODEL D1N5819 D(IS=31.7u RS=0.05 N=1.25)
                    .end
                    """),
                "V(out)", vNom * 0.55, vNom * 1.25, StepS: 2e-6, StopS: 2.5e-3,
                Family: "Buck Converters",
                Notes: "Schottky catch diode D1 freewheels inductor current during the switch OFF interval."));
        }

        // 3. Boost Step-Up Converters (8 circuits)
        (double Vin, double D, string Tag)[] boosts =
        [
            (5.0, 0.30, "5v_d30"),
            (5.0, 0.50, "5v_d50"),
            (5.0, 0.65, "5v_d65"),
            (3.3, 0.40, "3v3_d40"),
            (3.3, 0.60, "3v3_d60"),
            (12.0, 0.40, "12v_d40"),
            (12.0, 0.50, "12v_d50"),
            (9.0, 0.45, "9v_d45")
        ];
        foreach (var bs in boosts)
        {
            double pw = bs.D * 20e-6;
            double ideal = bs.Vin / (1.0 - bs.D);
            list.Add(new CuratedExampleEntry(
                $"smps_boost_{bs.Tag}", "switching_converters", $"Boost Step-Up Converter ({bs.Tag})",
                $"Inductive Boost stepping {bs.Vin:G3}V up toward {ideal:F1}V at D={bs.D * 100:0}%.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * Boost {bs.Tag}
                    Vin in 0 {bs.Vin:G4}
                    L1 in sw 150u
                    Vdrv drv 0 PULSE(0 5 0 100n 100n {pw:G4} 20u)
                    S1 sw 0 drv 0 SWM
                    D1 sw out D1N5819
                    C1 out 0 47u
                    Rl out 0 100
                    .MODEL SWM SW(VT=2.5 VH=0.1 RON=0.1 ROFF=1MEG)
                    .MODEL D1N5819 D(IS=31.7u RS=0.05 N=1.25)
                    .end
                    """),
                "V(out)", bs.Vin * 1.05, ideal * 1.35, StepS: 2e-6, StopS: 2.5e-3,
                Family: "Boost & Buck-Boost",
                Notes: "CCM ideal conversion ratio Vout/Vin = 1/(1-D); inductor boosts voltage above Vin when switch opens."));
        }

        // 4. Inverting Buck-Boost Converters (6 circuits)
        (double Vin, double D, string Tag)[] buckBoosts =
        [
            (12.0, 0.35, "12v_d35"),
            (12.0, 0.50, "12v_d50"),
            (5.0, 0.50, "5v_d50"),
            (9.0, 0.45, "9v_d45"),
            (15.0, 0.40, "15v_d40"),
            (5.0, 0.60, "5v_d60")
        ];
        foreach (var bb in buckBoosts)
        {
            double pw = bb.D * 20e-6;
            double ideal = -bb.Vin * bb.D / (1.0 - bb.D);
            list.Add(new CuratedExampleEntry(
                $"smps_buckboost_{bb.Tag}", "switching_converters", $"Inverting Buck-Boost ({bb.Tag})",
                $"Generates negative output rail ~{ideal:F1}V from +{bb.Vin:G3}V input.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * Buck-Boost {bb.Tag}
                    Vin in 0 {bb.Vin:G4}
                    Vdrv drv 0 PULSE(0 5 0 100n 100n {pw:G4} 20u)
                    S1 in sw drv 0 SWM
                    L1 sw 0 150u
                    D1 out sw D1N5819
                    C1 out 0 47u
                    Rl out 0 100
                    .MODEL SWM SW(VT=2.5 VH=0.1 RON=0.1 ROFF=1MEG)
                    .MODEL D1N5819 D(IS=31.7u RS=0.05 N=1.25)
                    .end
                    """),
                "V(out)", ideal * 1.85, -0.5, StepS: 2e-6, StopS: 2.5e-3,
                Family: "Boost & Buck-Boost",
                Notes: "Inverts polarity with ideal gain -D/(1-D), enabling negative rails from a single positive battery."));
        }

        // 5. Switched-Capacitor Charge Pumps (Inverting & Doubling, 8 circuits)
        double[] cpVin = [3.3, 5.0, 9.0, 12.0];
        foreach (double vin in cpVin)
        {
            list.Add(new CuratedExampleEntry(
                $"smps_chargepump_inv_{vin:G3}v", "switching_converters", $"Switched-Cap Inverter (-{vin:G3}V)",
                $"Inductorless ICL7660-style charge pump inverting +{vin:G3}V to ~-{vin:G3}V.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * Charge Pump Inverter {vin}V
                    Vclk clk 0 PULSE(0 {vin:G4} 0 50n 50n 5u 10u)
                    Cfly clk mid 10u
                    D1 mid 0 D1N5819
                    D2 out mid D1N5819
                    Cout out 0 22u
                    Rl out 0 5k
                    .MODEL D1N5819 D(IS=31.7u RS=0.05 N=1.25)
                    .end
                    """),
                "V(out)", -vin * 1.05, -vin * 0.45, StepS: 1e-6, StopS: 1.5e-3,
                Family: "Charge Pumps",
                Notes: "Flying capacitor transfers charge below ground every clock cycle without any magnetic inductor."));

            list.Add(new CuratedExampleEntry(
                $"smps_chargepump_2x_{vin:G3}v", "switching_converters", $"Switched-Cap Voltage Doubler ({vin:G3}V->~{2 * vin:G3}V)",
                $"Dickson charge pump stage doubling +{vin:G3}V rail.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * Charge Pump Doubler {vin}V
                    Vin in 0 {vin:G4}
                    Vclk clk 0 PULSE(0 {vin:G4} 0 50n 50n 5u 10u)
                    D1 in mid D1N5819
                    Cfly clk mid 10u
                    D2 mid out D1N5819
                    Cout out 0 22u
                    Rl out 0 5k
                    .MODEL D1N5819 D(IS=31.7u RS=0.05 N=1.25)
                    .end
                    """),
                "V(out)", vin * 1.25, vin * 2.05, StepS: 1e-6, StopS: 1.5e-3,
                Family: "Charge Pumps",
                Notes: "Used for MOSFET high-side gate bootstrap supplies and LCD bias rails."));
        }

        // 6. LC Output Filter & Flyback Coupled-Inductor Stages (8 circuits)
        double[] lcFilterFreqs = [10e3, 50e3, 100e3, 500e3];
        foreach (double fsw in lcFilterFreqs)
        {
            list.Add(new CuratedExampleEntry(
                $"smps_lc_filter_{fsw / 1e3:0}khz", "switching_converters", $"SMPS Output LC Filter ({fsw / 1e3:0} kHz)",
                $"AC ripple attenuation of L=47µH, C=100µF (ESR=30mΩ) Buck output filter.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * SMPS LC Filter {fsw}Hz
                    V1 sw 0 DC 0 AC 1
                    L1 sw n1 47u
                    Rdcr n1 out 0.05
                    Resr out c1 0.03
                    C1 c1 0 100u
                    Rl out 0 5
                    .end
                    """),
                "V(out)", 0.95, 5.0, FreqStartHz: 100.0, FreqStopHz: fsw * 2.0,
                Family: "SMPS Filters",
                Notes: "ESR creates an output-filter zero fz = 1/(2*pi*ESR*C) that limits high-frequency attenuation but adds phase boost."));
        }
        (double K, double Lsec, string Tag)[] flybacks =
        [
            (0.98, 100e-6, "1to1_iso"),
            (0.98, 25e-6, "2to1_stepdn"),
            (0.98, 400e-6, "1to2_stepup"),
            (0.95, 100e-6, "leakage_k95")
        ];
        foreach (var fb in flybacks)
        {
            list.Add(new CuratedExampleEntry(
                $"smps_flyback_{fb.Tag}", "switching_converters", $"Isolated Flyback Stage ({fb.Tag})",
                $"Coupled-inductor flyback energy transfer (K={fb.K:F2}) with output diode clamp.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * Flyback {fb.Tag}
                    Vin in 0 24
                    Vdrv drv 0 PULSE(0 5 0 100n 100n 6u 20u)
                    Lpri in sw 100u
                    S1 sw 0 drv 0 SWM
                    Lsec 0 sec {fb.Lsec:G4}
                    K1 Lpri Lsec {fb.K:G4}
                    D1 sec out D1N5819
                    C1 out 0 22u
                    Rl out 0 200
                    .MODEL SWM SW(VT=2.5 VH=0.1 RON=0.2 ROFF=1MEG)
                    .MODEL D1N5819 D(IS=31.7u RS=0.05 N=1.25)
                    .end
                    """),
                "V(out)", 1.0, 80.0, StepS: 1e-6, StopS: 1e-3,
                Family: "Isolated Topologies",
                Notes: "Stores energy in the primary magnetizing inductance during switch ON and delivers it through Lsec during OFF."));
        }
    }

    private static void AddPowerSemiconductors(List<CuratedExampleEntry> list)
    {
        // 1. Power VDMOS Switching Legs with Gate Resistor Tuning (10 circuits)
        double[] rgates = [2.2, 10, 47, 100, 470];
        foreach (double rg in rgates)
        {
            list.Add(new CuratedExampleEntry(
                $"pwr_vdmos_rg{rg:G3}", "power_semiconductors", $"Power VDMOS Gate Drive (Rg={rg:G3}Ω)",
                $"48V inductive/resistive VDMOS low-side switching with gate resistor Rg={rg:G3}Ω.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * VDMOS Rg={rg}
                    Vbus bus 0 48
                    Rload bus d 10
                    Vdrv drv 0 PULSE(0 12 2u 100n 100n 10u 25u)
                    Rg drv g {rg:G4}
                    M1 d g 0 0 VDM1
                    Eprobe out 0 d 0 1
                    .MODEL VDM1 VDMOS(VTO=3.0 KP=12 RD=0.04 RS=0.02 RG=1.5 CGS=1n CGDMAX=800p CGDMIN=50p)
                    .end
                    """),
                "V(out)", -1.0, 50.0, StepS: 200e-9, StopS: 20e-6, CheckLiveEquivalence: true,
                Family: "Power VDMOS",
                Notes: "Larger gate resistance slows dV/dt (lower EMI) at the cost of higher Miller-plateau switching loss."));

            list.Add(new CuratedExampleEntry(
                $"pwr_vdmos_dc_rg{rg:G3}", "power_semiconductors", $"Power VDMOS Rds(on) Static Drop (Rg={rg:G3}Ω)",
                $"Static conduction drop of native VDMOS power FET at 4.8A drain current.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * VDMOS static {rg}
                    Vbus bus 0 48
                    Rload bus out 10
                    Vg g 0 12
                    M1 out g 0 0 VDM1
                    .MODEL VDM1 VDMOS(VTO=3.0 KP=12 RD=0.04 RS=0.02)
                    .end
                    """),
                "V(out)", 0.1, 2.5, NgspiceComparable: false,
                Family: "Power VDMOS",
                Notes: "Native Spice V2 VDMOS models nonlinear Miller capacitance Cgd, body diode, and low Rds(on)."));
        }

        // 2. Hefner-Style Power IGBT High-Voltage Switching (8 circuits)
        double[] igbtBus = [100, 200, 300, 400];
        foreach (double vb in igbtBus)
        {
            list.Add(new CuratedExampleEntry(
                $"pwr_igbt_on_{vb:0}v", "power_semiconductors", $"Power IGBT Saturation Drop ({vb:0}V Bus)",
                $"Native Hefner-style NIGBT conduction Vce(sat) on a {vb:0}V DC link.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * IGBT ON {vb}V
                    Vbus bus 0 {vb:G4}
                    Rload bus out 20
                    Vg g 0 15
                    Z1 out g 0 IGBT600
                    .MODEL IGBT600 NIGBT(VTO=4.5 KP=20 VCE_KNEE=1.1 RC_ON=0.08 BETA_PNP=0.4 TAU=250n BV=650)
                    .end
                    """),
                "V(out)", 0.8, 12.0, NgspiceComparable: false,
                Family: "Power IGBT",
                Notes: "Bipolar conductivity modulation keeps Vce(sat) low (~1.5-3 V) even at high DC-link voltages."));

            list.Add(new CuratedExampleEntry(
                $"pwr_igbt_tran_{vb:0}v", "power_semiconductors", $"Power IGBT Turn-Off Tail ({vb:0}V Bus)",
                $"Transient switching of native NIGBT showing carrier-lifetime tail ODE.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * IGBT Transient {vb}V
                    Vbus bus 0 {vb:G4}
                    Rload bus out 20
                    Vg g 0 PULSE(0 15 2u 100n 100n 6u 20u)
                    Z1 out g 0 IGBT600
                    .MODEL IGBT600 NIGBT(VTO=4.5 KP=20 VCE_KNEE=1.1 RC_ON=0.08 BETA_PNP=0.4 TAU=300n BV=650)
                    .end
                    """),
                "V(out)", 0.5, vb + 5.0, NgspiceComparable: false, StepS: 200e-9, StopS: 15e-6,
                Family: "Power IGBT",
                Notes: "Minority-carrier recombination lifetime TAU governs the IGBT turn-off current tail."));
        }

        // 3. Native SCR & TRIAC Regenerative Latching & Phase Control (9 circuits)
        double[] scrV = [24, 48, 100, 120, 200];
        foreach (double vs in scrV)
        {
            list.Add(new CuratedExampleEntry(
                $"pwr_scr_latch_{vs:0}v", "power_semiconductors", $"SCR Gate-Triggered Latch ({vs:0}V)",
                $"Native thyristor triggered by 5µs gate pulse and remaining latched at {vs:0}V.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * SCR Latch {vs}V
                    Vbus bus 0 {vs:G4}
                    Rload bus out 50
                    Vg g 0 PULSE(0 5 5u 0.5u 0.5u 10u 200u)
                    Rg g gate 100
                    Z1 out gate 0 S2N5060
                    .MODEL S2N5060 SCR(VTM=0.9 RTM=0.05 IGT=5m VGT=0.7 RGK=100 IH=15m VBO=400 VBR=400 TON=0.5u CAK=20p)
                    .end
                    """),
                "V(out)", 0.5, 10.0, NgspiceComparable: false, StepS: 1e-6, StopS: 30e-6,
                Family: "Thyristors (SCR/TRIAC)",
                Notes: "Once anode current exceeds holding current IH, the SCR stays latched ON even after gate drive returns to 0V."));
        }
        double[] triacDelays = [1e-3, 2e-3, 4e-3, 6e-3];
        foreach (double td in triacDelays)
        {
            list.Add(new CuratedExampleEntry(
                $"pwr_triac_dimmer_{td * 1e3:0}ms", "power_semiconductors", $"TRIAC AC Phase-Angle Dimmer (td={td * 1e3:0} ms)",
                $"60Hz AC dimmer firing bidirectional native TRIAC at delay {td * 1e3:0} ms.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * TRIAC Dimmer td={td}
                    Vac ac 0 SIN(0 120 60)
                    Rload ac out 100
                    Vg g 0 PULSE(0 5 {td:G4} 10u 10u 500u 8.33m)
                    Rg g gate 100
                    Z1 out gate 0 BT136
                    .MODEL BT136 TRIAC(VTM=1.0 RTM=0.05 IGT=5m VGT=0.8 RGK=100 IH=15m VBO=600 TON=0.5u CAK=30p)
                    .end
                    """),
                "V(out)", -130.0, 130.0, NgspiceComparable: false, StepS: 100e-6, StopS: 16e-3,
                Family: "Thyristors (SCR/TRIAC)",
                Notes: "Fires on both positive and negative AC half-cycles and commutates naturally at each zero crossing."));
        }

        // 4. RC & RCD Snubber Damping Networks (8 circuits)
        double[] rsnub = [10, 22, 47, 100];
        foreach (double rs in rsnub)
        {
            list.Add(new CuratedExampleEntry(
                $"pwr_rc_snubber_r{rs:0}", "power_semiconductors", $"RC Inductive Switch Snubber (R={rs:0}Ω)",
                $"Suppressing LC drain ringing across a 10µH stray inductance with R={rs:0}Ω, C=10nF.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * RC Snubber R={rs}
                    V1 in 0 PULSE(0 48 0 100n 100n 20u 40u)
                    Lstray in out 10u
                    Cpar out 0 1n
                    Rsn out sn {rs:G4}
                    Csn sn 0 10n
                    Rl out 0 1k
                    .end
                    """),
                "V(out)", 35.0, 65.0, StepS: 100e-9, StopS: 15e-6, CheckLiveEquivalence: true,
                Family: "Snubbers & Clamps",
                Notes: "Choosing Rsn ~= sqrt(Lstray/Cpar) critically damps drain ringing without excessive snubber power loss."));

            list.Add(new CuratedExampleEntry(
                $"pwr_rcd_clamp_r{rs:0}", "power_semiconductors", $"RCD Flyback Voltage Clamp (R={rs * 10:0}Ω)",
                $"Diode-RC clamp limiting inductive kickback voltage spike.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * RCD Clamp {rs}
                    V1 in 0 PULSE(0 24 0 100n 100n 10u 20u)
                    Llk in out 20u
                    Dcl out cl D1N4148
                    Rcl cl 0 {rs * 10:G4}
                    Ccl cl 0 47n
                    Rl out 0 200
                    .MODEL D1N4148 D(IS=2.52n RS=0.568 N=1.752)
                    .end
                    """),
                "V(out)", -5.0, 45.0, StepS: 100e-9, StopS: 8e-6,
                Family: "Snubbers & Clamps",
                Notes: "Captures leakage-inductance spike energy into Ccl and bleeds it safely through Rcl."));
        }
    }

    private static void AddTransformersMagnetics(List<CuratedExampleEntry> list)
    {
        // 1. Coupled Ideal & Lossy Transformers across Turns Ratios (10 AC circuits)
        (double Ratio, double K, string Tag)[] xfmrs =
        [
            (1.0, 0.999, "1to1_iso"),
            (0.5, 0.999, "2to1_stepdn"),
            (0.2, 0.999, "5to1_stepdn"),
            (0.1, 0.999, "10to1_stepdn"),
            (2.0, 0.999, "1to2_stepup"),
            (5.0, 0.999, "1to5_stepup"),
            (10.0, 0.999, "1to10_stepup"),
            (1.0, 0.95, "1to1_k95"),
            (2.0, 0.90, "1to2_k90"),
            (0.5, 0.98, "2to1_k98")
        ];
        foreach (var x in xfmrs)
        {
            double lPri = 10e-3;
            double lSec = lPri * x.Ratio * x.Ratio;
            list.Add(new CuratedExampleEntry(
                $"mag_xfmr_{x.Tag}", "transformers_magnetics", $"Coupled Transformer ({x.Tag})",
                $"Mutual-inductance transformer (N2/N1={x.Ratio:G3}, K={x.K:G4}) AC transfer.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Transformer {x.Tag}
                    V1 in 0 DC 0 AC 1
                    Rp in p1 0.5
                    L1 p1 0 {lPri:G4}
                    L2 out 0 {lSec:G4}
                    K1 L1 L2 {x.K:G4}
                    Rl out 0 10k
                    .end
                    """),
                "V(out)", x.Ratio * x.K * 0.85, x.Ratio * 1.15, FreqStartHz: 1e3, FreqStopHz: 1e5,
                Family: "Coupled Transformers",
                Notes: "Voltage ratio scales as sqrt(L2/L1) = N2/N1; coupling K < 1 introduces leakage inductance."));
        }

        // 2. 3-Winding Multi-Output & Center-Tapped Transformers (8 circuits)
        double[] ctLoads = [100, 470, 1000, 4700];
        foreach (double rl in ctLoads)
        {
            list.Add(new CuratedExampleEntry(
                $"mag_ct_rect_rl{rl:0}", "transformers_magnetics", $"Center-Tapped Full-Wave Rectifier (Rl={rl:0}Ω)",
                $"3-winding coupled transformer driving dual-diode full-wave rectifier.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * Center-tapped rectifier Rl={rl}
                    V1 in 0 SIN(0 12 1k)
                    Rp in p1 0.5
                    Lpri p1 0 10m
                    Lsec1 s1 0 10m
                    Lsec2 0 s2 10m
                    K1 Lpri Lsec1 Lsec2 0.995
                    D1 s1 out D1N5819
                    D2 s2 out D1N5819
                    C1 out 0 47u
                    Rl out 0 {rl:G4}
                    .MODEL D1N5819 D(IS=31.7u RS=0.05 N=1.25)
                    .end
                    """),
                "V(out)", 7.0, 14.5, StepS: 20e-6, StopS: 3e-3,
                Family: "Multi-Winding",
                Notes: "Only one diode drop per half-cycle compared to two in a full bridge."));

            list.Add(new CuratedExampleEntry(
                $"mag_3wind_ac_rl{rl:0}", "transformers_magnetics", $"3-Winding Transformer AC Ratio (Rl={rl:0}Ω)",
                $"Multi-winding K1 L1 L2 L3 pairwise coupled AC transfer.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * 3-winding AC Rl={rl}
                    V1 in 0 DC 0 AC 1
                    Rp in p1 0.5
                    L1 p1 0 10m
                    L2 s1 0 10m
                    L3 out 0 2.5m
                    K1 L1 L2 L3 0.995
                    R1 s1 0 1k
                    Rl out 0 {rl:G4}
                    .end
                    """),
                "V(out)", 0.40, 0.55, FreqStartHz: 1e3, FreqStopHz: 1e5,
                Family: "Multi-Winding",
                Notes: "Winding L3 (2.5 mH vs 10 mH) steps voltage down by sqrt(2.5/10) = 0.5x."));
        }

        // 3. Common-Mode Choke Differential vs Common-Mode Rejection (6 AC circuits)
        double[] cmInd = [100e-6, 470e-6, 2.2e-3];
        foreach (double lm in cmInd)
        {
            list.Add(new CuratedExampleEntry(
                $"mag_cmchoke_cm_{lm * 1e6:0}u", "transformers_magnetics", $"Common-Mode Choke Rejection ({lm * 1e6:0} µH)",
                $"In-phase common-mode currents add flux to present high impedance.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * CM Choke CM {lm}
                    Vcm in 0 DC 0 AC 1
                    Rs in a 50
                    L1 a out {lm:G4}
                    L2 a out {lm:G4}
                    K1 L1 L2 0.99
                    Rl out 0 50
                    .end
                    """),
                "V(out)", 0.001, 0.60, FreqStartHz: 10e3, FreqStopHz: 10e6,
                Family: "EMI & Resonant Magnetics",
                Notes: "High common-mode inductance blocks EMI noise while differential signals cancel flux."));

            list.Add(new CuratedExampleEntry(
                $"mag_cmchoke_dm_{lm * 1e6:0}u", "transformers_magnetics", $"Common-Mode Choke Diff Pass ({lm * 1e6:0} µH)",
                $"Opposite-phase differential currents cancel core flux for low insertion loss.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * CM Choke DM {lm}
                    Vdm in 0 DC 0 AC 1
                    Rs in a 50
                    L1 a b {lm:G4}
                    Rl b c 50
                    L2 0 c {lm:G4}
                    K1 L1 L2 0.995
                    Eout out 0 b c 1
                    .end
                    """),
                "V(out)", 0.40, 0.55, FreqStartHz: 1e3, FreqStopHz: 1e6,
                Family: "EMI & Resonant Magnetics",
                Notes: "Differential flux cancels in the core leaving only tiny leakage inductance in the signal path."));
        }

        // 4. LLC Resonant Tank AC Gain Curves across Q loads (6 AC circuits)
        double[] llcLoads = [20, 50, 100, 200, 500, 1000];
        foreach (double r in llcLoads)
        {
            list.Add(new CuratedExampleEntry(
                $"mag_llc_tank_r{r:0}", "transformers_magnetics", $"LLC Resonant Tank Gain (Rac={r:0}Ω)",
                $"Series-parallel LLC tank (Lr=20µH, Cr=47nF, Lm=100µH) loaded by {r:0}Ω.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * LLC Tank Rac={r}
                    V1 in 0 DC 0 AC 1
                    Cr in n1 47n
                    Lr n1 out 20u
                    Lm out 0 100u
                    Rl out 0 {r:G4}
                    .end
                    """),
                "V(out)", 0.85, 10.0, FreqStartHz: 30e3, FreqStopHz: 500e3,
                Family: "EMI & Resonant Magnetics",
                Notes: "At series resonance fr=1/(2*pi*sqrt(Lr*Cr)) ~= 164 kHz, voltage gain passes cleanly through unity regardless of load."));
        }

        // 5. Saturable Chan Magnetic Core Inductors (5 Spice V2 native transient circuits)
        double[] coreAmps = [2.0, 5.0, 10.0, 15.0, 25.0];
        foreach (double vDrive in coreAmps)
        {
            list.Add(new CuratedExampleEntry(
                $"mag_chan_core_{vDrive:0}v", "transformers_magnetics", $"Saturable Chan Core Inductor ({vDrive:0}V Drive)",
                $"Native nonlinear Chan B-H hysteresis magnetic core driven at {vDrive:0}Vpk.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * Chan Core {vDrive}V
                    V1 in 0 SIN(0 {vDrive:G4} 1k)
                    Rs in out 10
                    L1 out 0 CHAN_CORE N=50
                    .MODEL CHAN_CORE CORE(BS=0.4 BR=0.2 HC=40 AREA=1e-4 PATH=0.05 RW=0.1 LLEAK=5u)
                    .end
                    """),
                "V(out)", -vDrive * 1.1, vDrive * 1.1, NgspiceComparable: false,
                StepS: 20e-6, StopS: 2e-3,
                Family: "Saturable Magnetics",
                Notes: "Models nonlinear core permeability drop and B-H loop saturation when flux approaches Bs."));
        }
    }

    private static void AddProtectionPowerMgmt(List<CuratedExampleEntry> list)
    {
        // 1. TVS / Zener Surge Clamps (6 transient & OP circuits)
        (double Vsurge, double Vclamp, string Tag)[] tvsCases =
        [
            (24, 5.6, "5v_line_24v_surge"),
            (40, 12.0, "12v_auto_40v_dump"),
            (60, 24.0, "24v_ind_60v_surge"),
            (15, 3.6, "3v3_esd_15v"),
            (30, 6.8, "usb_vbus_30v"),
            (50, 15.0, "15v_rail_50v")
        ];
        foreach (var t in tvsCases)
        {
            list.Add(new CuratedExampleEntry(
                $"prot_tvs_{t.Tag}", "protection_power_mgmt", $"TVS Surge Clamp ({t.Tag})",
                $"Clamping {t.Vsurge:0}V transient surge to ~{t.Vclamp:G3}V across 47Ω series impedance.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * TVS Clamp {t.Tag}
                    Vsurge in 0 {t.Vsurge:G4}
                    Rser in out 47
                    Dtvs 0 out DTVS
                    Rload out 0 1k
                    .MODEL DTVS D(IS=1e-12 RS=0.8 N=1.2 BV={t.Vclamp:G4} IBV=10m)
                    .end
                    """),
                "V(out)", t.Vclamp * 0.90, t.Vclamp * 1.25,
                Family: "Surge & ESD",
                Notes: "Series impedance + low-Rs avalanche TVS diode absorbs surge energy before it reaches downstream ICs."));
        }

        // 2. Reverse-Polarity P-MOSFET Protection (normal & reversed, 6 circuits)
        (double Vin, string Tag, double MinV, double MaxV)[] revPol =
        [
            (12.0, "12v_normal", 11.4, 12.05),
            (-12.0, "12v_reversed", -0.05, 0.05),
            (24.0, "24v_normal", 23.2, 24.05),
            (-24.0, "24v_reversed", -0.05, 0.05),
            (5.0, "5v_normal", 4.5, 5.05),
            (-5.0, "5v_reversed", -0.05, 0.05)
        ];
        foreach (var rp in revPol)
        {
            list.Add(new CuratedExampleEntry(
                $"prot_revpol_{rp.Tag}", "protection_power_mgmt", $"Reverse-Polarity PMOS Guard ({rp.Tag})",
                $"Low-loss P-MOSFET polarity guard tested at Vin={rp.Vin:+0;-0;0}V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Reverse polarity {rp.Tag}
                    Vin in 0 {rp.Vin:G4}
                    Mp in 0 out out PM W=10000u L=1u
                    Rl out 0 100
                    .MODEL PM PMOS(LEVEL=1 VTO=-1.2 KP=200u LAMBDA=0.01)
                    .end
                    """),
                "V(out)", rp.MinV, rp.MaxV,
                Family: "Polarity & OR-ing",
                Notes: "Passes forward supply with milliohm loss instead of a 0.7V diode drop while blocking reversed batteries."));
        }

        // 3. Redundant Dual-Rail Ideal-Diode OR-ing (6 supply combinations)
        (double Va, double Vb, string Tag)[] oring =
        [
            (12.0, 0.0, "primary_only"),
            (0.0, 12.0, "backup_only"),
            (12.2, 11.8, "primary_wins"),
            (11.5, 12.0, "backup_wins"),
            (5.0, 3.3, "usb_over_batt"),
            (0.0, 3.7, "batt_failover")
        ];
        foreach (var o in oring)
        {
            double vMax = Math.Max(o.Va, o.Vb);
            list.Add(new CuratedExampleEntry(
                $"prot_oring_{o.Tag}", "protection_power_mgmt", $"Redundant Power OR-ing ({o.Tag})",
                $"Dual Schottky power OR-ing selecting max({o.Va:G3}V, {o.Vb:G3}V) without backfeed.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Power OR-ing {o.Tag}
                    Va a 0 {o.Va:G4}
                    Vb b 0 {o.Vb:G4}
                    D1 a out D1N5819
                    D2 b out D1N5819
                    Rl out 0 100
                    .MODEL D1N5819 D(IS=31.7u RS=0.05 N=1.25)
                    .end
                    """),
                "V(out)", vMax - 0.55, vMax + 0.05,
                Family: "Polarity & OR-ing",
                Notes: "Automatically fails over to the higher-voltage supply while preventing reverse current into the offline source."));
        }

        // 4. ESD Dual-Rail Input Protection Clamps (6 input excursions)
        double[] esdInputs = [-5.0, -2.0, 0.0, 1.65, 3.3, 8.0];
        for (int i = 0; i < esdInputs.Length; i++)
        {
            double vi = esdInputs[i];
            double clamped = Math.Clamp(vi, -0.75, 4.05);
            list.Add(new CuratedExampleEntry(
                $"prot_esd_clamp_pt{i + 1}", "protection_power_mgmt", $"Dual-Rail ESD Input Clamp (Vin={vi:+0.0;-0.0;0.0}V)",
                $"3.3V GPIO ESD steering diodes + 1kΩ series current-limiting resistor.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * ESD Clamp Vin={vi}
                    Vdd vdd 0 3.3
                    Vin in 0 {vi:G4}
                    Rser in out 1k
                    Dhi out vdd D1N4148
                    Dlo 0 out D1N4148
                    Rpin out 0 1meg
                    .MODEL D1N4148 D(IS=2.52n RS=0.568 N=1.752)
                    .end
                    """),
                "V(out)", clamped - 0.35, clamped + 0.35,
                Family: "Surge & ESD",
                Notes: "Steers over-voltage faults into Vdd and under-voltage faults into GND to protect sensitive CMOS gates."));
        }

        // 5. RC Soft-Start Inrush Limiter & Brownout Supervisor (6 circuits)
        double[] softStartC = [10e-6, 47e-6, 100e-6];
        foreach (double css in softStartC)
        {
            list.Add(new CuratedExampleEntry(
                $"prot_softstart_{css * 1e6:0}u", "protection_power_mgmt", $"MOSFET Soft-Start Inrush Limiter ({css * 1e6:0} µF)",
                $"Controlled gate-ramp soft-start limiting bulk capacitor inrush current.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * Soft-start {css}
                    Vdd vdd 0 12
                    Rss vdd g 10k
                    Css g 0 {css:G4}
                    M1 vdd g out out NM W=2000u L=1u
                    Cbulk out 0 47u
                    Rl out 0 100
                    .MODEL NM NMOS(LEVEL=1 VTO=1.5 KP=200u LAMBDA=0.01)
                    .end
                    """),
                "V(out)", 0.5, 11.5, StepS: 50e-6, StopS: 5e-3,
                Family: "Inrush & Supervisors",
                Notes: "Rss*Css sets a smooth gate ramp so Cbulk charges linearly without tripping upstream current limits."));
        }
        (double Vin, string Tag, double MinV, double MaxV)[] brownouts =
        [
            (2.8, "fault_low_2v8", -0.1, 0.2),
            (3.3, "ok_nom_3v3", 3.1, 3.4),
            (5.0, "ok_hi_5v0", 3.1, 3.4)
        ];
        foreach (var bo in brownouts)
        {
            list.Add(new CuratedExampleEntry(
                $"prot_brownout_{bo.Tag}", "protection_power_mgmt", $"Brownout Reset Supervisor ({bo.Tag})",
                $"Threshold comparator asserting RESET_N high only when Vin > 3.0V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Brownout {bo.Tag}
                    Vdd vdd 0 3.3
                    Vin in 0 {bo.Vin:G4}
                    Vref ref 0 1.5
                    R1 in sense 10k
                    R2 sense 0 10k
                    Bcmp out 0 V=IF(V(sense)>V(ref), 3.3, 0.0)
                    .end
                    """),
                "V(out)", bo.MinV, bo.MaxV, NgspiceComparable: false,
                Family: "Inrush & Supervisors",
                Notes: "Monitors divided rail voltage against a 1.5V reference (trip threshold = 3.0V) to hold MCU in reset during brownout."));
        }
    }
}
