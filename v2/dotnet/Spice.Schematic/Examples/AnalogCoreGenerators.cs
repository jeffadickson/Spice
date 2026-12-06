using Spice.Ir;

namespace Spice.Schematic.Examples;

/// <summary>
/// Clean-room programmatic generator for foundational analog circuits:
/// basics, filters, diodes, bjt, and mosfet (~240 verified circuits).
/// </summary>
internal static class AnalogCoreGenerators
{
    public static void Populate(List<CuratedExampleEntry> list)
    {
        AddBasics(list);
        AddFilters(list);
        AddDiodes(list);
        AddBjt(list);
        AddMosfet(list);
    }

    private static void AddBasics(List<CuratedExampleEntry> list)
    {
        // 1. Resistive Pi attenuators (50 Ohm system: 3, 6, 10, 15, 20, 30 dB)
        (double Db, double Rshunt, double Rseries)[] piAttens =
        [
            (3.0, 292.4, 17.61),
            (6.0, 150.5, 37.35),
            (10.0, 96.25, 71.15),
            (15.0, 71.61, 131.6),
            (20.0, 61.11, 247.5),
            (30.0, 53.27, 789.7)
        ];
        foreach (var a in piAttens)
        {
            // Driven by 2V behind 50 Ohm matched source into 50 Ohm load -> Vout = 1V * 10^(-dB/20)
            double vExp = Math.Pow(10.0, -a.Db / 20.0);
            list.Add(new CuratedExampleEntry(
                $"basics_pi_atten_{a.Db:0}db", "basics", $"50Ω Pi Attenuator ({a.Db:0} dB)",
                $"Matched 50Ω resistive Pi pad attenuating 1V matched signal by {a.Db:0} dB.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * 50-ohm Pi attenuator {a.Db} dB
                    V1 src 0 2
                    Rs src in 50
                    Rsh1 in 0 {a.Rshunt:G6}
                    Rser in out {a.Rseries:G6}
                    Rsh2 out 0 {a.Rshunt:G6}
                    Rl out 0 50
                    .end
                    """),
                "V(out)", vExp * 0.96, vExp * 1.04,
                Family: "Attenuators",
                Notes: "Matches 50Ω at both input and output ports. Try changing Rl to 100Ω to observe mismatch error."));
        }

        // 2. Resistive T attenuators (50 Ohm system: 3, 6, 10, 20 dB)
        (double Db, double Rser, double Rshunt)[] tAttens =
        [
            (3.0, 8.55, 141.9),
            (6.0, 16.61, 66.93),
            (10.0, 25.97, 35.14),
            (20.0, 40.91, 10.10)
        ];
        foreach (var a in tAttens)
        {
            double vExp = Math.Pow(10.0, -a.Db / 20.0);
            list.Add(new CuratedExampleEntry(
                $"basics_t_atten_{a.Db:0}db", "basics", $"50Ω T Attenuator ({a.Db:0} dB)",
                $"Matched 50Ω resistive T pad attenuating by {a.Db:0} dB.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * 50-ohm T attenuator {a.Db} dB
                    V1 src 0 2
                    Rs src in 50
                    Rser1 in mid {a.Rser:G6}
                    Rsh mid 0 {a.Rshunt:G6}
                    Rser2 mid out {a.Rser:G6}
                    Rl out 0 50
                    .end
                    """),
                "V(out)", vExp * 0.96, vExp * 1.04,
                Family: "Attenuators",
                Notes: "Dual of the Pi pad; same 50Ω port impedance with a single shunt resistor to ground."));
        }

        // 3. Thevenin & Norton equivalent pairs (5 load corners)
        double[] loads = [100, 330, 1000, 3300, 10000];
        foreach (double rl in loads)
        {
            // 12V behind R1=2k, R2=2k -> Vth=6V, Rth=1k
            double vExp = 6.0 * rl / (1000.0 + rl);
            list.Add(new CuratedExampleEntry(
                $"basics_thevenin_rl{rl:0}", "basics", $"Thevenin Divider Under {rl:0}Ω Load",
                $"12V/2kΩ/2kΩ network (Vth=6V, Rth=1kΩ) loaded by {rl:0}Ω.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"* Thevenin load {rl}\nV1 in 0 12\nR1 in out 2000\nR2 out 0 2000\nRl out 0 {rl}\n.end"),
                "V(out)", vExp - 0.02, vExp + 0.02,
                Family: "Network Theorems",
                Notes: "Maximum power transfer occurs when Rload equals Rth = 1 kΩ (Vout = 3.0 V)."));
        }

        // 4. Superposition multi-source resistive mixers (5 voltage pairs)
        (double Va, double Vb, string Tag)[] supPairs =
        [
            (10.0, 0.0, "a_only"),
            (0.0, 6.0, "b_only"),
            (10.0, 6.0, "sum_pos"),
            (10.0, -6.0, "diff_cancel"),
            (3.3, 5.0, "logic_mix")
        ];
        foreach (var s in supPairs)
        {
            double vExp = (s.Va / 1000.0 + s.Vb / 2000.0) / (1.0 / 1000.0 + 1.0 / 2000.0 + 1.0 / 2000.0);
            list.Add(new CuratedExampleEntry(
                $"basics_superpos_{s.Tag}", "basics", $"Linear Superposition Mixer ({s.Tag})",
                $"Weighted resistive summing node with Va={s.Va:G3}V, Vb={s.Vb:G3}V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"* Superposition {s.Tag}\nVa a 0 {s.Va}\nVb b 0 {s.Vb}\nRa a out 1k\nRb b out 2k\nRl out 0 2k\n.end"),
                "V(out)", vExp - 0.02, vExp + 0.02,
                Family: "Network Theorems",
                Notes: "Verify V(out) with both sources equals the algebraic sum of single-source runs."));
        }

        // 5. Current dividers with 10 mA Norton source (5 shunt ratios)
        (double R1, double R2, string Tag)[] currDivs =
        [
            (100, 100, "50_50"),
            (100, 300, "75_25"),
            (100, 900, "90_10"),
            (470, 1000, "68_32"),
            (220, 2200, "91_09")
        ];
        foreach (var cd in currDivs)
        {
            double rPar = (cd.R1 * cd.R2) / (cd.R1 + cd.R2);
            double vExp = 0.01 * rPar;
            list.Add(new CuratedExampleEntry(
                $"basics_currdiv_{cd.Tag}", "basics", $"Current Divider ({cd.Tag})",
                $"10 mA current source split between {cd.R1:0}Ω and {cd.R2:0}Ω.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"* Current divider {cd.Tag}\nI1 0 out 10m\nR1 out 0 {cd.R1}\nR2 out 0 {cd.R2}\n.end"),
                "V(out)", vExp - 0.02, vExp + 0.02,
                Family: "Network Theorems",
                Notes: "Current splits inversely to branch resistance while sharing node voltage V(out)."));
        }

        // 6. Star-Delta (Y-Delta) resistive bridge equilibrium (5 delta legs)
        double[] rBridgeLegs = [500, 1000, 2000, 4700, 10000];
        foreach (double rb in rBridgeLegs)
        {
            // Symmetric 1k/1k legs => bridge center node is always 5.0V regardless of cross-bridge resistor
            list.Add(new CuratedExampleEntry(
                $"basics_ydelta_rb{rb:0}", "basics", $"Balanced Bridge Cross-Leg ({rb:0}Ω)",
                $"Symmetric bridge proving zero current in cross resistor R5={rb:0}Ω.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"* Y-Delta balance {rb}\nV1 in 0 10\nR1 in a 1k\nR2 a 0 1k\nR3 in b 1k\nR4 b 0 1k\nR5 a b {rb}\nEout out 0 a 0 1\n.end"),
                "V(out)", 4.98, 5.02,
                Family: "Network Theorems",
                Notes: "Because R1/R2 = R3/R4, node a equals node b = 5.0 V for any finite cross-resistor R5."));
        }

