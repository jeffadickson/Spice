using Spice.Ir;

namespace Spice.Schematic.Examples;

/// <summary>
/// Clean-room programmatic generator for JFET/MESFET, Batteries &amp; Charging, LED/Displays/Opto,
/// Interfaces &amp; Comms, Precision Noise, Behavioral Math, and PDN/Signal Integrity (~165 verified circuits).
/// </summary>
internal static class SpecialtyAndSystemGenerators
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
        AddJfetMesfet(list);
        AddBatteriesCharging(list);
        AddLedDisplaysOpto(list);
        AddInterfacesComms(list);
        AddPrecisionNoise(list);
        AddBehavioralMath(list);
        AddPdnSignalIntegrity(list);
    }

    private static void AddJfetMesfet(List<CuratedExampleEntry> list)
    {
        // 1. N-Channel JFET Self-Biased Common-Source Stages (6 Rs corners)
        double[] jRs = [100, 220, 470, 1000, 2200, 4700];
        foreach (double rs in jRs)
        {
            list.Add(new CuratedExampleEntry(
                $"jfet_njf_cs_rs{rs:0}", "jfet_mesfet", $"NJF Self-Biased CS Amp (Rs={rs:0}Ω)",
                $"2N5457-class N-channel JFET operating point with source degeneration Rs={rs:0}Ω.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * NJF CS Rs={rs}
                    Vdd vdd 0 15
                    Rd vdd out 2.2k
                    Rs s 0 {rs:G4}
                    Rg g 0 1meg
                    J1 out g s J2N5457
                    .MODEL J2N5457 NJF(VTO=-2.2 BETA=1.4m LAMBDA=0.01)
                    .end
                    """),
                "V(out)", 2.0, 14.8,
                Family: "JFET Stages",
                Notes: "Gate sits at 0 V via Rg=1MΩ while source rises to Id*Rs, automatically establishing negative Vgs bias."));
        }

        // 2. JFET Constant-Current Diode (Zero-Vgs Idss Current Regulator, 5 supply voltages)
        double[] ccdVdd = [5, 9, 12, 18, 24];
        foreach (double vdd in ccdVdd)
        {
            // Idss = BETA * VTO^2 = 1.4m * 4 = 5.6 mA (plus lambda); into Rload=200 -> Vout ~= 1.1..1.4 V
            list.Add(new CuratedExampleEntry(
                $"jfet_crd_{vdd:0}v", "jfet_mesfet", $"JFET Current-Regulating Diode ({vdd:0}V)",
                $"Gate-shorted-to-source JFET holding near-constant Idss across {vdd:0}V rail.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * JFET CRD {vdd}V
                    Vdd vdd 0 {vdd:G4}
                    J1 vdd out out JCRD
                    Rl out 0 200
                    .MODEL JCRD NJF(VTO=-2.0 BETA=1.4m LAMBDA=0.005)
                    .end
                    """),
                "V(out)", 0.85, 1.55,
                Family: "JFET Stages",
                Notes: "Connecting Gate directly to Source pins Vgs=0, making the JFET regulate constant current Id = Idss."));
        }

        // 3. JFET Source Follower & P-Channel JFET Stage (8 circuits)
        double[] sfRs = [470, 1000, 2200, 4700];
        foreach (double rs in sfRs)
        {
            list.Add(new CuratedExampleEntry(
                $"jfet_sf_rs{rs:0}", "jfet_mesfet", $"JFET High-Z Source Follower (Rs={rs:0}Ω)",
                $"Ultra-high input impedance audio/probe buffer using NJF source follower.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * JFET Source Follower Rs={rs}
                    Vdd vdd 0 15
                    Rg g 0 10meg
                    J1 vdd g out J2N5457
                    Rs out 0 {rs:G4}
                    .MODEL J2N5457 NJF(VTO=-2.2 BETA=1.4m LAMBDA=0.01)
                    .end
                    """),
                "V(out)", 0.3, 2.2,
                Family: "JFET Stages",
                Notes: "Ideal front-end buffer for guitar pickups, electret mics, and 10 MΩ oscilloscope probes."));

            list.Add(new CuratedExampleEntry(
                $"jfet_pjf_cs_rs{rs:0}", "jfet_mesfet", $"P-Channel JFET Stage (Rs={rs:0}Ω)",
                $"Complementary PJF operating point with positive source bias.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * PJF CS Rs={rs}
                    Vss vss 0 -15
                    Rd vss out 2.2k
                    Rs s 0 {rs:G4}
                    Rg g 0 1meg
                    J1 out g s J2N5460
                    .MODEL J2N5460 PJF(VTO=-2.0 BETA=0.8m LAMBDA=0.01)
                    .end
                    """),
                "V(out)", -14.8, -1.5,
                Family: "JFET Stages",
                Notes: "P-channel JFET mirrors N-channel biasing on negative supply rails."));
        }

        // 4. GaAs Statz MESFET Microwave LNA Bias Sweep (6 gate voltages)
        double[] mesVg = [-1.6, -1.2, -0.8, -0.5, -0.2, 0.0];
        for (int i = 0; i < mesVg.Length; i++)
        {
            double vg = mesVg[i];
            list.Add(new CuratedExampleEntry(
                $"mesfet_gaas_vg{i + 1}", "jfet_mesfet", $"GaAs Statz MESFET LNA (Vg={vg:F1}V)",
                $"Microwave GaAs NMF MESFET operating point at Vgs={vg:F1}V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * GaAs MESFET Vg={vg}
                    Vdd vdd 0 5
                    Vg g 0 {vg:G4}
                    Rd vdd out 200
                    Z1 out g 0 MES1
                    .MODEL MES1 NMF(VTO=-2.0 BETA=2.5e-3 ALPHA=2.0 LAMBDA=0.03)
                    .end
                    """),
                "V(out)", 0.2, 4.98,
                Family: "GaAs MESFET",
                Notes: "Native Statz MESFET hyperbolic-tangent saturation model used for GHz low-noise amplifiers."));
        }
    }

    private static void AddBatteriesCharging(List<CuratedExampleEntry> list)
    {
        // 1. Li-Ion 1S/2S/3S Thevenin 2-RC Discharge Pulse Response (9 transient circuits)
        (int Cells, double Voc, double Iload, string Tag)[] liCells =
        [
            (1, 4.2, 0.5, "1s_full_0p5a"),
            (1, 3.7, 1.0, "1s_nom_1a"),
            (1, 3.3, 2.0, "1s_low_2a"),
            (2, 8.4, 1.0, "2s_full_1a"),
            (2, 7.4, 2.0, "2s_nom_2a"),
            (2, 6.6, 1.5, "2s_low_1p5a"),
            (3, 12.6, 1.5, "3s_full_1p5a"),
            (3, 11.1, 2.5, "3s_nom_2p5a"),
            (3, 9.9, 1.0, "3s_low_1a")
        ];
        foreach (var b in liCells)
        {
            double r0 = 0.05 * b.Cells;
            double vMin = b.Voc - b.Iload * (r0 + 0.08 * b.Cells) - 0.15;
            list.Add(new CuratedExampleEntry(
                $"batt_liion_{b.Tag}", "batteries_charging", $"Li-Ion {b.Cells}S Dynamic Discharge ({b.Tag})",
                $"Thevenin 2-RC battery impedance model under {b.Iload:G3}A step load pulse.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * Li-Ion {b.Tag}
                    Voc voc 0 {b.Voc:G4}
                    R0 voc n1 {r0:G4}
                    R1 n1 n2 {0.03 * b.Cells:G4}
                    C1 n1 n2 100m
                    R2 n2 out {0.04 * b.Cells:G4}
                    C2 n2 out 500m
                    Iload out 0 PULSE(0 {b.Iload:G4} 1m 100u 100u 10m 20m)
                    .end
                    """),
                "V(out)", vMin, b.Voc + 0.05, StepS: 200e-6, StopS: 10e-3, CheckLiveEquivalence: true,
                Family: "Battery Models",
                Notes: "Instantaneous IR sag comes from ohmic resistance R0 while slow diffusion relaxation is captured by R1-C1 and R2-C2."));
        }

        // 2. Solar PV Single-Diode Cell I-V Operating Points across Irradiance & Load (8 OP circuits)
        (double Iph, double Rload, string Tag)[] pvPts =
        [
            (0.05, 100, "fullsun_100ohm"),
            (0.05, 15, "fullsun_mppt"),
            (0.05, 5, "fullsun_short"),
            (0.025, 30, "halfsun_mppt"),
            (0.025, 100, "halfsun_oc"),
            (0.01, 60, "cloudy_mppt"),
            (0.10, 8, "highirr_mppt"),
            (0.05, 1000, "fullsun_voc")
        ];
        foreach (var pv in pvPts)
        {
            list.Add(new CuratedExampleEntry(
                $"batt_solar_pv_{pv.Tag}", "batteries_charging", $"Solar PV Cell Operating Point ({pv.Tag})",
                $"Single-diode photovoltaic cell (Iph={pv.Iph * 1e3:0} mA) into Rload={pv.Rload:0}Ω.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Solar PV {pv.Tag}
                    Iph 0 n1 {pv.Iph:G4}
                    Dcell n1 0 DPV
                    Rsh n1 0 1k
                    Rser n1 out 0.5
                    Rload out 0 {pv.Rload:G4}
                    .MODEL DPV D(IS=1e-10 RS=0.1 N=1.3)
                    .end
                    """),
                "V(out)", 0.15, 0.85,
                Family: "Solar & Energy Harvesting",
                Notes: "Maximum power point (MPPT) sits near ~80% of Voc where the I-V knee bends sharply."));
        }

        // 3. Supercapacitor Hold-Up Bank & Passive Cell Balancing Bleed (8 circuits)
        double[] superC = [0.1, 0.47, 1.0, 2.2];
        foreach (double cs in superC)
        {
            list.Add(new CuratedExampleEntry(
                $"batt_supercap_{cs * 10:0}df", "batteries_charging", $"Supercapacitor Backup Hold-Up ({cs:G3} F)",
                $"5V supercapacitor bank with 0.2Ω ESR holding up a 50Ω critical load.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * Supercap Hold-Up {cs}F
                    Csc c1 0 {cs:G4} IC=5
                    Resr c1 out 0.2
                    Rl out 0 50
                    .end
                    """),
                "V(out)", 4.5, 5.05, StepS: 20e-3, StopS: 0.5, CheckLiveEquivalence: true,
                Family: "Charging & Storage",
                Notes: "Provides clean ride-through power during brief mains outages without lithium-cell wear."));
        }
        double[] balR = [10, 22, 47, 100];
        foreach (double rb in balR)
        {
            list.Add(new CuratedExampleEntry(
                $"batt_cell_bal_r{rb:0}", "batteries_charging", $"Passive Cell-Balance Bleed (R={rb:0}Ω)",
                $"NMOS-switched bleed resistor shunting excess charge from an overcharged 4.2V cell.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Cell Balance Bleed R={rb}
                    Vcell cell 0 4.2
                    Rbleed cell out {rb:G4}
                    Vg g 0 5
                    M1 out g 0 0 NM W=5000u L=1u
                    .MODEL NM NMOS(LEVEL=1 VTO=1.0 KP=200u LAMBDA=0.01)
                    .end
                    """),
                "V(out)", 0.01, 1.2,
                Family: "Charging & Storage",
                Notes: "Bleeds I = 4.2V / Rbleed off the highest cell during top-of-charge balancing."));
        }
    }

    private static void AddLedDisplaysOpto(List<CuratedExampleEntry> list)
    {
        // 1. Color LED Current-Limiting Ballast Circuits (Red, Amber, Green, Blue, White x 2 rails = 10 OP circuits)
        (string Color, string Model, double VfMin, double VfMax)[] leds =
        [
            ("red", "IS=1e-16 RS=4 N=2.0", 1.5, 2.2),
            ("amber", "IS=1e-17 RS=4 N=2.1", 1.7, 2.5),
            ("green", "IS=1e-17 RS=5 N=2.3", 1.9, 2.8),
            ("blue", "IS=1e-18 RS=6 N=3.0", 2.6, 3.8),
            ("white", "IS=1e-18 RS=6 N=3.1", 2.7, 3.9)
        ];
        double[] rails = [5.0, 12.0];
        foreach (var led in leds)
        {
            foreach (double vcc in rails)
            {
                double rLim = vcc > 6.0 ? 470.0 : 150.0;
                list.Add(new CuratedExampleEntry(
                    $"led_ballast_{led.Color}_{vcc:0}v", "led_displays_opto", $"{led.Color.ToUpperInvariant()} LED Ballast ({vcc:0}V)",
                    $"Series current-limited {led.Color} LED powered from {vcc:0}V via {rLim:0}Ω.",
                    AnalysisKind.OperatingPoint,
                    FormattableString.Invariant($"""
                        * LED {led.Color} {vcc}V
                        Vcc vcc 0 {vcc:G4}
                        Rlim vcc out {rLim:G4}
                        Dled out 0 DLED
                        .MODEL DLED D({led.Model})
                        .end
                        """),
                    "V(out)", led.VfMin, led.VfMax,
                    Family: "LED Drivers",
                    Notes: "LED forward voltage rises with bandgap energy from Red (~1.8V) to Blue/White (~3.2V)."));
            }
        }

        // 2. Precision Op-Amp + MOSFET Constant-Current LED Sink Drivers (5 currents)
        double[] ledI = [10e-3, 20e-3, 50e-3, 100e-3, 200e-3];
        foreach (double itarget in ledI)
        {
            double vRef = itarget * 2.0; // Rsense = 2 Ohm -> V(out) = V(sense) = 2 * I
            list.Add(new CuratedExampleEntry(
                $"led_cc_driver_{itarget * 1e3:0}ma", "led_displays_opto", $"Constant-Current LED Driver ({itarget * 1e3:0} mA)",
                $"Closed-loop op-amp + NMOS sink regulating {itarget * 1e3:0} mA across Rsense=2Ω.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * CC LED Driver {itarget}A
                    Vbus bus 0 12
                    Dled bus d DLED
                    M1 d g out 0 NM W=20000u L=1u
                    Rsense out 0 2.0
                    Vref ref 0 {vRef:G4}
                    Xerr ref out g OP1P
                    .MODEL DLED D(IS=1e-18 RS=2 N=3.0)
                    .MODEL NM NMOS(LEVEL=1 VTO=1.5 KP=500u LAMBDA=0.01)
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", vRef - 0.02, vRef + 0.02,
                Family: "LED Drivers",
                Notes: "Op-amp locks V(sense) = Vref so LED brightness stays constant despite supply voltage and Vf variations."));
        }

        // 3. BJT Constant-Current LED Sinks & Optocoupler CTR Transfer (10 OP circuits)
        double[] bjtRe = [47, 68, 100, 150, 220];
        foreach (double re in bjtRe)
        {
            // Two series diodes at base (~1.35V) -> Ve ~= 0.68V -> Iled ~= 0.68 / Re
            list.Add(new CuratedExampleEntry(
                $"led_bjt_sink_re{re:0}", "led_displays_opto", $"2-Diode BJT LED Current Sink (Re={re:0}Ω)",
                $"Self-regulated NPN current sink setting I_LED ~= 0.68V / {re:0}Ω.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * BJT LED Sink Re={re}
                    Vdd vdd 0 12
                    Rb vdd b 4.7k
                    D1 b n1 D1N4148
                    D2 n1 0 D1N4148
                    Dled vdd c DLED
                    Q1 c b out Q2N2222
                    Re out 0 {re:G4}
                    .MODEL D1N4148 D(IS=2.52n RS=0.568 N=1.752)
                    .MODEL DLED D(IS=1e-20 RS=4 N=2.2)
                    .MODEL Q2N2222 NPN(IS=1.434e-14 BF=200 VAF=74)
                    .end
                    """),
                "V(out)", 0.45, 0.90,
                Family: "LED Drivers",
                Notes: "One diode cancels Q1's Vbe thermal drift while the second sets a stable ~0.68 V reference across Re."));
        }

        // Optocoupler Current Transfer Ratio (CTR = 50%..200%, 5 CTR grades)
        double[] ctrs = [0.5, 0.8, 1.0, 1.5, 2.0];
        foreach (double ctr in ctrs)
        {
            // Input 5V through 330 Ohm + IR LED (~1.2V) => If ~= 11.5 mA; output pulls 220 Ohm load down by CTR*If*220
            double iLedApprox = (5.0 - 1.2) / 330.0;
            double vExp = Math.Max(0.2, 5.0 - ctr * iLedApprox * 220.0);
            list.Add(new CuratedExampleEntry(
                $"opto_ctr_{ctr * 100:0}pct", "led_displays_opto", $"Optocoupler Isolation Stage (CTR={ctr * 100:0}%)",
                $"Galvanic LED-to-phototransistor transfer model with CTR={ctr * 100:0}%.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Optocoupler CTR={ctr}
                    Vin in 0 5
                    Rin in a 330
                    Dled a k DIR
                    Vsense k 0 0
                    Vcc vcc 0 5
                    Rpu vcc out 220
                    Fphoto out 0 Vsense {ctr:G4}
                    .MODEL DIR D(IS=1e-15 RS=2 N=1.5)
                    .end
                    """),
                "V(out)", vExp - 0.8, vExp + 0.8,
                Family: "Optocouplers",
                Notes: "Current-controlled current source Fphoto models isolated optical Current Transfer Ratio (Ic / If)."));
        }
    }

    private static void AddInterfacesComms(List<CuratedExampleEntry> list)
    {
        // 1. I2C Open-Drain Pull-Up Rise-Time Matrix (Rpu x Cbus, 9 transient circuits)
        double[] i2cR = [1000, 2200, 4700];
        double[] i2cC = [50e-12, 150e-12, 400e-12];
        foreach (double rpu in i2cR)
        {
            foreach (double cbus in i2cC)
            {
                double tau = rpu * cbus;
                list.Add(new CuratedExampleEntry(
                    $"comm_i2c_r{rpu:0}_c{cbus * 1e12:0}p", "interfaces_comms", $"I2C Pull-Up Rise ({rpu:0}Ω, {cbus * 1e12:0} pF)",
                    $"3.3V open-drain I2C bus charging {cbus * 1e12:0} pF through Rpu={rpu:0}Ω (tr~=2.2*tau).",
                    AnalysisKind.Transient,
                    FormattableString.Invariant($"""
                        * I2C Bus R={rpu} C={cbus}
                        Vdd vdd 0 3.3
                        Rpu vdd out {rpu:G4}
                        Cbus out 0 {cbus:G4}
                        Vdrv drv 0 PULSE(5 0 0 {tau * 0.05:G4} {tau * 0.05:G4} {tau * 5:G4} {tau * 10:G4})
                        S1 out 0 drv 0 SWM
                        .MODEL SWM SW(VT=2.5 VH=0.1 RON=10 ROFF=10MEG)
                        .end
                        """),
                    "V(out)", 2.2, 3.32, StepS: tau / 10.0, StopS: tau * 3.0,
                    Family: "I2C & Open-Drain",
                    Notes: "I2C Fast-Mode (400 kHz) requires rise time <= 300 ns, bounding max Rpu*Cbus product."));
            }
        }

        // 2. 4-20 mA Industrial Current Loop Receiver (6 loop levels: 4, 8, 12, 16, 20 mA + fault 0 mA)
        double[] loopMa = [0, 4, 8, 12, 16, 20];
        foreach (double ma in loopMa)
        {
            double vExp = (ma * 1e-3) * 250.0; // 250 Ohm sense -> 1.0V to 5.0V
            list.Add(new CuratedExampleEntry(
                $"comm_4_20ma_{ma:0}ma", "interfaces_comms", $"4-20 mA Industrial Loop ({ma:0} mA -> {vExp:F1}V)",
                $"Noise-immune 24V current loop with 250Ω precision receiver resistor.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * 4-20mA Loop {ma}mA
                    Iloop 0 line {ma * 1e-3:G4}
                    Rwire line out 50
                    Rrecv out 0 250
                    .end
                    """),
                "V(out)", vExp - 0.01, vExp + 0.01,
                Family: "Industrial Loops",
                Notes: "Live-zero 4 mA = 1.0 V allows instant open-wire fault detection (0 V), immune to long cable resistance Rwire."));
        }

        // 3. RS-485 Fail-Safe Biased Termination, CAN Split Termination & LVDS (10 circuits)
        (double Va, double Vb, string Tag)[] rs485States =
        [
            (3.3, 0.0, "mark_drive"),
            (0.0, 3.3, "space_drive"),
            (2.5, 2.5, "idle_failsafe")
        ];
        foreach (var rs in rs485States)
        {
            double vDiff = rs.Va - rs.Vb;
            double vExp = rs.Tag == "idle_failsafe" ? 0.35 : vDiff * (120.0 / 160.0);
            list.Add(new CuratedExampleEntry(
                $"comm_rs485_{rs.Tag}", "interfaces_comms", $"RS-485 Differential Bus ({rs.Tag})",
                $"120Ω terminated RS-485 differential line with fail-safe bias resistors.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * RS-485 {rs.Tag}
                    Vdd vdd 0 5
                    Rfs_hi vdd a 680
                    Rfs_lo b 0 680
                    Rterm a b 120
                    {(rs.Tag == "idle_failsafe" ? "* tri-state idle" : $"Va sa 0 {rs.Va:G4}\nRa sa a 20\nVb sb 0 {rs.Vb:G4}\nRb sb b 20")}
                    Ediff out 0 a b 1
                    .end
                    """),
                "V(out)", vExp - 0.5, vExp + 0.5,
                Family: "Differential Buses",
                Notes: "680Ω pull-up/pull-down fail-safe resistors keep differential idle voltage > +200 mV so receivers stay deterministic."));
        }

        // CAN Bus Split Termination AC CM rejection (3 common-mode cap values)
        double[] canCaps = [1e-9, 4.7e-9, 22e-9];
        foreach (double ccm in canCaps)
        {
            list.Add(new CuratedExampleEntry(
                $"comm_can_split_{ccm * 1e9:G2}n", "interfaces_comms", $"CAN Bus Split Termination ({ccm * 1e9:G2} nF)",
                $"Dual 60Ω + center-tap {ccm * 1e9:G2} nF filter shunting RF common-mode EMI.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * CAN Split Term {ccm}
                    Vcm in 0 DC 0 AC 1
                    Rsrc in mid 60
                    Ccm mid 0 {ccm:G4}
                    R2 mid out 60
                    Rl out 0 1k
                    .end
                    """),
                "V(out)", 0.5, 1.02, FreqStartHz: 10e3, FreqStopHz: 100e6,
                Family: "Differential Buses",
                Notes: "Maintains exact 120Ω differential termination while low-pass filtering common-mode switching noise."));
        }

        // SPI Source Series-Damping Termination (4 series resistors)
        double[] spiRs = [0.5, 22, 33, 68];
        foreach (double rs in spiRs)
        {
            list.Add(new CuratedExampleEntry(
                $"comm_spi_term_r{rs:G3}", "interfaces_comms", $"SPI Clock Source Damping (Rs={rs:G3}Ω)",
                $"3.3V fast-edge SPI clock driving 50Ω PCB trace with source damping Rs={rs:G3}Ω.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * SPI Term Rs={rs}
                    Vclk src 0 PULSE(0 3.3 0 500p 500p 20n 40n)
                    Rs src in {rs:G4}
                    T1 in 0 out 0 Z0=50 TD=2n
                    Cload out 0 10p
                    Rload out 0 100k
                    .end
                    """),
                "V(out)", 2.5, 6.8, StepS: 200e-12, StopS: 15e-9, CheckLiveEquivalence: true,
                Family: "High-Speed Digital",
                Notes: "Adding 22-33Ω near the SPI driver matches driver + Rs to the 50Ω trace impedance and kills 2x ringing."));
        }
    }

    private static void AddPrecisionNoise(List<CuratedExampleEntry> list)
    {
        // 1. Wide-Range Johnson-Nyquist Thermal Noise Ladder (100 Ohm to 10 MOhm, 10 .NOISE circuits)
        double[] rVals = [100, 330, 1000, 3300, 10000, 33000, 100000, 330000, 1000000, 4700000];
        foreach (double r in rVals)
        {
            double vn = Math.Sqrt(4.0 * 1.380649e-23 * 300.15 * r);
            list.Add(new CuratedExampleEntry(
                $"noise_jn_r{r:0}", "precision_noise", $"Johnson-Nyquist Noise ({r:G3}Ω)",
                $"Exact thermal noise density sqrt(4kTR) = {vn * 1e9:F2} nV/√Hz.",
                AnalysisKind.Noise,
                FormattableString.Invariant($"* Noise {r}\nV1 in 0 DC 0 AC 1\nR1 in out {r:G4}\n.end"),
                "onoise_v_per_sqrt_hz", vn * 0.90, vn * 1.10, FreqStartHz: 1e3, FreqStopHz: 100e3,
                Family: "Thermal Noise",
                Notes: "1 kΩ at 27°C produces 4.07 nV/√Hz; every 10x increase in resistance raises noise voltage by sqrt(10) = 3.16x."));
        }

        // 2. Band-Limited RC kT/C Noise Filtering (5 cap corners)
        double[] ktcCaps = [100e-12, 1e-9, 10e-9, 100e-9, 1e-6];
        foreach (double c in ktcCaps)
        {
            list.Add(new CuratedExampleEntry(
                $"noise_rc_lpf_c{c * 1e12:0}p", "precision_noise", $"RC Band-Limited Noise (C={c * 1e9:G3} nF)",
                $"10kΩ thermal noise shaped by shunt capacitor C (integrated RMS = sqrt(kT/C)).",
                AnalysisKind.Noise,
                FormattableString.Invariant($"* RC Noise C={c}\nV1 in 0 DC 0 AC 1\nR1 in out 10k\nC1 out 0 {c:G4}\n.end"),
                "onoise_v_per_sqrt_hz", 1e-11, 20e-9, FreqStartHz: 10.0, FreqStopHz: 1e6,
                Family: "Thermal Noise",
                Notes: "Total integrated RMS noise sqrt(kT/C) is independent of R because higher R raises PSD while narrowing bandwidth identically."));
        }

        // 3. Multi-Temperature Precision Divider Drift (5 temp corners)
        double[] temps = [-40, -10, 27, 70, 150];
        foreach (double tc in temps)
        {
            double r1 = 10000.0 * (1.0 + 0.001 * (tc - 27.0));
            double vExp = 5.0 * 10000.0 / (r1 + 10000.0);
            list.Add(new CuratedExampleEntry(
                $"noise_temp_drift_{tc + 50:0}", "precision_noise", $"Resistor TC1 Thermal Drift ({tc:0}°C)",
                $"1000 ppm/°C precision divider evaluated at .TEMP {tc:0}°C.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"* Temp Drift {tc}C\n.TEMP {tc}\nV1 in 0 5\nR1 in out 10k TC1=0.001\nR2 out 0 10k\n.end"),
                "V(out)", vExp - 0.02, vExp + 0.02,
                Family: "Thermal Drift",
                Notes: "Matching TC1 across both divider legs cancels ratio drift over automotive -40°C to +150°C."));
        }
    }

    private static void AddBehavioralMath(List<CuratedExampleEntry> list)
    {
        // 1. B-Source Nonlinear Polynomial & Saturation Functions (8 OP circuits)
        (string Expr, string Tag, double MinV, double MaxV)[] bExprs =
        [
            ("V(in)*V(in)", "squarer", 3.95, 4.05),
            ("V(in)*V(in)*V(in)", "cuber", 7.95, 8.05),
            ("LIMIT(V(in)*3, -5, 5)", "limit_clamp", 4.95, 5.05),
            ("URAMP(V(in)-1.2)", "uramp_thresh", 0.78, 0.82),
            ("TABLE(V(in), 0,0, 1,2, 2,5, 3,6)", "pwl_table", 4.95, 5.05),
            ("SINH(V(in)*0.5)", "sinh_curve", 1.15, 1.20),
            ("HYPOT(V(in), 1.5)", "hypot_rms", 2.48, 2.52),
            ("PWR(V(in), 1.5)", "power_law", 2.80, 2.86)
        ];
        foreach (var b in bExprs)
        {
            list.Add(new CuratedExampleEntry(
                $"behav_bsource_{b.Tag}", "behavioral_math", $"Behavioral B-Source ({b.Tag})",
                $"Compiled autodiff expression VM evaluating V={b.Expr} at Vin=2.0V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"* Behavioral {b.Tag}\nVin in 0 2.0\nB1 out 0 V={b.Expr}\n.end"),
                "V(out)", b.MinV, b.MaxV, NgspiceComparable: false,
                Family: "Expression VM",
                Notes: "Spice V2 compiles behavioral expressions to a dual-number autodiff VM with exact analytical Jacobians."));
        }

        // 2. Behavioral Q={expr} Nonlinear Varactor & Flux={expr} Saturable Inductor (4 transient circuits)
        double[] varactorBias = [1.0, 4.0];
        foreach (double vb in varactorBias)
        {
            list.Add(new CuratedExampleEntry(
                $"behav_varactor_q_{vb:0}v", "behavioral_math", $"Nonlinear Charge Q='expr' Varactor ({vb:0}V)",
                $"Voltage-dependent behavioral capacitance Q='10n*v(out) + 0.5n*v(out)**2' step response.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * Nonlinear Q varactor {vb}V
                    V1 in 0 PULSE(0 {vb:G4} 0 1u 1u 100u 200u)
                    R1 in out 1k
                    Cvar out 0 Q='10n*v(out) + 0.5n*v(out)**2'
                    .end
                    """),
                "V(out)", vb * 0.80, vb * 1.05, NgspiceComparable: false, StepS: 1e-6, StopS: 80e-6,
                Family: "Nonlinear Reactances",
                Notes: "Native charge-conserving Q='expr' capacitance automatically computes dQ/dV inside Newton."));
        }
        double[] fluxV = [2.0, 5.0];
        foreach (double vf in fluxV)
        {
            list.Add(new CuratedExampleEntry(
                $"behav_saturable_flux_{vf:0}v", "behavioral_math", $"Nonlinear Flux={{expr}} Inductor ({vf:0}V)",
                $"Behavioral tanh-saturating magnetic flux inductor driven by {vf:0}V step.",
                AnalysisKind.Transient,
                FormattableString.Invariant($$"""
                    * Nonlinear Flux inductor {{vf}}V
                    V1 in 0 PULSE(0 {{vf:G4}} 0 1u 1u 100u 200u)
                    Lsat in out Flux={1m*tanh(x)}
                    Rl out 0 10
                    .end
                    """),
                "V(out)", 0.1, vf * 1.05, NgspiceComparable: false, StepS: 1e-6, StopS: 60e-6,
                Family: "Nonlinear Reactances",
                Notes: "Flux={L0*Isat*tanh(x/Isat)} smoothly transitions from linear inductance to soft core saturation."));
        }

        // 3. Behavioral DDT() / IDT() Reactive Operators & LAPLACE / FREQ Sources (8 circuits)
        list.Add(new CuratedExampleEntry(
            "behav_ddt_ramp", "behavioral_math", "Behavioral DDT() Differentiator",
            "Computes dV/dt of a 1000 V/s ramp using native behavioral DDT() MNA lowering.",
            AnalysisKind.Transient,
            "* Behavioral DDT\nV1 in 0 PWL(0 0 1m 1)\nB1 out 0 V=DDT(V(in))*1m\n.end",
            "V(out)", 0.90, 1.10, NgspiceComparable: false, StepS: 20e-6, StopS: 500e-6,
            Family: "DDT/IDT & s-Domain",
            Notes: "Native reactive MNA lowering evaluates exact time derivatives DDT() in .TRAN and jw in .AC."));
        list.Add(new CuratedExampleEntry(
            "behav_idt_step", "behavioral_math", "Behavioral IDT() Integrator",
            "Integrates a 2V step over 500 µs via native behavioral IDT() operator.",
            AnalysisKind.Transient,
            "* Behavioral IDT\nV1 in 0 PULSE(0 2 0 1u 1u 10m 20m)\nB1 out 0 V=IDT(V(in))*1000\n.end",
            "V(out)", 0.85, 1.15, NgspiceComparable: false, StepS: 10e-6, StopS: 500e-6,
            Family: "DDT/IDT & s-Domain",
            Notes: "Integrates 2V * 0.5ms * 1000 = 1.0 V cleanly without external op-amp or capacitor."));

        double[] laplacePoles = [100, 1000, 10000, 100000];
        foreach (double fp in laplacePoles)
        {
            double wp = 2.0 * Math.PI * fp;
            list.Add(new CuratedExampleEntry(
                $"behav_laplace_lpf_{fp:0}hz", "behavioral_math", $"s-Domain LAPLACE Transfer ({fp:0} Hz)",
                $"Frequency-domain behavioral source H(s) = 1 / (1 + s/{wp:G3}).",
                AnalysisKind.Ac,
                FormattableString.Invariant($"* Laplace LPF {fp}Hz\nV1 in 0 DC 0 AC 1\nE1 out 0 LAPLACE {{V(in)}} = {{1/(1 + s/{wp:G5})}}\nR1 out 0 1k\n.end"),
                "V(out)", 0.95, 1.02, NgspiceComparable: false, FreqStartHz: fp / 20.0, FreqStopHz: fp * 20.0,
                Family: "DDT/IDT & s-Domain",
                Notes: "Directly evaluates arbitrary rational s-domain transfer functions in AC analysis."));
        }
        double[] patRates = [1e6, 10e6];
        foreach (double bps in patRates)
        {
            double tbit = 1.0 / bps;
            list.Add(new CuratedExampleEntry(
                $"behav_pat_bitstream_{bps / 1e6:0}mbps", "behavioral_math", $"PAT Digital Bit-Pattern ({bps / 1e6:0} Mbps)",
                $"Native PAT() serial bitstream driving an RC channel for eye-diagram testing.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"* PAT {bps}bps\nV1 in 0 PAT(3.3 0 0 {tbit * 0.1:G4} {tbit * 0.1:G4} {tbit:G4} b10110010 r=2)\nR1 in out 50\nC1 out 0 {tbit * 0.002:G4}\n.end"),
                "V(out)", -0.1, 3.4, NgspiceComparable: false, StepS: tbit / 10.0, StopS: tbit * 8.0,
                Family: "Stimulus Waveforms",
                Notes: "Generates arbitrary serial bit patterns with configurable rise/fall times and repeat counts."));
        }
    }

    private static void AddPdnSignalIntegrity(List<CuratedExampleEntry> list)
    {
        // 1. Multi-Decade PCB PDN Decoupling Impedance & Anti-Resonance (6 AC circuits)
        (double Esr1, double Esr2, string Tag)[] pdnCases =
        [
            (0.005, 0.010, "ultra_low_esr_peak"),
            (0.020, 0.020, "damped_20mohm"),
            (0.050, 0.030, "flat_50mohm"),
            (0.100, 0.050, "overdamped"),
            (0.010, 0.050, "bulk_damped"),
            (0.015, 0.015, "balanced_mlcc")
        ];
        foreach (var p in pdnCases)
        {
            list.Add(new CuratedExampleEntry(
                $"pdn_decap_{p.Tag}", "pdn_signal_integrity", $"PCB PDN Decoupling Profile ({p.Tag})",
                $"1 A AC current injection into VRM + 10µF bulk + 100nF MLCC showing Z_PDN(f).",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * PDN Decoupling {p.Tag}
                    Iinj 0 out DC 0 AC 1
                    Lvrm out v1 100n
                    Rvrm v1 0 0.02
                    Cbulk out b1 10u
                    Rbulk b1 b2 {p.Esr1:G4}
                    Lbulk b2 0 2n
                    Cmlcc out m1 100n
                    Rmlcc m1 m2 {p.Esr2:G4}
                    Lmlcc m2 0 0.5n
                    .end
                    """),
                "V(out)", 0.005, 5.0, FreqStartHz: 1e4, FreqStopHz: 1e8,
                Family: "PDN Impedance",
                Notes: "With 1 A AC injection, |V(out)| equals target impedance |Z_PDN(f)| in Ohms; moderate ESR damps parallel anti-resonance peaks."));
        }

        // 2. PCB Power-Rail Step Droop Transient (4 load-step di/dt corners)
        double[] diSteps = [0.5, 1.0, 2.0, 5.0];
        foreach (double ia in diSteps)
        {
            list.Add(new CuratedExampleEntry(
                $"pdn_rail_droop_{ia * 10:0}da", "pdn_signal_integrity", $"1.0V Core PDN Droop ({ia:F1} A Step)",
                $"Transient supply rail droop when digital core draws a {ia:F1} A fast current step.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * PDN Droop {ia}A
                    Vvrm vrm 0 1.0
                    Lvrm vrm n1 50n
                    Rvrm n1 out 0.01
                    Cdec out c1 47u
                    Resr c1 0 0.015
                    Icore out 0 PULSE(0 {ia:G4} 2u 100n 100n 10u 30u)
                    .end
                    """),
                "V(out)", 0.55, 1.15, StepS: 100e-9, StopS: 15e-6, CheckLiveEquivalence: true,
                Family: "PDN Impedance",
                Notes: "First droop spike scales with L*di/dt + ESR*dI; verify voltage remains within +/-5% core tolerance."));
        }

        // 3. On-Chip RC Interconnect Elmore Delay Ladder (5 wire lengths)
        int[] stages = [2, 4, 6, 8, 10];
        foreach (int n in stages)
        {
            var sb = new System.Text.StringBuilder();
            sb.AppendLine($"* RC Interconnect {n} stages");
            sb.AppendLine("V1 n0 0 PULSE(0 1.0 0 50p 50p 5n 10n)");
            for (int i = 0; i < n; i++)
            {
                string next = i == n - 1 ? "out" : $"n{i + 1}";
                sb.AppendLine($"R{i} n{i} {next} 50");
                sb.AppendLine($"C{i} {next} 0 1p");
            }
            sb.AppendLine(".end");
            list.Add(new CuratedExampleEntry(
                $"si_rc_elmore_{n}stg", "pdn_signal_integrity", $"RC Interconnect Elmore Delay ({n} Stages)",
                $"Distributed {n}-segment metal wire showing quadratic O(N^2) RC delay growth.",
                AnalysisKind.Transient, sb.ToString(),
                "V(out)", 0.50, 1.02, StepS: 50e-12, StopS: 4e-9, CheckLiveEquivalence: true,
                Family: "Signal Integrity",
                Notes: "Unbuffered RC wire delay grows quadratically with length, motivating repeater buffer insertion."));
        }

        // 4. Transmission-Line Termination Comparison (Series, Parallel, Thevenin, AC, 5 transient circuits)
        (string Tag, string TermCards)[] terms =
        [
            ("series_50", "Rs src in 50\nT1 in 0 out 0 Z0=50 TD=2n\nRload out 0 100k"),
            ("parallel_50", "Rs src in 5\nT1 in 0 out 0 Z0=50 TD=2n\nRload out 0 50"),
            ("thevenin_100", "Rs src in 5\nT1 in 0 out 0 Z0=50 TD=2n\nVtt vtt 0 3.3\nRt1 vtt out 100\nRt2 out 0 100"),
            ("ac_rc_50", "Rs src in 5\nT1 in 0 out 0 Z0=50 TD=2n\nRac out acn 50\nCac acn 0 100p\nRload out 0 100k"),
            ("under_term_150", "Rs src in 5\nT1 in 0 out 0 Z0=50 TD=2n\nRload out 0 150")
        ];
        foreach (var t in terms)
        {
            list.Add(new CuratedExampleEntry(
                $"si_term_{t.Tag}", "pdn_signal_integrity", $"Transmission Line Termination ({t.Tag})",
                $"High-speed 50Ω trace signal integrity comparison using {t.Tag} termination.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * SI Termination {t.Tag}
                    V1 src 0 PULSE(0 3.3 0 300p 300p 10n 20n)
                    {t.TermCards}
                    .end
                    """),
                "V(out)", 1.5, 4.5, StepS: 100e-12, StopS: 12e-9, CheckLiveEquivalence: true,
                Family: "Signal Integrity",
                Notes: "Compare reflection suppression, DC power consumption, and steady-state amplitude across termination schemes."));
        }
    }
}