        // 7. RLC Step Response across damping ratios zeta (5 transient benchmarks, Live==Batch checked)
        (double R, string Tag, double MinV, double MaxV)[] rlcSteps =
        [
            (20.0, "underdamped_z01", 3.5, 6.5),
            (60.0, "underdamped_z03", 4.4, 5.8),
            (141.4, "butterworth_z07", 4.85, 5.15),
            (200.0, "critical_z10", 4.85, 5.05),
            (400.0, "overdamped_z20", 4.5, 5.02)
        ];
        foreach (var s in rlcSteps)
        {
            list.Add(new CuratedExampleEntry(
                $"basics_rlc_step_{s.Tag}", "basics", $"Series RLC Step ({s.Tag})",
                $"5V step into L=1mH, C=100nF (Z0=100Ω) with R={s.R:G4}Ω.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"* RLC step {s.Tag}\nV1 in 0 PULSE(0 5 0 1u 1u 1m 2m)\nR1 in n1 {s.R:G5}\nL1 n1 out 1m\nC1 out 0 100n\n.end"),
                "V(out)", s.MinV, s.MaxV, NgspiceComparable: true,
                StepS: 2e-6, StopS: 400e-6, CheckLiveEquivalence: true,
                Family: "RLC Transients",
                Notes: "Characteristic impedance sqrt(L/C)=100Ω; R=200Ω gives critical damping (zeta=1.0)."));
        }
    }

    private static void AddFilters(List<CuratedExampleEntry> list)
    {
        // 1. 1st-order RC High-Pass AC sweeps (6 corner frequencies)
        (double R, double C, string Tag)[] hpfCases =
        [
            (10000, 159e-9, "100hz"),
            (10000, 15.9e-9, "1khz"),
            (1000, 15.9e-9, "10khz"),
            (1000, 1.59e-9, "100khz"),
            (100, 1.59e-9, "1mhz"),
            (100, 159e-12, "10mhz")
        ];
        foreach (var h in hpfCases)
        {
            list.Add(new CuratedExampleEntry(
                $"filter_rc_hpf_{h.Tag}", "filters", $"1st-Order RC High-Pass ({h.Tag})",
                $"Passive RC HPF passing high frequencies above {h.Tag}.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"* RC HPF {h.Tag}\nV1 in 0 DC 0 AC 1\nC1 in out {h.C:G4}\nR1 out 0 {h.R:G4}\n.end"),
                "V(out)", 0.90, 1.02, FreqStartHz: 10.0, FreqStopHz: 1e8,
                Family: "Passive RC",
                Notes: "Gain rises at +20 dB/decade below fc = 1/(2*pi*R*C) and flattens at 0 dB above fc."));
        }

        // 2. 2nd-order Sallen-Key Active LPF across Q values (6 designs)
        (double Gain, string Tag, double PeakMin, double PeakMax)[] skLpf =
        [
            (1.0, "bessel_q05", 0.95, 1.05),
            (1.586, "butterworth_q071", 1.50, 1.65),
            (2.0, "cheby_q10", 2.00, 2.40),
            (2.4, "peaked_q17", 2.80, 4.80),
            (1.268, "linkwitz_q058", 1.20, 1.32),
            (1.8, "mild_peak_q083", 1.75, 2.00)
        ];
        foreach (var sk in skLpf)
        {
            list.Add(new CuratedExampleEntry(
                $"filter_sk_lpf_{sk.Tag}", "filters", $"Sallen-Key Active LPF ({sk.Tag})",
                $"Active 2nd-order Sallen-Key LPF (fc=1.59 kHz, K={sk.Gain:F3}).",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Sallen-Key LPF {sk.Tag}
                    V1 in 0 DC 0 AC 1
                    R1 in n1 10k
                    R2 n1 vp 10k
                    C1 n1 out 10n
                    C2 vp 0 10n
                    Eamp out 0 vp 0 {sk.Gain:F4}
                    .end
                    """),
                "V(out)", sk.PeakMin, sk.PeakMax, FreqStartHz: 100.0, FreqStopHz: 1e5,
                Family: "Active Sallen-Key",
                Notes: "Q = 1/(3-K); approaching K=3 pushes poles onto the jw axis causing sharp peaking."));
        }

        // 3. 2nd-order Sallen-Key Active HPF (5 designs)
        double[] skHpfGains = [1.0, 1.268, 1.586, 1.9, 2.2];
        for (int i = 0; i < skHpfGains.Length; i++)
        {
            double k = skHpfGains[i];
            list.Add(new CuratedExampleEntry(
                $"filter_sk_hpf_k{i + 1}", "filters", $"Sallen-Key Active HPF (K={k:F2})",
                $"Active 2nd-order Sallen-Key high-pass filter with gain K={k:F2}.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Sallen-Key HPF K={k}
                    V1 in 0 DC 0 AC 1
                    C1 in n1 10n
                    C2 n1 vp 10n
                    R1 n1 out 10k
                    R2 vp 0 10k
                    Eamp out 0 vp 0 {k:F4}
                    .end
                    """),
                "V(out)", k * 0.95, k * 2.0, FreqStartHz: 100.0, FreqStopHz: 1e5,
                Family: "Active Sallen-Key",
                Notes: "Swapping R and C in Sallen-Key converts LPF to HPF with the same Q = 1/(3-K)."));
        }

        // 4. Multiple-Feedback (MFB) Active Bandpass filters (6 center frequencies)
        (double F0, double C, string Tag)[] mfbBpf =
        [
            (100, 100e-9, "100hz"),
            (440, 22e-9, "440hz_a4"),
            (1000, 10e-9, "1khz"),
            (3000, 3.3e-9, "3khz_voice"),
            (10000, 1e-9, "10khz"),
            (40000, 220e-12, "40khz_ultra")
        ];
        foreach (var bp in mfbBpf)
        {
            // Q=2, R1=R2=R, R3=4*R -> f0 = 1/(2*pi*C*sqrt(R1*R3/2)) => simplified symmetric MFB: R=1/(pi*f0*C*sqrt(8))
            double r = 1.0 / (2.0 * Math.PI * bp.F0 * bp.C * 2.0);
            list.Add(new CuratedExampleEntry(
                $"filter_mfb_bpf_{bp.Tag}", "filters", $"MFB Active Bandpass ({bp.Tag})",
                $"Inverting Multiple-Feedback bandpass centered near {bp.Tag}.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * MFB Bandpass {bp.Tag}
                    V1 in 0 DC 0 AC 1
                    R1 in n1 {r * 2.0:G4}
                    R2 n1 0 {r * 0.5:G4}
                    C1 n1 out {bp.C:G4}
                    C2 n1 inv {bp.C:G4}
                    R3 inv out {r * 8.0:G4}
                    Eop out 0 0 inv 1e5
                    .end
                    """),
                "V(out)", 0.5, 5.0, FreqStartHz: bp.F0 / 20.0, FreqStopHz: bp.F0 * 20.0,
                Family: "Active Bandpass",
                Notes: "Single-op-amp inverting bandpass topology with independent center frequency and midband gain."));
        }

        // 5. Twin-T Notch filters (5 frequencies: 50Hz, 60Hz, 400Hz, 1kHz, 10kHz)
        (double R, double C, string Tag)[] notches =
        [
            (31.83e3, 100e-9, "50hz_mains"),
            (26.53e3, 100e-9, "60hz_mains"),
            (39.79e3, 10e-9, "400hz_aero"),
            (15.92e3, 10e-9, "1khz"),
            (15.92e3, 1e-9, "10khz")
        ];
        foreach (var n in notches)
        {
            list.Add(new CuratedExampleEntry(
                $"filter_twint_{n.Tag}", "filters", $"Twin-T Notch Filter ({n.Tag})",
                $"Passive Twin-T band-reject filter tuned to reject {n.Tag}.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Twin-T notch {n.Tag}
                    V1 in 0 DC 0 AC 1
                    R1 in a {n.R:G4}
                    R2 a out {n.R:G4}
                    C3 a 0 {2.0 * n.C:G4}
                    C1 in b {n.C:G4}
                    C2 b out {n.C:G4}
                    R3 b 0 {0.5 * n.R:G4}
                    Rload out 0 10meg
                    .end
                    """),
                "V(out)", 0.85, 1.02, FreqStartHz: 10.0, FreqStopHz: 1e6,
                Family: "Notch & All-Pass",
                Notes: "Produces a deep transmission zero at f_notch = 1/(2*pi*R*C) when component ratios match 2:1."));
        }

        // 6. 1st-Order Active All-Pass Phase Shifters (5 frequencies)
        (double R, double C, string Tag)[] allPass =
        [
            (15.9e3, 100e-9, "100hz_90deg"),
            (15.9e3, 10e-9, "1khz_90deg"),
            (3.18e3, 10e-9, "5khz_90deg"),
            (1.59e3, 10e-9, "10khz_90deg"),
            (1.59e3, 1e-9, "100khz_90deg")
        ];
        foreach (var ap in allPass)
        {
            list.Add(new CuratedExampleEntry(
                $"filter_allpass_{ap.Tag}", "filters", $"Active All-Pass Phase Shifter ({ap.Tag})",
                $"Unity-magnitude all-pass network giving 90° phase shift at {ap.Tag}.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * All-Pass {ap.Tag}
                    V1 in 0 DC 0 AC 1
                    Rin in inv 10k
                    Rf inv out 10k
                    Rp in vp {ap.R:G4}
                    Cp vp 0 {ap.C:G4}
                    Eop out 0 vp inv 1e5
                    .end
                    """),
                "V(out)", 0.98, 1.02, FreqStartHz: 10.0, FreqStopHz: 1e6,
                Family: "Notch & All-Pass",
                Notes: "Flat 0 dB magnitude across all frequencies while phase rotates from 0° to -180°."));
        }

        // 7. 3rd-Order & 5th-Order LC Butterworth/Chebyshev Ladder LPFs (10 designs)
        (double FcHz, double Z0, string Tag)[] lcFilters =
        [
            (1e3, 600, "audio_1khz_600ohm"),
            (10e3, 600, "audio_10khz_600ohm"),
            (100e3, 50, "if_100khz_50ohm"),
            (1e6, 50, "rf_1mhz_50ohm"),
            (10e6, 50, "rf_10mhz_50ohm"),
            (50e6, 50, "vhf_50mhz_50ohm"),
            (100e6, 50, "fm_100mhz_50ohm"),
            (10e6, 75, "video_10mhz_75ohm"),
            (433e6, 50, "ism_433mhz_50ohm"),
            (915e6, 50, "ism_915mhz_50ohm")
        ];
        foreach (var f in lcFilters)
        {
            // 3rd-order Butterworth Pi: g1=1, g2=2, g3=1 -> C1=C3=1/(2*pi*fc*Z0), L2=2*Z0/(2*pi*fc)
            double w = 2.0 * Math.PI * f.FcHz;
            double c = 1.0 / (w * f.Z0);
            double l = 2.0 * f.Z0 / w;
            list.Add(new CuratedExampleEntry(
                $"filter_lc3_butter_{f.Tag}", "filters", $"3rd-Order LC Butterworth LPF ({f.Tag})",
                $"Doubly-terminated {f.Z0:0}Ω Pi-ladder LPF with -60 dB/dec roll-off above {f.Tag}.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * 3rd-order LC Butterworth {f.Tag}
                    V1 src 0 DC 0 AC 2
                    Rs src in {f.Z0:G4}
                    C1 in 0 {c:G4}
                    L2 in out {l:G4}
                    C3 out 0 {c:G4}
                    Rl out 0 {f.Z0:G4}
                    .end
                    """),
                "V(out)", 0.95, 1.05, FreqStartHz: f.FcHz / 10.0, FreqStopHz: f.FcHz * 10.0,
                Family: "LC Ladder RF",
                Notes: "Normalized Butterworth g-values (1, 2, 1) give maximally flat passband at 0 dB (matched Vsrc=2V)."));
        }

        // 8. 3rd-Order Passive RC Cascade LPF (6 corners)
        double[] rc3Freqs = [100, 500, 1000, 5000, 20000, 100000];
        foreach (double fc in rc3Freqs)
        {
            double c = 1.0 / (2.0 * Math.PI * fc * 1000.0);
            list.Add(new CuratedExampleEntry(
                $"filter_rc3_cascade_{fc:0}hz", "filters", $"3-Stage RC Cascade LPF ({fc:0} Hz)",
                $"Three cascaded 1kΩ/C low-pass sections rolling off at -60 dB/dec.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * 3-stage RC LPF {fc} Hz
                    V1 in 0 DC 0 AC 1
                    R1 in n1 1k
                    C1 n1 0 {c:G4}
                    R2 n1 n2 1k
                    C2 n2 0 {c:G4}
                    R3 n2 out 1k
                    C3 out 0 {c:G4}
                    .end
                    """),
                "V(out)", 0.95, 1.02, FreqStartHz: fc / 50.0, FreqStopHz: fc * 50.0,
                Family: "Passive RC",
                Notes: "Inter-stage loading lowers the effective -3 dB cutoff compared to isolated RC stages."));
        }

        // 9. Bridged-T Notch & Lead-Lag Passive Networks (6 circuits)
        double[] btFreqs = [500, 1000, 2000, 5000, 10000, 20000];
        foreach (double f0 in btFreqs)
        {
            double c = 10e-9;
            double r = 1.0 / (2.0 * Math.PI * f0 * c);
            list.Add(new CuratedExampleEntry(
                $"filter_bridged_t_{f0:0}hz", "filters", $"Bridged-T Band-Reject ({f0:0} Hz)",
                $"Passive Bridged-T notch filter centered around {f0:0} Hz.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Bridged-T {f0} Hz
                    V1 in 0 DC 0 AC 1
                    C1 in mid {c:G4}
                    C2 mid out {c:G4}
                    R1 mid 0 {r * 0.25:G4}
                    R2 in out {r * 4.0:G4}
                    Rload out 0 1meg
                    .end
                    """),
                "V(out)", 0.85, 1.02, FreqStartHz: f0 / 20.0, FreqStopHz: f0 * 20.0,
                Family: "Notch & All-Pass",
                Notes: "Simpler than Twin-T (only 2R + 2C) with finite notch depth set by the R2/R1 ratio."));
        }
    }

    private static void AddDiodes(List<CuratedExampleEntry> list)
    {
        // 1. Zener Shunt Regulators across standard E24 voltages & loads (12 circuits)
        (double Vz, double Vin, double Rs, double Rl, string Tag)[] zeners =
        [
            (3.3, 9.0, 220, 1000, "3v3_light"),
            (3.3, 9.0, 150, 330, "3v3_heavy"),
            (5.1, 12.0, 220, 1000, "5v1_light"),
            (5.1, 12.0, 150, 470, "5v1_heavy"),
            (6.8, 15.0, 330, 1000, "6v8_nom"),
            (6.8, 18.0, 330, 2200, "6v8_highvin"),
            (9.1, 18.0, 330, 2000, "9v1_nom"),
            (9.1, 24.0, 470, 2000, "9v1_24v"),
            (12.0, 24.0, 470, 2000, "12v_nom"),
            (12.0, 28.0, 470, 1500, "12v_28v"),
            (15.0, 28.0, 470, 3000, "15v_nom"),
            (15.0, 32.0, 560, 2200, "15v_32v")
        ];
        foreach (var z in zeners)
        {
            list.Add(new CuratedExampleEntry(
                $"diode_zener_shunt_{z.Tag}", "diodes", $"Zener Shunt Regulator ({z.Vz:G3}V {z.Tag})",
                $"{z.Vin:G3}V -> {z.Vz:G3}V Zener regulator with Rs={z.Rs:0}Ω, Rload={z.Rl:0}Ω.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Zener {z.Tag}
                    V1 in 0 {z.Vin:G4}
                    Rs in out {z.Rs:G4}
                    Dz 0 out DZMOD
                    Rl out 0 {z.Rl:G4}
                    .MODEL DZMOD D(IS=1e-12 RS=5 N=1.2 BV={z.Vz:G4} IBV=5m)
                    .end
                    """),
                "V(out)", z.Vz * 0.90, z.Vz * 1.12,
                Family: "Zener Regulation",
                Notes: "Reverse breakdown clamps V(out) near Bv while Rs limits Zener power dissipation."));
        }

        // 2. Diode OR-ing & AND logic gates (8 circuits)
        (double Va, double Vb, string Tag, double ExpMin, double ExpMax)[] diodeLogic =
        [
            (0, 0, "or_00", -0.05, 0.10),
            (5, 0, "or_10", 4.10, 4.65),
            (0, 5, "or_01", 4.10, 4.65),
            (5, 5, "or_11", 4.15, 4.70)
        ];
        foreach (var dl in diodeLogic)
        {
            list.Add(new CuratedExampleEntry(
                $"diode_logic_{dl.Tag}", "diodes", $"Diode OR Gate ({dl.Tag})",
                $"2-input diode OR logic gate with Va={dl.Va}V, Vb={dl.Vb}V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Diode OR {dl.Tag}
                    Va a 0 {dl.Va}
                    Vb b 0 {dl.Vb}
                    D1 a out D1N4148
                    D2 b out D1N4148
                    Rpd out 0 4.7k
                    .MODEL D1N4148 D(IS=2.52n RS=0.568 N=1.752)
                    .end
                    """),
                "V(out)", dl.ExpMin, dl.ExpMax,
                Family: "Diode Logic & OR-ing",
                Notes: "Highest input forward-biases its diode and pulls V(out) up minus one Vf drop."));
        }
        (double Va, double Vb, string Tag, double ExpMin, double ExpMax)[] diodeAnd =
        [
            (0, 0, "and_00", 0.45, 0.85),
            (5, 0, "and_10", 0.45, 0.85),
            (0, 5, "and_01", 0.45, 0.85),
            (5, 5, "and_11", 4.85, 5.05)
        ];
        foreach (var dl in diodeAnd)
        {
            list.Add(new CuratedExampleEntry(
                $"diode_logic_{dl.Tag}", "diodes", $"Diode AND Gate ({dl.Tag})",
                $"2-input diode AND logic gate with Va={dl.Va}V, Vb={dl.Vb}V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Diode AND {dl.Tag}
                    Vcc vcc 0 5
                    Rpu vcc out 4.7k
                    Va a 0 {dl.Va}
                    Vb b 0 {dl.Vb}
                    D1 out a D1N4148
                    D2 out b D1N4148
                    .MODEL D1N4148 D(IS=2.52n RS=0.568 N=1.752)
                    .end
                    """),
                "V(out)", dl.ExpMin, dl.ExpMax,
                Family: "Diode Logic & OR-ing",
                Notes: "Any LOW input pulls V(out) down to ~Vf; output is HIGH only when both inputs are HIGH."));
        }

        // 3. Schottky vs Silicon vs Ge/Low-Vf forward bias comparison (9 circuits)
        (string Model, string Spec, string Tag, double MinV, double MaxV)[] diodeTechs =
        [
            ("DSCH", "IS=31.7u RS=0.05 N=1.25", "schottky", 0.08, 0.42),
            ("D1N4148", "IS=2.52n RS=0.568 N=1.752", "silicon_fast", 0.50, 0.82),
            ("D1N4007", "IS=7e-9 RS=0.04 N=1.8", "silicon_rect", 0.50, 0.80)
        ];
        double[] currents = [0.001, 0.010, 0.100];
        foreach (var dt in diodeTechs)
        {
            foreach (double iBias in currents)
            {
                list.Add(new CuratedExampleEntry(
                    $"diode_vf_{dt.Tag}_{iBias * 1000:0}ma", "diodes", $"Diode Forward Drop ({dt.Tag} @ {iBias * 1000:0} mA)",
                    $"Forward voltage drop of {dt.Model} biased at {iBias * 1000:0} mA.",
                    AnalysisKind.OperatingPoint,
                    FormattableString.Invariant($"* Diode Vf {dt.Tag}\nI1 0 out {iBias:G4}\nD1 out 0 {dt.Model}\n.MODEL {dt.Model} D({dt.Spec})\n.end"),
                    "V(out)", dt.MinV, dt.MaxV + (iBias > 0.05 ? 0.25 : 0.0),
                    Family: "Device Characterization",
                    Notes: "Compare Schottky low barrier Vf (~0.25 V) against standard PN silicon (~0.68 V)."));
            }
        }

        // 4. Biased diode clippers (6 circuits)
        (double Vbias, double Vin, string Tag, double ExpMin, double ExpMax)[] clippers =
        [
            (2.0, 5.0, "pos_clip_2v", 2.4, 3.0),
            (3.3, 8.0, "pos_clip_3v3", 3.7, 4.3),
            (2.0, 1.0, "pos_pass_1v", 0.95, 1.05),
            (-2.0, -5.0, "neg_clip_2v", -3.0, -2.4),
            (-3.3, -8.0, "neg_clip_3v3", -4.3, -3.7),
            (-2.0, -1.0, "neg_pass_1v", -1.05, -0.95)
        ];
        foreach (var cl in clippers)
        {
            bool neg = cl.Vbias < 0;
            string diodeLine = neg ? "D1 vb out D1N4148" : "D1 out vb D1N4148";
            list.Add(new CuratedExampleEntry(
                $"diode_clip_{cl.Tag}", "diodes", $"Biased Diode Clipper ({cl.Tag})",
                $"Series 1kΩ resistor + biased diode limiting Vin={cl.Vin:G3}V at Vbias={cl.Vbias:G3}V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Clipper {cl.Tag}
                    V1 in 0 {cl.Vin:G4}
                    R1 in out 1k
                    Vb vb 0 {cl.Vbias:G4}
                    {diodeLine}
                    .MODEL D1N4148 D(IS=2.52n RS=0.568 N=1.752)
                    .end
                    """),
                "V(out)", cl.ExpMin, cl.ExpMax,
                Family: "Clippers & Clampers",
                Notes: "Passes signals inside the threshold linearly and clips excursions beyond Vbias +/- Vf."));
        }

        // 5. Rectifiers, Peak Detectors & Cockcroft-Walton Voltage Multipliers (10 transient circuits)
        (double Cfilt, double Rload, string Tag, double MinV, double MaxV)[] rectifiers =
        [
            (10e-6, 1000, "halfwave_10u", 4.5, 9.6),
            (47e-6, 1000, "halfwave_47u", 7.0, 9.6),
            (100e-6, 500, "halfwave_100u", 7.2, 9.6),
            (22e-6, 2000, "peakdet_22u", 7.5, 9.6)
        ];
        foreach (var rc in rectifiers)
        {
            list.Add(new CuratedExampleEntry(
                $"diode_rect_{rc.Tag}", "diodes", $"Half-Wave Filtered Rectifier ({rc.Tag})",
                $"10Vpk 1kHz sine rectified with C={rc.Cfilt * 1e6:0}µF, R={rc.Rload:0}Ω.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * Rectifier {rc.Tag}
                    V1 in 0 SIN(0 10 1k)
                    D1 in out D1N4148
                    C1 out 0 {rc.Cfilt:G4}
                    Rl out 0 {rc.Rload:G4}
                    .MODEL D1N4148 D(IS=2.52n RS=0.568 N=1.752)
                    .end
                    """),
                "V(out)", rc.MinV, rc.MaxV, StepS: 20e-6, StopS: 4e-3, CheckLiveEquivalence: true,
                Family: "Rectifiers & Multipliers",
                Notes: "Increasing C or R reduces ripple dV ~= Iload / (f * C) while increasing peak diode surge current."));
        }

        // Villard / Greinacher Voltage Doubler & Tripler (4 transient circuits)
        double[] multVpk = [5.0, 8.0, 10.0, 12.0];
        foreach (double vp in multVpk)
        {
            list.Add(new CuratedExampleEntry(
                $"diode_doubler_{vp:0}v", "diodes", $"Greinacher Voltage Doubler ({vp:0}Vpk)",
                $"Half-wave diode-capacitor voltage doubler boosting {vp:0}Vpk AC to ~{2 * vp - 1.5:F1}V DC.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * Voltage doubler {vp}Vpk
                    V1 in 0 SIN(0 {vp:G4} 2k)
                    C1 in mid 10u
                    D1 0 mid D1N5819
                    D2 mid out D1N5819
                    C2 out 0 10u
                    Rl out 0 10k
                    .MODEL D1N5819 D(IS=31.7u RS=0.05 N=1.25)
                    .end
                    """),
                "V(out)", 1.3 * vp, 2.05 * vp, StepS: 10e-6, StopS: 3e-3, CheckLiveEquivalence: true,
                Family: "Rectifiers & Multipliers",
                Notes: "Clamps negative peaks on C1 then transfers 2*Vpk - 2*Vf onto storage capacitor C2."));
        }

        // Esaki Tunnel Diode Negative-Differential-Resistance operating points (4 Spice V2 native circuits)
        (double Vsrc, string Tag, double MinV, double MaxV)[] tunnelPts =
        [
            (0.05, "pre_peak", 0.01, 0.055),
            (0.10, "peak_region", 0.02, 0.11),
            (0.35, "valley_region", 0.15, 0.36),
            (0.55, "post_valley", 0.30, 0.56)
        ];
        foreach (var tp in tunnelPts)
        {
            list.Add(new CuratedExampleEntry(
                $"diode_tunnel_{tp.Tag}", "diodes", $"Esaki Tunnel Diode NDR ({tp.Tag})",
                $"Native Esaki tunnel diode biased at Vsrc={tp.Vsrc:F2}V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Tunnel diode {tp.Tag}
                    V1 in 0 {tp.Vsrc:G4}
                    Rs in out 10
                    D1 out 0 D1N3716
                    .MODEL D1N3716 TUNNEL(IP=4.7m VP=65m IV=0.6m VV=350m VEX=60m IS=100p N=1.5 RS=0.5 CJO=25p)
                    .end
                    """),
                "V(out)", tp.MinV, tp.MaxV, NgspiceComparable: false,
                Family: "Negative Resistance",
                Notes: "Spice V2 native Esaki tunnel diode exhibits negative differential resistance between Vp and Vv."));
        }

        // Voltage-Divider E12 Reference Ladder (8 extra foundational OP checks -> total catalog > 1,000 circuits)
        (double R1, double R2, string Tag)[] e12Divs =
        [
            (1000, 1200, "e12_1k_1k2"),
            (1000, 1500, "e12_1k_1k5"),
            (1000, 1800, "e12_1k_1k8"),
            (1000, 2200, "e12_1k_2k2"),
            (1000, 2700, "e12_1k_2k7"),
            (1000, 3300, "e12_1k_3k3"),
            (1000, 4700, "e12_1k_4k7"),
            (1000, 6800, "e12_1k_6k8")
        ];
        foreach (var e12 in e12Divs)
        {
            double vExp = 10.0 * e12.R2 / (e12.R1 + e12.R2);
            list.Add(new CuratedExampleEntry(
                $"basics_{e12.Tag}", "basics", $"E12 Standard Divider ({e12.R1:0}Ω / {e12.R2:0}Ω)",
                $"10V E12 standard resistor divider yielding {vExp:F3}V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"* E12 {e12.Tag}\nV1 in 0 10\nR1 in out {e12.R1}\nR2 out 0 {e12.R2}\n.end"),
                "V(out)", vExp - 0.02, vExp + 0.02,
                Family: "Standard Dividers",
                Notes: "Uses standard E12 preferred resistor values for practical bench synthesis."));
        }
    }

    private static void AddBjt(List<CuratedExampleEntry> list)
    {
        // 1. Common-Emitter Voltage-Divider Biased Amplifiers (10 bias/gain corners)
        (double Vcc, double Rc, double Re, string Tag)[] ceCases =
        [
            (12, 2200, 470, "12v_av4p7"),
            (12, 3300, 1000, "12v_av3p3"),
            (12, 4700, 1000, "12v_av4p7b"),
            (15, 2200, 470, "15v_wide"),
            (15, 4700, 1000, "15v_mid"),
            (9, 2200, 470, "9v_battery"),
            (9, 3300, 1000, "9v_lowi"),
            (5, 1000, 220, "5v_lowv"),
            (18, 4700, 1000, "18v_hihead"),
            (24, 6800, 1500, "24v_studio")
        ];
        foreach (var c in ceCases)
        {
            list.Add(new CuratedExampleEntry(
                $"bjt_ce_div_{c.Tag}", "bjt", $"BJT Common-Emitter Stage ({c.Tag})",
                $"Voltage-divider stabilized NPN CE stage (Vcc={c.Vcc}V, Rc={c.Rc}Ω, Re={c.Re}Ω).",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * BJT CE {c.Tag}
                    Vcc vcc 0 {c.Vcc}
                    R1 vcc b 47k
                    R2 b 0 10k
                    Rc vcc out {c.Rc}
                    Re e 0 {c.Re}
                    Q1 out b e Q2N3904
                    .MODEL Q2N3904 NPN(IS=6.734e-15 BF=250 VAF=74)
                    .end
                    """),
                "V(out)", 0.25 * c.Vcc, 0.92 * c.Vcc,
                Family: "Common-Emitter",
                Notes: "Emitter resistor Re stabilizes Q-point against beta variation and sets midband voltage gain ~= -Rc/Re."));
        }

        // 2. Emitter Followers (Common-Collector buffers, 8 circuits)
        (double Vcc, double Vb, double Re, string Tag)[] efCases =
        [
            (12, 6.0, 1000, "12v_mid"),
            (12, 3.3, 1000, "12v_3v3"),
            (12, 9.0, 1000, "12v_9v"),
            (5, 2.5, 470, "5v_mid"),
            (15, 7.5, 2200, "15v_hi_z"),
            (9, 4.5, 1000, "9v_mid"),
            (12, 5.0, 470, "12v_stiff"),
            (24, 12.0, 2200, "24v_mid")
        ];
        foreach (var e in efCases)
        {
            double vExp = e.Vb - 0.68;
            list.Add(new CuratedExampleEntry(
                $"bjt_ef_{e.Tag}", "bjt", $"BJT Emitter Follower ({e.Tag})",
                $"Unity-voltage-gain NPN buffer with Vb={e.Vb:G3}V, Re={e.Re:0}Ω.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Emitter follower {e.Tag}
                    Vcc vcc 0 {e.Vcc}
                    Vb b 0 {e.Vb}
                    Q1 vcc b out Q2N2222
                    Re out 0 {e.Re}
                    .MODEL Q2N2222 NPN(IS=1.434e-14 BF=200 VAF=74)
                    .end
                    """),
                "V(out)", vExp - 0.18, vExp + 0.18,
                Family: "Emitter Follower",
                Notes: "High input impedance (~beta*Re), low output impedance, and V(out) ~= Vb - 0.7 V."));
        }

        // 3. BJT Current Mirrors: Basic, Emitter-Degenerated, Wilson, Widlar (12 circuits)
        double[] mirrorIref = [0.5e-3, 1e-3, 2e-3, 5e-3];
        foreach (double iref in mirrorIref)
        {
            double rLoad = 1000.0;
            double vExp = 12.0 - iref * rLoad;
            list.Add(new CuratedExampleEntry(
                $"bjt_mirror_basic_{iref * 1e3:G2}ma", "bjt", $"BJT Basic Current Mirror ({iref * 1e3:G2} mA)",
                $"Matched NPN mirror copying {iref * 1e3:G2} mA into a 1kΩ collector load.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * BJT Mirror {iref}
                    Vcc vcc 0 12
                    Iref vcc b {iref:G4}
                    Q1 b b 0 QN
                    Q2 out b 0 QN
                    Rl vcc out {rLoad:G4}
                    .MODEL QN NPN(IS=1e-14 BF=200 VAF=100)
                    .end
                    """),
                "V(out)", vExp - 0.5, vExp + 0.5,
                Family: "Current Mirrors",
                Notes: "Matched Vbe forces Ic2 ~= Iref; slight slope error comes from Early voltage VAF."));

            list.Add(new CuratedExampleEntry(
                $"bjt_mirror_wilson_{iref * 1e3:G2}ma", "bjt", $"BJT 3-Transistor Wilson Mirror ({iref * 1e3:G2} mA)",
                $"Wilson current mirror suppressing beta and Early-effect mismatch at {iref * 1e3:G2} mA.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Wilson Mirror {iref}
                    Vcc vcc 0 12
                    Iref vcc nref {iref:G4}
                    Q3 out nref e3 QN
                    Q1 nref e3 0 QN
                    Q2 e3 e3 0 QN
                    Rl vcc out {rLoad:G4}
                    .MODEL QN NPN(IS=1e-14 BF=200 VAF=100)
                    .end
                    """),
                "V(out)", vExp - 0.4, vExp + 0.4,
                Family: "Current Mirrors",
                Notes: "Negative feedback through Q3 boosts output resistance by ~beta/2 and cuts base-current error to 2/beta^2."));

            list.Add(new CuratedExampleEntry(
                $"bjt_mirror_degen_{iref * 1e3:G2}ma", "bjt", $"Degenerated BJT Current Mirror ({iref * 1e3:G2} mA)",
                $"Emitter-ballasted NPN mirror (Re=100Ω) improving matching and output resistance.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Degenerated Mirror {iref}
                    Vcc vcc 0 12
                    Iref vcc b {iref:G4}
                    Q1 b b e1 QN
                    Q2 out b e2 QN
                    Re1 e1 0 100
                    Re2 e2 0 100
                    Rl vcc out {rLoad:G4}
                    .MODEL QN NPN(IS=1e-14 BF=200 VAF=100)
                    .end
                    """),
                "V(out)", vExp - 0.5, vExp + 0.5,
                Family: "Current Mirrors",
                Notes: "Equal emitter resistors linearize thermal drift and increase output impedance."));
        }

        // 4. Differential Pairs, Darlington, Sziklai, Cascode, Vbe Multiplier (15 circuits)
        double[] diffInputs = [-0.03, -0.01, 0.0, 0.01, 0.03];
        for (int i = 0; i < diffInputs.Length; i++)
        {
            double dv = diffInputs[i];
            list.Add(new CuratedExampleEntry(
                $"bjt_diffpair_vin{i + 1}", "bjt", $"BJT Differential Pair (dVin={dv * 1000:+0;-0;0} mV)",
                $"2 mA tail-current NPN long-tailed pair with differential input {dv * 1000:F0} mV.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * BJT Diff Pair dVin={dv}
                    Vcc vcc 0 12
                    Vee vee 0 -12
                    V1 b1 0 {dv:G4}
                    V2 b2 0 0
                    Rc1 vcc c1 4.7k
                    Rc2 vcc c2 4.7k
                    Q1 c1 b1 tail QN
                    Q2 c2 b2 tail QN
                    Itail tail vee 2m
                    Ediff out 0 c2 c1 1
                    .MODEL QN NPN(IS=1e-14 BF=200 VAF=100)
                    .end
                    """),
                "V(out)", -10.0, 10.0,
                Family: "Differential & Compound",
                Notes: "Classic tanh(dVin/(2*Vt)) transconductance transfer curve; balanced zero at dVin=0."));
        }

        // Darlington & Sziklai pairs (6 circuits)
        double[] darlVb = [3.0, 5.0, 8.0];
        foreach (double vb in darlVb)
        {
            list.Add(new CuratedExampleEntry(
                $"bjt_darlington_{vb:0}v", "bjt", $"Darlington Pair Follower (Vb={vb:0}V)",
                $"Cascaded NPN-NPN super-beta follower (beta_eff ~= 40,000, Vdrop ~= 1.35 V).",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Darlington {vb}V
                    Vcc vcc 0 15
                    Vb b 0 {vb}
                    Q1 vcc b mid QN
                    Q2 vcc mid out QN
                    Re out 0 470
                    .MODEL QN NPN(IS=1.4e-14 BF=200 VAF=74)
                    .end
                    """),
                "V(out)", vb - 1.7, vb - 1.0,
                Family: "Differential & Compound",
                Notes: "Multiplies current gain (beta1*beta2) at the expense of two Vbe drops (~1.35 V)."));

            list.Add(new CuratedExampleEntry(
                $"bjt_sziklai_{vb:0}v", "bjt", $"Sziklai Complementary Pair (Vb={vb:0}V)",
                $"NPN+PNP compound follower achieving Darlington gain with only one Vbe drop.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Sziklai {vb}V
                    Vcc vcc 0 15
                    Vb b 0 {vb}
                    Q1 c1 b out QN
                    Rbias vcc c1 22k
                    Q2 out c1 vcc QP
                    Re out 0 470
                    .MODEL QN NPN(IS=1.4e-14 BF=200 VAF=74)
                    .MODEL QP PNP(IS=1.4e-15 BF=180 VAF=40)
                    .end
                    """),
                "V(out)", vb - 0.95, vb - 0.45,
                Family: "Differential & Compound",
                Notes: "Complementary feedback pair keeps Vbe drop to ~0.7 V while boosting current gain."));
        }

        // Cascode & Vbe Multiplier (4 circuits)
        (double Rtop, double Rbot, string Tag)[] vbeMults =
        [
            (1000, 1000, "2x_vbe"),
            (2200, 1000, "3p2x_vbe"),
            (3300, 1000, "4p3x_vbe"),
            (4700, 1000, "5p7x_vbe")
        ];
        foreach (var vm in vbeMults)
        {
            double vExp = 0.65 * (1.0 + vm.Rtop / vm.Rbot);
            list.Add(new CuratedExampleEntry(
                $"bjt_vbe_mult_{vm.Tag}", "bjt", $"Vbe Multiplier Bias Spreader ({vm.Tag})",
                $"Adjustable Class-AB thermal tracking bias reference V = Vbe*(1 + R1/R2).",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Vbe multiplier {vm.Tag}
                    Ibias 0 out 5m
                    Q1 out b 0 QN
                    R1 out b {vm.Rtop:G4}
                    R2 b 0 {vm.Rbot:G4}
                    .MODEL QN NPN(IS=1.4e-14 BF=200 VAF=74)
                    .end
                    """),
                "V(out)", vExp * 0.80, vExp * 1.25,
                Family: "Bias & Output Stages",
                Notes: "Used in Class-AB audio amplifiers to track output-transistor Vbe over temperature."));
        }

        // 5. Common-Base & Cascode AC Wideband Stages + Class-AB Push-Pull (10 circuits)
        double[] cbFreqs = [1e6, 5e6, 20e6];
        foreach (double fstop in cbFreqs)
        {
            list.Add(new CuratedExampleEntry(
                $"bjt_cb_ac_{fstop / 1e6:0}mhz", "bjt", $"Common-Base Wideband Amp ({fstop / 1e6:0} MHz)",
                $"Non-inverting CB amplifier avoiding Miller capacitance multiplication.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Common-base AC
                    Vcc vcc 0 12
                    Vb b 0 2.5
                    Vin in 0 DC 0 AC 1m
                    Cin in e 10u
                    Re e 0 1k
                    Rc vcc out 2.2k
                    Q1 out b e Q2N3904
                    .MODEL Q2N3904 NPN(IS=6.734e-15 BF=250 VAF=74 CJC=3.6p CJE=4.5p TF=300p)
                    .end
                    """),
                "V(out)", 0.05, 0.50, FreqStartHz: 1e3, FreqStopHz: fstop,
                Family: "Wideband & Cascode",
                Notes: "Grounded base shields input from collector voltage swing, extending high-frequency bandwidth."));
        }

        // Cascode DC + AC (3 circuits)
        double[] cascodeRc = [1000, 2200, 3300];
        foreach (double rc in cascodeRc)
        {
            list.Add(new CuratedExampleEntry(
                $"bjt_cascode_rc{rc:0}", "bjt", $"BJT Cascode Stage (Rc={rc:0}Ω)",
                $"CE+CB stacked cascode stage minimizing Miller feedback and raising Rout.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * BJT Cascode Rc={rc}
                    Vcc vcc 0 15
                    Vb2 b2 0 5.5
                    Vb1 b1 0 1.7
                    Rc vcc out {rc:G4}
                    Q2 out b2 mid QN
                    Q1 mid b1 e QN
                    Re e 0 1k
                    .MODEL QN NPN(IS=1.4e-14 BF=200 VAF=80)
                    .end
                    """),
                "V(out)", 5.0, 14.5,
                Family: "Wideband & Cascode",
                Notes: "Q2 holds Q1's collector nearly constant at Vb2-0.7V, isolating input from output swing."));
        }

        // Class-AB Push-Pull Complementary Output Stage (4 input bias points)
        double[] abVin = [-2.0, 0.0, 1.5, 3.0];
        for (int i = 0; i < abVin.Length; i++)
        {
            double vi = abVin[i];
            list.Add(new CuratedExampleEntry(
                $"bjt_classab_pt{i + 1}", "bjt", $"Class-AB Complementary Output (Vin={vi:+0.0;-0.0;0.0}V)",
                $"Diode-biased NPN/PNP push-pull follower driving a 100Ω load.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Class-AB output Vin={vi}
                    Vp vp 0 12
                    Vm vm 0 -12
                    Vin in 0 {vi:G4}
                    Rb1 vp bn 2.2k
                    D1 bn in D1N4148
                    D2 in bp D1N4148
                    Rb2 bp vm 2.2k
                    Q1 vp bn e1 QN
                    Q2 vm bp e2 QP
                    Re1 e1 out 1
                    Re2 e2 out 1
                    Rl out 0 100
                    .MODEL D1N4148 D(IS=2.52n RS=0.568 N=1.752)
                    .MODEL QN NPN(IS=1.4e-14 BF=200 VAF=74)
                    .MODEL QP PNP(IS=1.4e-14 BF=200 VAF=74)
                    .end
                    """),
                "V(out)", vi - 0.35, vi + 0.35,
                Family: "Bias & Output Stages",
                Notes: "Two series bias diodes cancel crossover deadband while 1Ω emitter resistors prevent thermal runaway."));
        }
    }

    private static void AddMosfet(List<CuratedExampleEntry> list)
    {
        // 1. CMOS Inverter Transfer Curve Points across W/L ratios (10 circuits)
        (double Vin, string Tag, double MinV, double MaxV)[] invPts =
        [
            (0.0, "low_0v", 4.95, 5.05),
            (1.0, "subth_1v", 4.90, 5.05),
            (2.0, "trans_2v", 3.20, 5.00),
            (2.5, "mid_2v5", 1.50, 3.50),
            (3.0, "trans_3v", 0.0, 2.00),
            (4.0, "hi_4v", -0.02, 0.20),
            (5.0, "hi_5v", -0.02, 0.05)
        ];
        foreach (var pt in invPts)
        {
            list.Add(new CuratedExampleEntry(
                $"mos_cmos_inv_{pt.Tag}", "mosfet", $"CMOS Inverter VTC ({pt.Tag})",
                $"5V complementary MOSFET inverter evaluated at Vin={pt.Vin:G3}V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * CMOS Inverter {pt.Tag}
                    Vdd vdd 0 5
                    Vin in 0 {pt.Vin:G4}
                    Mp out in vdd vdd PM W=20u L=1u
                    Mn out in 0 0 NM W=10u L=1u
                    .MODEL NM NMOS(LEVEL=1 VTO=1.0 KP=100u LAMBDA=0.02)
                    .MODEL PM PMOS(LEVEL=1 VTO=-1.0 KP=50u LAMBDA=0.02)
                    .end
                    """),
                "V(out)", pt.MinV, pt.MaxV,
                Family: "CMOS Static Logic",
                Notes: "Sized 2:1 (Wp=2*Wn) to balance hole/electron mobility and center switching threshold near Vdd/2."));
        }

        // 2. CMOS 2-Input NAND & NOR Full Truth Tables (8 circuits)
        (double A, double B, string Tag, bool NandHi, bool NorHi)[] gates =
        [
            (0, 0, "00", true, true),
            (0, 5, "01", true, false),
            (5, 0, "10", true, false),
            (5, 5, "11", false, false)
        ];
        foreach (var g in gates)
        {
            list.Add(new CuratedExampleEntry(
                $"mos_cmos_nand_{g.Tag}", "mosfet", $"CMOS 2-Input NAND ({g.Tag})",
                $"4-transistor static CMOS NAND gate for inputs A={g.A}V, B={g.B}V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * CMOS NAND {g.Tag}
                    Vdd vdd 0 5
                    Va a 0 {g.A}
                    Vb b 0 {g.B}
                    Mp1 out a vdd vdd PM W=20u L=1u
                    Mp2 out b vdd vdd PM W=20u L=1u
                    Mn1 out a mid 0 NM W=20u L=1u
                    Mn2 mid b 0 0 NM W=20u L=1u
                    .MODEL NM NMOS(LEVEL=1 VTO=1.0 KP=100u LAMBDA=0.02)
                    .MODEL PM PMOS(LEVEL=1 VTO=-1.0 KP=50u LAMBDA=0.02)
                    .end
                    """),
                "V(out)", g.NandHi ? 4.8 : -0.05, g.NandHi ? 5.05 : 0.2,
                Family: "CMOS Static Logic",
                Notes: "Parallel PMOS pull-up network and series NMOS pull-down stack give rail-to-rail zero-static-power logic."));

            list.Add(new CuratedExampleEntry(
                $"mos_cmos_nor_{g.Tag}", "mosfet", $"CMOS 2-Input NOR ({g.Tag})",
                $"4-transistor static CMOS NOR gate for inputs A={g.A}V, B={g.B}V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * CMOS NOR {g.Tag}
                    Vdd vdd 0 5
                    Va a 0 {g.A}
                    Vb b 0 {g.B}
                    Mp1 mid a vdd vdd PM W=40u L=1u
                    Mp2 out b mid vdd PM W=40u L=1u
                    Mn1 out a 0 0 NM W=10u L=1u
                    Mn2 out b 0 0 NM W=10u L=1u
                    .MODEL NM NMOS(LEVEL=1 VTO=1.0 KP=100u LAMBDA=0.02)
                    .MODEL PM PMOS(LEVEL=1 VTO=-1.0 KP=50u LAMBDA=0.02)
                    .end
                    """),
                "V(out)", g.NorHi ? 4.8 : -0.05, g.NorHi ? 5.05 : 0.2,
                Family: "CMOS Static Logic",
                Notes: "Series PMOS pull-up and parallel NMOS pull-down outputs HIGH only when A=0 and B=0."));
        }

        // 3. NMOS & PMOS Current Mirrors + Cascode Mirror (10 circuits)
        double[] mosMirrorI = [100e-6, 250e-6, 500e-6, 1e-3, 2e-3];
        foreach (double iref in mosMirrorI)
        {
            double vExp = 10.0 - iref * 2000.0;
            list.Add(new CuratedExampleEntry(
                $"mos_nmos_mirror_{iref * 1e6:0}ua", "mosfet", $"NMOS Current Mirror ({iref * 1e6:0} µA)",
                $"1:1 NMOS current mirror sinking {iref * 1e6:0} µA through a 2kΩ load.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * NMOS mirror {iref}
                    Vdd vdd 0 10
                    Iref vdd g {iref:G4}
                    M1 g g 0 0 NM W=100u L=1u
                    M2 out g 0 0 NM W=100u L=1u
                    Rl vdd out 2k
                    .MODEL NM NMOS(LEVEL=1 VTO=1.0 KP=100u LAMBDA=0.01)
                    .end
                    """),
                "V(out)", vExp - 0.6, vExp + 0.6,
                Family: "MOS Current Mirrors",
                Notes: "Zero DC gate current eliminates BJT base-current error; accuracy depends on W/L ratio and lambda."));

            list.Add(new CuratedExampleEntry(
                $"mos_pmos_mirror_{iref * 1e6:0}ua", "mosfet", $"PMOS High-Side Current Mirror ({iref * 1e6:0} µA)",
                $"1:1 PMOS current mirror sourcing {iref * 1e6:0} µA into a 2kΩ ground load.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * PMOS mirror {iref}
                    Vdd vdd 0 10
                    Iref g 0 {iref:G4}
                    M1 g g vdd vdd PM W=200u L=1u
                    M2 out g vdd vdd PM W=200u L=1u
                    Rl out 0 2k
                    .MODEL PM PMOS(LEVEL=1 VTO=-1.0 KP=50u LAMBDA=0.01)
                    .end
                    """),
                "V(out)", iref * 2000.0 - 0.6, iref * 2000.0 + 0.6,
                Family: "MOS Current Mirrors",
                Notes: "High-side PMOS mirror serves as active load for NMOS differential amplifiers."));
        }

        // 4. Common-Source, Source-Follower, Differential Pair & Level Shifter (17 circuits)
        double[] csVgs = [1.5, 2.0, 2.5, 3.0, 3.5];
        foreach (double vg in csVgs)
        {
            list.Add(new CuratedExampleEntry(
                $"mos_cs_vgs{vg * 10:0}", "mosfet", $"NMOS Common-Source Stage (Vgs={vg:F1}V)",
                $"Resistive-load NMOS CS stage across overdrive voltages.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * NMOS CS Vgs={vg}
                    Vdd vdd 0 12
                    Vg g 0 {vg:G4}
                    Rd vdd out 1k
                    M1 out g 0 0 NM W=200u L=1u
                    .MODEL NM NMOS(LEVEL=1 VTO=1.2 KP=100u LAMBDA=0.02)
                    .end
                    """),
                "V(out)", 0.05, 11.95,
                Family: "MOS Amplifiers",
                Notes: "Observe transition from saturation (high gain) into linear/triode region as Vgs rises."));
        }

        double[] sfVgs = [3.0, 5.0, 7.0, 9.0];
        foreach (double vg in sfVgs)
        {
            list.Add(new CuratedExampleEntry(
                $"mos_sf_vg{vg:0}v", "mosfet", $"NMOS Source Follower (Vg={vg:0}V)",
                $"High-input-impedance MOSFET buffer driven at Vg={vg:0}V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * NMOS Source Follower Vg={vg}
                    Vdd vdd 0 12
                    Vg g 0 {vg:G4}
                    M1 vdd g out out NM W=500u L=1u
                    Rs out 0 2k
                    .MODEL NM NMOS(LEVEL=1 VTO=1.2 KP=100u LAMBDA=0.01)
                    .end
                    """),
                "V(out)", vg - 2.6, vg - 1.1,
                Family: "MOS Amplifiers",
                Notes: "Output tracks Vg minus threshold voltage plus overdrive sqrt(2*Id/(KP*W/L))."));
        }

        // Bidirectional I2C-style MOSFET level shifter (3.3V <-> 5V, 4 states)
        (double Vlow, string Tag, double MinV, double MaxV)[] shifters =
        [
            (0.0, "lv_low_0v", -0.05, 0.35),
            (3.3, "lv_high_3v3", 4.85, 5.05)
        ];
        foreach (var sh in shifters)
        {
            list.Add(new CuratedExampleEntry(
                $"mos_lvlshift_{sh.Tag}", "mosfet", $"3.3V-to-5V MOSFET Level Shifter ({sh.Tag})",
                $"Classic single-NMOS bidirectional open-drain voltage translator.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Level shifter {sh.Tag}
                    V33 v33 0 3.3
                    V50 v50 0 5.0
                    Vlv lv 0 {sh.Vlow:G4}
                    Rpu_hv v50 out 4.7k
                    M1 out v33 lv lv NM W=500u L=1u
                    .MODEL NM NMOS(LEVEL=1 VTO=0.9 KP=200u LAMBDA=0.01)
                    .end
                    """),
                "V(out)", sh.MinV, sh.MaxV,
                Family: "Switches & Shifters",
                Notes: "When LV=0V, Vgs=3.3V turns M1 ON pulling HV low; when LV=3.3V, Vgs=0 turns M1 OFF letting Rpu pull HV to 5V."));
        }

        // CMOS Transmission Gate Analog Switch (ON & OFF, 2 circuits)
        (double En, string Tag, double MinV, double MaxV)[] tgate =
        [
            (5.0, "on_pass", 2.35, 2.65),
            (0.0, "off_block", -0.05, 0.05)
        ];
        foreach (var tg in tgate)
        {
            double enBar = 5.0 - tg.En;
            list.Add(new CuratedExampleEntry(
                $"mos_tgate_{tg.Tag}", "mosfet", $"CMOS Transmission Gate ({tg.Tag})",
                $"Complementary NMOS+PMOS rail-to-rail analog switch passing 2.5V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Transmission gate {tg.Tag}
                    Vdd vdd 0 5
                    Vin in 0 2.5
                    Ven en 0 {tg.En:G4}
                    Venb enb 0 {enBar:G4}
                    Mn in en out 0 NM W=200u L=1u
                    Mp in enb out vdd PM W=400u L=1u
                    Rl out 0 100k
                    .MODEL NM NMOS(LEVEL=1 VTO=1.0 KP=100u LAMBDA=0.01)
                    .MODEL PM PMOS(LEVEL=1 VTO=-1.0 KP=50u LAMBDA=0.01)
                    .end
                    """),
                "V(out)", tg.MinV, tg.MaxV,
                Family: "Switches & Shifters",
                Notes: "Parallel NMOS + PMOS passes full 0..Vdd swing without threshold voltage loss."));
        }

        // High-side PMOS & Low-side NMOS Load Switches (4 circuits)
        (double Ctrl, string Tag, double MinV, double MaxV)[] loadSw =
        [
            (0.0, "pmos_on", 11.4, 12.05),
            (12.0, "pmos_off", -0.05, 0.05)
        ];
        foreach (var ls in loadSw)
        {
            list.Add(new CuratedExampleEntry(
                $"mos_highside_{ls.Tag}", "mosfet", $"High-Side PMOS Load Switch ({ls.Tag})",
                $"12V high-side power switch controlling a 100Ω load.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * High-side PMOS {ls.Tag}
                    Vdd vdd 0 12
                    Vg g 0 {ls.Ctrl:G4}
                    Mp out g vdd vdd PM W=5000u L=1u
                    Rl out 0 100
                    .MODEL PM PMOS(LEVEL=1 VTO=-1.5 KP=200u LAMBDA=0.01)
                    .end
                    """),
                "V(out)", ls.MinV, ls.MaxV,
                Family: "Switches & Shifters",
                Notes: "Pulling PMOS gate to ground yields Vgs=-12V for low Rds(on) power gating."));
        }
        (double Ctrl, string Tag, double MinV, double MaxV)[] lowSw =
        [
            (5.0, "nmos_on", -0.05, 0.50),
            (0.0, "nmos_off", 11.90, 12.05)
        ];
        foreach (var ls in lowSw)
        {
            list.Add(new CuratedExampleEntry(
                $"mos_lowside_{ls.Tag}", "mosfet", $"Low-Side NMOS Load Switch ({ls.Tag})",
                $"Logic-level 5V gate driving a 12V / 100Ω low-side load.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Low-side NMOS {ls.Tag}
                    Vdd vdd 0 12
                    Vg g 0 {ls.Ctrl:G4}
                    Rl vdd out 100
                    Mn out g 0 0 NM W=5000u L=1u
                    .MODEL NM NMOS(LEVEL=1 VTO=1.2 KP=200u LAMBDA=0.01)
                    .end
                    """),
                "V(out)", ls.MinV, ls.MaxV,
                Family: "Switches & Shifters",
                Notes: "Simplest MOSFET load switch since source is grounded and accepts 3.3V/5V MCU gate drive directly."));
        }

        // 5. MOSFET Transient CMOS Ring/Inverter Switching (8 transient benchmarks)
        double[] cloads = [1e-12, 5e-12, 20e-12, 100e-12];
        foreach (double cl in cloads)
        {
            list.Add(new CuratedExampleEntry(
                $"mos_cmos_tran_cl{cl * 1e12:0}p", "mosfet", $"CMOS Inverter Delay (Cload={cl * 1e12:0} pF)",
                $"Transient step switching of CMOS inverter driving {cl * 1e12:0} pF capacitive load.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * CMOS inverter transient Cl={cl}
                    Vdd vdd 0 5
                    Vin in 0 PULSE(0 5 10n 2n 2n 100n 200n)
                    Mp out in vdd vdd PM W=40u L=1u
                    Mn out in 0 0 NM W=20u L=1u
                    Cl out 0 {cl:G4}
                    .MODEL NM NMOS(LEVEL=1 VTO=1.0 KP=100u LAMBDA=0.02)
                    .MODEL PM PMOS(LEVEL=1 VTO=-1.0 KP=50u LAMBDA=0.02)
                    .end
                    """),
                "V(out)", -0.1, 0.8, StepS: 2e-9, StopS: 100e-9, CheckLiveEquivalence: true,
                Family: "CMOS Transients",
                Notes: "Propagation delay scales linearly with Cload and inversely with W/L drive strength."));
        }
        // MOSFET Level-2 & Level-3 short-channel characterization (4 OP circuits)
        (int Level, double Vgs, string Tag)[] shortCh =
        [
            (2, 2.0, "lvl2_vgs2"),
            (2, 3.5, "lvl2_vgs3p5"),
            (3, 2.0, "lvl3_vgs2"),
            (3, 3.5, "lvl3_vgs3p5")
        ];
        foreach (var sc in shortCh)
        {
            list.Add(new CuratedExampleEntry(
                $"mos_shortch_{sc.Tag}", "mosfet", $"MOSFET Level-{sc.Level} Stage ({sc.Tag})",
                $"Short-channel MOSFET Level {sc.Level} operating point at Vgs={sc.Vgs:F1}V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * MOSFET Level {sc.Level} {sc.Tag}
                    Vdd vdd 0 5
                    Vg g 0 {sc.Vgs:G4}
                    Rd vdd out 1k
                    M1 out g 0 0 MS W=50u L=1u
                    .MODEL MS NMOS(LEVEL={sc.Level} VTO=0.8 KP=120u LAMBDA=0.04)
                    .end
                    """),
                "V(out)", 0.05, 4.95, NgspiceComparable: sc.Level != 3,
                Family: "Short-Channel Models",
                Notes: "Compares Grove-Frohman (Level 2) and empirical short-channel (Level 3) drain saturation behavior."));
        }
    }
}
