using Spice.Ir;

namespace Spice.Schematic.Examples;

/// <summary>
/// Clean-room programmatic generator for Oscillators, RF &amp; Transmission Lines, Audio,
/// Sensors &amp; Instrumentation, Control Systems, Data Converters, and Analog Logic/Timing (~250 verified circuits).
/// </summary>
internal static class RfMixedAndControlGenerators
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
        AddOscillators(list);
        AddRfAndTlines(list);
        AddAudio(list);
        AddSensorsInstrumentation(list);
        AddControlSystems(list);
        AddDataConverters(list);
        AddAnalogLogicTiming(list);
    }

    private static void AddOscillators(List<CuratedExampleEntry> list)
    {
        // 1. Quartz Crystal Butterworth-Van Dyke (BVD) Series/Parallel Resonance (8 standard frequencies)
        (double FHz, double Lm, double Cm, double Rm, double C0, string Tag)[] xtals =
        [
            (32768, 4500.0, 5.2e-15, 35e3, 1.5e-12, "32khz_rtc"),
            (1e6, 0.85, 29.8e-15, 300, 4.5e-12, "1mhz"),
            (4e6, 0.12, 13.2e-15, 100, 4.0e-12, "4mhz"),
            (8e6, 0.032, 12.4e-15, 60, 3.8e-12, "8mhz_mcu"),
            (12e6, 0.015, 11.7e-15, 45, 3.5e-12, "12mhz_usb"),
            (16e6, 0.009, 11.0e-15, 35, 3.2e-12, "16mhz_avr"),
            (25e6, 0.004, 10.1e-15, 25, 3.0e-12, "25mhz_eth"),
            (48e6, 0.0012, 9.1e-15, 20, 2.8e-12, "48mhz_ble")
        ];
        foreach (var x in xtals)
        {
            list.Add(new CuratedExampleEntry(
                $"osc_xtal_bvd_{x.Tag}", "oscillators", $"Quartz Crystal BVD Resonance ({x.Tag})",
                $"Butterworth-Van Dyke equivalent circuit showing ultra-high-Q series/parallel resonance.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Quartz Crystal BVD {x.Tag}
                    V1 src 0 DC 0 AC 1
                    Rs src in 100
                    Lm in n1 {x.Lm:G4}
                    Cm n1 n2 {x.Cm:G4}
                    Rm n2 out {x.Rm:G4}
                    C0 in out {x.C0:G4}
                    Rl out 0 100
                    .end
                    """),
                "V(out)", 1e-5, 1.0, FreqStartHz: x.FHz * 0.98, FreqStopHz: x.FHz * 1.02,
                Family: "Crystal & Resonators",
                Notes: "Motional branch Lm-Cm-Rm gives series resonance fs; shunt C0 creates antiresonant parallel peak fp just above fs."));
        }

        // 2. Wien Bridge Positive-Feedback Bandpass Network (6 target frequencies)
        double[] wienFreqs = [100, 440, 1000, 2500, 10000, 50000];
        foreach (double f0 in wienFreqs)
        {
            double c = 10e-9;
            double r = 1.0 / (2.0 * Math.PI * f0 * c);
            list.Add(new CuratedExampleEntry(
                $"osc_wien_net_{f0:0}hz", "oscillators", $"Wien Bridge Feedback Network ({f0:0} Hz)",
                $"Series-parallel RC Wien bridge peaking at gain 1/3 (0° phase) at {f0:0} Hz.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Wien Network {f0}Hz
                    V1 in 0 DC 0 AC 1
                    R1 in mid {r:G4}
                    C1 mid out {c:G4}
                    R2 out 0 {r:G4}
                    C2 out 0 {c:G4}
                    .end
                    """),
                "V(out)", 0.25, 0.36, FreqStartHz: f0 / 10.0, FreqStopHz: f0 * 10.0,
                Family: "RC Oscillators",
                Notes: "Barkhausen criterion is met at f0 = 1/(2*pi*R*C) when the sustaining amplifier gain reaches exactly 3.0."));
        }

        // 3. 3-Stage RC Phase-Shift Network (6 frequencies)
        double[] psFreqs = [200, 500, 1000, 3000, 10000, 30000];
        foreach (double f0 in psFreqs)
        {
            double c = 10e-9;
            double r = 1.0 / (2.0 * Math.PI * f0 * c * Math.Sqrt(6.0));
            list.Add(new CuratedExampleEntry(
                $"osc_phaseshift_{f0:0}hz", "oscillators", $"3-Stage RC Phase-Shift Network ({f0:0} Hz)",
                $"Cascaded 3-section CR network providing 180° phase shift with 1/29 attenuation.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * RC Phase Shift {f0}Hz
                    V1 in 0 DC 0 AC 1
                    C1 in n1 {c:G4}
                    R1 n1 0 {r:G4}
                    C2 n1 n2 {c:G4}
                    R2 n2 0 {r:G4}
                    C3 n2 out {c:G4}
                    R3 out 0 {r:G4}
                    .end
                    """),
                "V(out)", 0.15, 1.02, FreqStartHz: f0 / 10.0, FreqStopHz: f0 * 10.0,
                Family: "RC Oscillators",
                Notes: "Inverting amplifier with gain >= 29 closes the loop to sustain sinusoidal oscillation at f0 = 1/(2*pi*R*C*sqrt(6))."));
        }

        // 4. Colpitts & Hartley LC Tank Resonant Circuits (10 AC + 5 Transient)
        (double L, double C1, double C2, string Tag)[] colpitts =
        [
            (100e-6, 10e-9, 10e-9, "225khz"),
            (10e-6, 1e-9, 1e-9, "2p25mhz"),
            (1e-6, 200e-12, 200e-12, "16mhz"),
            (220e-9, 100e-12, 100e-12, "48mhz"),
            (47e-9, 47e-12, 47e-12, "151mhz")
        ];
        foreach (var cp in colpitts)
        {
            double cEq = (cp.C1 * cp.C2) / (cp.C1 + cp.C2);
            double f0 = 1.0 / (2.0 * Math.PI * Math.Sqrt(cp.L * cEq));
            list.Add(new CuratedExampleEntry(
                $"osc_colpitts_tank_{cp.Tag}", "oscillators", $"Colpitts Capacitive-Tap Tank ({cp.Tag})",
                $"Split-capacitor LC tank resonating near {f0 / 1e6:G3} MHz.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Colpitts Tank {cp.Tag}
                    I1 0 out DC 0 AC 1m
                    Rloss out 0 2k
                    L1 out 0 {cp.L:G4}
                    C1 out tap {cp.C1:G4}
                    C2 tap 0 {cp.C2:G4}
                    .end
                    """),
                "V(out)", 0.05, 2.5, FreqStartHz: f0 * 0.5, FreqStopHz: f0 * 2.0,
                Family: "LC Oscillators",
                Notes: "Capacitive divider C1/C2 sets feedback tap ratio while L1 resonates with C1||C2 in series."));
        }

        // Free-ringing LC tanks with initial condition IC=5V (5 transient Live==Batch benchmarks)
        (double L, double C, double Rpar, string Tag)[] lcRings =
        [
            (1e-3, 100e-9, 2000, "16khz_hiq"),
            (100e-6, 100e-9, 1000, "50khz_medq"),
            (470e-6, 47e-9, 5000, "34khz_hiq"),
            (220e-6, 220e-9, 500, "23khz_damped"),
            (10e-3, 10e-9, 10000, "16khz_lowc")
        ];
        foreach (var lr in lcRings)
        {
            list.Add(new CuratedExampleEntry(
                $"osc_lc_ring_{lr.Tag}", "oscillators", $"Damped LC Tank Ringing ({lr.Tag})",
                $"Initial-condition IC=5V LC resonator showing natural oscillation decay.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * LC Ring {lr.Tag}
                    L1 out 0 {lr.L:G4}
                    C1 out 0 {lr.C:G4} IC=5
                    Rp out 0 {lr.Rpar:G4}
                    .end
                    """),
                "V(out)", -5.2, 5.2, StepS: 2e-6, StopS: 200e-6, CheckLiveEquivalence: true,
                Family: "LC Oscillators",
                Notes: "Demonstrates UIC initial capacitor voltage exciting natural frequency f0 = 1/(2*pi*sqrt(L*C))."));
        }

        // Hartley tapped-inductor tanks (5 AC circuits)
        double[] hartleyC = [100e-12, 470e-12, 1e-9, 4.7e-9, 10e-9];
        foreach (double c in hartleyC)
        {
            double lTot = 20e-6;
            double f0 = 1.0 / (2.0 * Math.PI * Math.Sqrt(lTot * c));
            list.Add(new CuratedExampleEntry(
                $"osc_hartley_c{c * 1e12:0}p", "oscillators", $"Hartley Tapped-Inductor Tank (C={c * 1e12:0} pF)",
                $"Split-inductor LC tank (L1=10µH, L2=10µH) resonating near {f0 / 1e3:G3} kHz.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Hartley Tank C={c}
                    I1 0 out DC 0 AC 1m
                    Rp out 0 2k
                    L1 out tap 10u
                    L2 tap 0 10u
                    C1 out 0 {c:G4}
                    .end
                    """),
                "V(out)", 0.05, 2.5, FreqStartHz: f0 * 0.5, FreqStopHz: f0 * 2.0,
                Family: "LC Oscillators",
                Notes: "Dual of Colpitts: inductive voltage divider L1/L2 sets feedback ratio."));
        }
    }

    private static void AddRfAndTlines(List<CuratedExampleEntry> list)
    {
        // 1. Quarter-Wave Transmission Line Impedance Transformers (8 AC circuits)
        (double Zs, double Zl, double F0Hz, string Tag)[] qwXfmrs =
        [
            (50, 100, 100e6, "50_to_100_100m"),
            (50, 200, 100e6, "50_to_200_100m"),
            (50, 75, 100e6, "50_to_75_100m"),
            (75, 300, 100e6, "75_to_300_100m"),
            (50, 100, 433e6, "50_to_100_433m"),
            (50, 100, 915e6, "50_to_100_915m"),
            (50, 100, 2.4e9, "50_to_100_2g4"),
            (50, 25, 500e6, "50_to_25_500m")
        ];
        foreach (var q in qwXfmrs)
        {
            double zq = Math.Sqrt(q.Zs * q.Zl);
            double td = 0.25 / q.F0Hz;
            // Matched voltage at load when Zin=Zs: Vout = Vsrc/2 * sqrt(Zl/Zs) (for Vsrc=2V, Vout = sqrt(Zl/Zs))
            double vExp = Math.Sqrt(q.Zl / q.Zs);
            list.Add(new CuratedExampleEntry(
                $"rf_qwave_{q.Tag}", "rf_tline", $"Quarter-Wave Transformer ({q.Tag})",
                $"Matched lambda/4 transmission line (Z0={zq:F1}Ω) transforming {q.Zl:0}Ω to {q.Zs:0}Ω.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Quarter-Wave {q.Tag}
                    V1 src 0 DC 0 AC 2
                    Rs src in {q.Zs:G4}
                    T1 in 0 out 0 Z0={zq:G5} TD={td:G5}
                    Rl out 0 {q.Zl:G4}
                    .end
                    """),
                "V(out)", vExp * 0.85, vExp * 1.15, FreqStartHz: q.F0Hz * 0.5, FreqStopHz: q.F0Hz * 1.5,
                Family: "Transmission Lines",
                Notes: "At f0 = 1/(4*TD), Z_in = Z0^2 / Z_load = Z_source for zero reflection (S11 -> -inf dB)."));
        }

        // 2. L-Section RF Impedance Matching Networks (10 ISM/VHF/UHF designs)
        (double F0Hz, double Rload, string Tag)[] lMatch =
        [
            (10e6, 200, "10mhz_200ohm"),
            (27e6, 200, "27mhz_cb"),
            (50e6, 200, "50mhz_6m"),
            (100e6, 200, "100mhz_fm"),
            (144e6, 200, "144mhz_2m"),
            (315e6, 200, "315mhz_ism"),
            (433e6, 200, "433mhz_ism"),
            (868e6, 200, "868mhz_eu"),
            (915e6, 200, "915mhz_us"),
            (2.4e9, 200, "2g4_wifi")
        ];
        foreach (var lm in lMatch)
        {
            // Match 50 -> 200 Ohm: Q = sqrt(200/50 - 1) = sqrt(3) = 1.732
            // Xs = Q * 50 = 86.6 Ohm (series L), Xp = 200 / Q = 115.47 Ohm (shunt C)
            double w = 2.0 * Math.PI * lm.F0Hz;
            double l = 86.6025 / w;
            double c = 1.0 / (w * 115.4701);
            list.Add(new CuratedExampleEntry(
                $"rf_lmatch_{lm.Tag}", "rf_tline", $"L-Section RF Match 50Ω->200Ω ({lm.Tag})",
                $"Conjugate LC L-match maximizing power transfer at {lm.Tag}.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * L-Match {lm.Tag}
                    V1 src 0 DC 0 AC 2
                    Rs src in 50
                    L1 in out {l:G4}
                    C1 out 0 {c:G4}
                    Rl out 0 {lm.Rload:G4}
                    .end
                    """),
                "V(out)", 1.7, 2.25, FreqStartHz: lm.F0Hz * 0.5, FreqStopHz: lm.F0Hz * 2.0,
                Family: "Impedance Matching",
                Notes: "At match frequency f0, matched power into 200Ω gives Vout = sqrt(200/50)*1V = 2.0 V (+6 dB voltage step-up)."));
        }

        // 3. Open-Stub & Short-Stub Transmission Line Filters (8 AC circuits)
        double[] stubFreqs = [100e6, 300e6, 1e9, 2.4e9];
        foreach (double f0 in stubFreqs)
        {
            double td = 0.25 / f0;
            list.Add(new CuratedExampleEntry(
                $"rf_open_stub_{f0 / 1e6:G3}m", "rf_tline", $"Quarter-Wave Open-Stub Notch ({f0 / 1e6:G3} MHz)",
                $"Shunt open-circuited lambda/4 stub shorting {f0 / 1e6:G3} MHz to ground.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Open Stub {f0}Hz
                    V1 src 0 DC 0 AC 2
                    Rs src out 50
                    Tstub out 0 open 0 Z0=50 TD={td:G5}
                    Ropen open 0 100meg
                    Rl out 0 50
                    .end
                    """),
                "V(out)", 0.7, 1.05, FreqStartHz: f0 * 0.2, FreqStopHz: f0 * 1.8,
                Family: "Stub Filters",
                Notes: "An open lambda/4 stub transforms an open circuit into a short circuit at f0, creating a sharp bandstop notch."));

            list.Add(new CuratedExampleEntry(
                $"rf_short_stub_{f0 / 1e6:G3}m", "rf_tline", $"Quarter-Wave Short-Stub Bandpass ({f0 / 1e6:G3} MHz)",
                $"Shunt shorted lambda/4 stub acting as an open circuit at {f0 / 1e6:G3} MHz.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Short Stub {f0}Hz
                    V1 src 0 DC 0 AC 2
                    Rs src out 50
                    Tstub out 0 sh 0 Z0=50 TD={td:G5}
                    Rsh sh 0 1m
                    Rl out 0 50
                    .end
                    """),
                "V(out)", 0.85, 1.05, FreqStartHz: f0 * 0.2, FreqStopHz: f0 * 1.8,
                Family: "Stub Filters",
                Notes: "Shorted lambda/4 stub shunts DC and even harmonics while passing the fundamental f0 cleanly."));
        }

        // 4. Transmission-Line TDR Reflections (Matched, Open, Short, Mismatched, 8 transient circuits)
        (double Rl, string Tag, double MinV, double MaxV)[] tdrLoads =
        [
            (50, "matched_50", 0.90, 1.10),
            (10000, "open_2x", 1.80, 2.10),
            (0.5, "short_0v", -0.10, 0.15),
            (150, "highz_150", 1.35, 1.65),
            (25, "lowz_25", 0.55, 0.78),
            (75, "coax_75", 1.08, 1.32),
            (100, "diff_100", 1.20, 1.45),
            (10, "heavy_10", 0.22, 0.45)
        ];
        foreach (var t in tdrLoads)
        {
            list.Add(new CuratedExampleEntry(
                $"rf_tdr_{t.Tag}", "rf_tline", $"TDR Reflection Step ({t.Tag})",
                $"2V step into 50Ω coax (TD=10ns) terminated by Rl={t.Rl:G4}Ω.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * TDR {t.Tag}
                    V1 src 0 PULSE(0 2 0 500p 500p 50n 100n)
                    Rs src in 50
                    T1 in 0 out 0 Z0=50 TD=10n
                    Rl out 0 {t.Rl:G4}
                    .end
                    """),
                "V(out)", t.MinV, t.MaxV, StepS: 500e-12, StopS: 30e-9, CheckLiveEquivalence: true,
                Family: "TDR & Reflections",
                Notes: "Reflection coefficient Gamma = (Rl - Z0)/(Rl + Z0); open end doubles incident wave while matched 50Ω shows zero reflection."));
        }

        // 5. RF Bias Tee, Resistive Power Splitter & Lossy LTRA Cables (11 circuits)
        double[] biasTeeFreqs = [1e6, 10e6, 100e6, 500e6];
        foreach (double f in biasTeeFreqs)
        {
            list.Add(new CuratedExampleEntry(
                $"rf_biastee_{f / 1e6:0}m", "rf_tline", $"RF Bias Tee Isolation ({f / 1e6:0} MHz)",
                $"Separates DC bias rail (+5V via choke L) from AC RF port (via blocking cap C).",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * RF Bias Tee {f}Hz
                    Vrf src 0 DC 0 AC 2
                    Rs src in 50
                    Cblk in out 100n
                    Vdc dc 0 5
                    Lchk dc out 100u
                    Rl out 0 50
                    .end
                    """),
                "V(out)", 0.90, 1.05, FreqStartHz: f / 5.0, FreqStopHz: f * 5.0,
                Family: "RF Building Blocks",
                Notes: "Blocking capacitor keeps DC out of the RF source while RF choke blocks RF leakage into the DC supply."));
        }
        // 3-port Resistive 6 dB Power Splitter (3 impedance standards: 50, 75, 100 Ohm)
        double[] zSplit = [50, 75, 100];
        foreach (double z in zSplit)
        {
            double rStar = z / 3.0;
            list.Add(new CuratedExampleEntry(
                $"rf_splitter_{z:0}ohm", "rf_tline", $"{z:0}Ω Resistive 6 dB Power Splitter",
                $"Broadband matched 3-resistor star splitter (R={rStar:F1}Ω) with -6 dB insertion loss.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Resistive Splitter {z} Ohm
                    V1 src 0 2
                    Rs src p1 {z:G4}
                    R1 p1 mid {rStar:G5}
                    R2 mid out {rStar:G5}
                    R3 mid p3 {rStar:G5}
                    Rl2 out 0 {z:G4}
                    Rl3 p3 0 {z:G4}
                    .end
                    """),
                "V(out)", 0.48, 0.52,
                Family: "RF Building Blocks",
                Notes: "Matches all three ports across DC to GHz with exact 0.5x (-6 dB) voltage transfer to each output."));
        }
        // Lossy LTRA coax cables across lengths (4 AC circuits)
        double[] ltraLen = [1.0, 5.0, 10.0, 25.0];
        foreach (double len in ltraLen)
        {
            list.Add(new CuratedExampleEntry(
                $"rf_ltra_len{len:0}m", "rf_tline", $"Lossy LTRA Coax Cable ({len:0} m)",
                $"Distributed RLGC lossy transmission line (50Ω, R=0.5Ω/m, L=250nH/m, C=100pF/m).",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Lossy LTRA {len}m
                    V1 src 0 DC 0 AC 2
                    Rs src in 50
                    O1 in 0 out 0 COAX
                    Rl out 0 50
                    .MODEL COAX LTRA(R=0.5 L=250n C=100p LEN={len:G4})
                    .end
                    """),
                "V(out)", 0.50, 1.02, FreqStartHz: 1e5, FreqStopHz: 1e7,
                Family: "Transmission Lines",
                Notes: "Captures distributed series resistance attenuation along long coaxial runs."));
        }
    }

    private static void AddAudio(List<CuratedExampleEntry> list)
    {
        // 1. RIAA Phono Preamp Equalization Network (5 AC sweep bands)
        double[] riaaF = [20, 50, 100, 500, 1000];
        foreach (double fstart in riaaF)
        {
            list.Add(new CuratedExampleEntry(
                $"audio_riaa_from{fstart:0}hz", "audio", $"Passive RIAA Phono De-Emphasis (from {fstart:0} Hz)",
                $"Standard 3180µs / 318µs / 75µs vinyl playback equalization curve.",
                AnalysisKind.Ac,
                """
                * Passive RIAA Network
                V1 in 0 DC 0 AC 1
                R1 in out 47k
                C1 out 0 6.8n
                R2 out n1 4.7k
                C2 n1 0 68n
                Rload out 0 1meg
                .end
                """,
                "V(out)", 0.05, 1.02, FreqStartHz: fstart, FreqStopHz: 20e3,
                Family: "Equalizers & Tone",
                Notes: "Provides +20 dB bass boost relative to 1 kHz and -20 dB treble cut matching RIAA vinyl mastering."));
        }

        // 2. Passive 2-Way Loudspeaker Crossovers (Butterworth & Linkwitz-Riley, 8 AC circuits)
        (double Fc, double Rspk, string Tag)[] xovers =
        [
            (1000, 8, "1khz_8ohm"),
            (2000, 8, "2khz_8ohm"),
            (3000, 8, "3khz_8ohm"),
            (2500, 4, "2k5_4ohm")
        ];
        foreach (var x in xovers)
        {
            double w = 2.0 * Math.PI * x.Fc;
            double l = Math.Sqrt(2.0) * x.Rspk / w;
            double c = 1.0 / (Math.Sqrt(2.0) * w * x.Rspk);
            list.Add(new CuratedExampleEntry(
                $"audio_xover_woofer_{x.Tag}", "audio", $"2nd-Order Woofer Crossover ({x.Tag})",
                $"Passive LC Butterworth low-pass crossover for {x.Rspk:0}Ω woofer at {x.Fc:0} Hz.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"* Woofer Xover {x.Tag}\nV1 in 0 DC 0 AC 1\nL1 in out {l:G4}\nC1 out 0 {c:G4}\nRspk out 0 {x.Rspk:G4}\n.end"),
                "V(out)", 0.95, 1.05, FreqStartHz: 20.0, FreqStopHz: 20e3,
                Family: "Crossovers",
                Notes: "Splits low frequencies to the woofer with -12 dB/octave roll-off above fc."));

            list.Add(new CuratedExampleEntry(
                $"audio_xover_tweeter_{x.Tag}", "audio", $"2nd-Order Tweeter Crossover ({x.Tag})",
                $"Passive CL Butterworth high-pass crossover protecting {x.Rspk:0}Ω tweeter below {x.Fc:0} Hz.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"* Tweeter Xover {x.Tag}\nV1 in 0 DC 0 AC 1\nC1 in out {c:G4}\nL1 out 0 {l:G4}\nRspk out 0 {x.Rspk:G4}\n.end"),
                "V(out)", 0.95, 1.05, FreqStartHz: 20.0, FreqStopHz: 20e3,
                Family: "Crossovers",
                Notes: "Blocks destructive low-frequency bass energy from reaching the tweeter voice coil."));
        }

        // 3. Baxandall Active Tone Control (Bass/Treble boost & cut settings, 6 AC circuits)
        (double Rbass1, double Rbass2, string Tag)[] tonePresets =
        [
            (10000, 10000, "flat"),
            (1000, 19000, "bass_boost"),
            (19000, 1000, "bass_cut"),
            (2200, 18000, "warm"),
            (15000, 5000, "tight"),
            (5000, 15000, "loudness")
        ];
        foreach (var tp in tonePresets)
        {
            list.Add(new CuratedExampleEntry(
                $"audio_baxandall_{tp.Tag}", "audio", $"Baxandall Active Tone Stack ({tp.Tag})",
                $"Classic feedback bass-shelving op-amp tone control preset '{tp.Tag}'.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Baxandall {tp.Tag}
                    V1 in 0 DC 0 AC 1
                    R1 in n1 10k
                    Rb1 n1 inv {tp.Rbass1:G4}
                    Rb2 inv n2 {tp.Rbass2:G4}
                    Cb1 n1 n2 47n
                    R2 n2 out 10k
                    X1 0 inv out OP1P
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", 0.5, 4.0, FreqStartHz: 20.0, FreqStopHz: 20e3,
                Family: "Equalizers & Tone",
                Notes: "Potentiometer wiper position smoothly transitions between shelving bass boost, flat 0 dB, and cut."));
        }

        // 4. Guitar Overdrive Soft & Hard Diode Clippers (8 transient/OP circuits)
        (double Vin, string Tag, double MinV, double MaxV)[] odLevels =
        [
            (0.1, "clean_0v1", -0.80, -0.25),
            (0.5, "crunch_0v5", -0.80, -0.35),
            (1.5, "overdrive_1v5", -0.80, -0.38),
            (-1.5, "overdrive_neg", 0.38, 0.80)
        ];
        foreach (var od in odLevels)
        {
            list.Add(new CuratedExampleEntry(
                $"audio_softclip_{od.Tag}", "audio", $"Tube-Screamer Soft Clipper ({od.Tag})",
                $"Antiparallel feedback diodes gently compressing peaks at Vin={od.Vin:+0.0;-0.0;0.0}V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Soft Clipper {od.Tag}
                    V1 in 0 {od.Vin:G4}
                    Rin in inv 10k
                    Rf inv out 100k
                    D1 inv out D1N4148
                    D2 out inv D1N4148
                    X1 0 inv out OP1P
                    .MODEL D1N4148 D(IS=2.52n RS=0.568 N=1.752)
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", od.MinV, od.MaxV,
                Family: "Audio Effects",
                Notes: "Feedback diodes reduce closed-loop gain smoothly toward unity once |Vout| exceeds ~0.6 V, generating warm odd harmonics."));
        }
        // Asymmetric 2-diode vs 1-diode even-harmonic overdrive (4 levels)
        double[] asymVin = [-1.0, -0.5, 0.5, 1.0];
        for (int i = 0; i < asymVin.Length; i++)
        {
            double v = asymVin[i];
            list.Add(new CuratedExampleEntry(
                $"audio_asym_clip_pt{i + 1}", "audio", $"Asymmetric Overdrive Clipper (Vin={v:+0.0;-0.0;0.0}V)",
                $"Asymmetric 2+1 diode clipping generating tube-like 2nd-order even harmonics.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Asymmetric Clipper Vin={v}
                    V1 in 0 {v:G4}
                    Rin in inv 10k
                    Rf inv out 100k
                    D1 inv mid D1N4148
                    D2 mid out D1N4148
                    D3 out inv D1N4148
                    X1 0 inv out OP1P
                    .MODEL D1N4148 D(IS=2.52n RS=0.568 N=1.752)
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", -2.0, 2.0,
                Family: "Audio Effects",
                Notes: "Two stacked diodes in one direction and one in the other create asymmetric peak compression."));
        }

        // 5. Audio Preamps, Line Mixers & Active Subsonic Filters (8 AC circuits)
        double[] micGains = [10, 20, 40, 60];
        foreach (double gDb in micGains)
        {
            double av = Math.Pow(10.0, gDb / 20.0);
            double rf = (av - 1.0) * 1000.0;
            list.Add(new CuratedExampleEntry(
                $"audio_mic_preamp_{gDb:0}db", "audio", $"Microphone Preamp (+{gDb:0} dB)",
                $"AC-coupled non-inverting microphone preamp with {gDb:0} dB gain.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Mic Preamp +{gDb}dB
                    V1 in 0 DC 0 AC 1m
                    Cin in vp 10u
                    Rbias vp 0 47k
                    Rg inv g1 1k
                    Cg g1 0 100u
                    Rf inv out {rf:G5}
                    X1 vp inv out OP1P
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", av * 0.8e-3, av * 1.1e-3, FreqStartHz: 20.0, FreqStopHz: 20e3,
                Family: "Audio Preamps",
                Notes: "Cg keeps DC gain at unity (minimizing offset) while setting AC gain to 1 + Rf/Rg across 20 Hz-20 kHz."));
        }
        double[] subsonicFc = [15, 20, 30, 80];
        foreach (double fc in subsonicFc)
        {
            double c = 1.0 / (2.0 * Math.PI * fc * 10000.0);
            list.Add(new CuratedExampleEntry(
                $"audio_rumble_hpf_{fc:0}hz", "audio", $"Subsonic Rumble Filter ({fc:0} Hz HPF)",
                $"2nd-order active Butterworth rumble filter removing infrasonic noise below {fc:0} Hz.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Rumble Filter {fc}Hz
                    V1 in 0 DC 0 AC 1
                    C1 in n1 {c:G4}
                    C2 n1 vp {c:G4}
                    R1 n1 out 10k
                    R2 vp 0 10k
                    Eamp out 0 vp 0 1.586
                    .end
                    """),
                "V(out)", 1.50, 1.65, FreqStartHz: 5.0, FreqStopHz: 2000.0,
                Family: "Audio Preamps",
                Notes: "Protects speakers from turntable rumble and mic handling plosives below the audible band."));
        }
    }

    private static void AddSensorsInstrumentation(List<CuratedExampleEntry> list)
    {
        // 1. Strain-Gauge Bridges + INA Readout (Quarter, Half, Full Bridge, 9 OP circuits)
        double[] strainPct = [-2.0, -1.0, 0.0, 1.0, 2.0];
        foreach (double pct in strainPct)
        {
            double rGauge = 350.0 * (1.0 + pct / 100.0);
            double vDiff = 5.0 * (rGauge / (350.0 + rGauge) - 0.5);
            double vExp = vDiff * 20.0;
            list.Add(new CuratedExampleEntry(
                $"sens_strain_qtr_{pct + 3:0}p", "sensors_instrumentation", $"Quarter-Bridge Strain Gauge ({pct:+0;-0;0}% dR)",
                $"350Ω strain gauge bridge excited by 5V with 20x differential amplifier.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Quarter-Bridge Strain {pct}%
                    Vex ex 0 5
                    R1 ex va 350
                    R2 va 0 350
                    R3 ex vb 350
                    Rgauge vb 0 {rGauge:G5}
                    Eina out 0 vb va 20
                    .end
                    """),
                "V(out)", vExp - 0.02, vExp + 0.02,
                Family: "Strain & Pressure",
                Notes: "Quarter bridge has one active gauge; 20x instrumentation gain scales millivolt imbalance into ADC range."));
        }
        double[] fullStrain = [-1.0, 0.5, 1.0, 2.0];
        foreach (double pct in fullStrain)
        {
            double rPlus = 350.0 * (1.0 + pct / 100.0);
            double rMinus = 350.0 * (1.0 - pct / 100.0);
            double vExp = 5.0 * (pct / 100.0) * 10.0;
            list.Add(new CuratedExampleEntry(
                $"sens_strain_full_{pct + 2:G2}", "sensors_instrumentation", $"Full-Bridge Load Cell ({pct:+0.0;-0.0;0}% dR)",
                $"4-active-arm Wheatstone load cell with 4x sensitivity and zero nonlinearity.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Full-Bridge Load Cell {pct}%
                    Vex ex 0 5
                    R1 ex va {rPlus:G5}
                    R2 va 0 {rMinus:G5}
                    R3 ex vb {rMinus:G5}
                    R4 vb 0 {rPlus:G5}
                    Eina out 0 vb va 10
                    .end
                    """),
                "V(out)", vExp - 0.02, vExp + 0.02,
                Family: "Strain & Pressure",
                Notes: "Full-bridge load cells cancel temperature drift and deliver strictly linear output proportional to dR/R."));
        }

        // 2. Pt100 & Pt1000 RTD Temperature Bridges (8 temperature points)
        (double TempC, double Rpt100)[] rtdPts =
        [
            (-40, 84.27),
            (0, 100.00),
            (25, 109.73),
            (50, 119.40),
            (100, 138.51),
            (150, 157.33),
            (200, 175.86),
            (300, 212.05)
        ];
        foreach (var r in rtdPts)
        {
            double vExp = 0.001 * r.Rpt100 * 10.0; // 1 mA excitation * R * 10x gain
            list.Add(new CuratedExampleEntry(
                $"sens_pt100_{r.TempC + 100:0}k", "sensors_instrumentation", $"Pt100 RTD Front-End ({r.TempC:0}°C)",
                $"1 mA precision current excitation across Pt100 ({r.Rpt100:F2}Ω) with 10x gain.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Pt100 RTD {r.TempC}C
                    Iex 0 rtd 1m
                    Rlead1 rtd r1 0.5
                    Rpt r1 r2 {r.Rpt100:G5}
                    Rlead2 r2 0 0.5
                    Eina out 0 r1 r2 10
                    .end
                    """),
                "V(out)", vExp - 0.02, vExp + 0.02,
                Family: "Temperature Sensors",
                Notes: "4-wire Kelvin differential sense (r1 - r2) completely eliminates lead-resistance error."));
        }

        // 3. NTC 10k Thermistor Linearized Dividers (6 temperatures)
        (double TempC, double Rntc)[] ntcPts =
        [
            (0, 32650),
            (10, 19900),
            (25, 10000),
            (40, 5327),
            (60, 2488),
            (85, 1070)
        ];
        foreach (var n in ntcPts)
        {
            double vExp = 3.3 * n.Rntc / (10000.0 + n.Rntc);
            list.Add(new CuratedExampleEntry(
                $"sens_ntc10k_{n.TempC:0}c", "sensors_instrumentation", $"10k NTC Thermistor Divider ({n.TempC:0}°C)",
                $"3.3V ratiometric divider with 10kΩ pull-up and NTC={n.Rntc:0}Ω.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"* NTC {n.TempC}C\nVdd vdd 0 3.3\nRpu vdd out 10k\nRntc out 0 {n.Rntc:G5}\n.end"),
                "V(out)", vExp - 0.02, vExp + 0.02,
                Family: "Temperature Sensors",
                Notes: "Choosing Rpu equal to R_ntc(25°C) maximizes sensitivity and linearity around room temperature."));
        }

        // 4. High-Side & Low-Side Current-Sense Shunt Amplifiers (8 load currents)
        double[] currentsA = [0.5, 1.0, 2.5, 5.0];
        foreach (double ia in currentsA)
        {
            // 50 mOhm shunt, 20x gain -> Vout = I * 0.05 * 20 = I * 1.0 V/A
            double vExp = ia * 1.0;
            list.Add(new CuratedExampleEntry(
                $"sens_isense_low_{ia * 10:0}da", "sensors_instrumentation", $"Low-Side Shunt Current Sense ({ia:F1} A)",
                $"50 mΩ shunt resistor + 20x amplifier yielding 1.0 V/A output.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Low-side current sense {ia}A
                    Iload 0 sh {ia:G4}
                    Rshunt sh 0 0.05
                    Rg inv 0 1k
                    Rf inv out 19k
                    X1 sh inv out OP1P
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", vExp - 0.04, vExp + 0.04,
                Family: "Current Sensing",
                Notes: "Simple ground-referenced current sensing; adds small ground bounce I*Rshunt to the load return."));

            list.Add(new CuratedExampleEntry(
                $"sens_isense_high_{ia * 10:0}da", "sensors_instrumentation", $"High-Side 24V Current Sense ({ia:F1} A)",
                $"24V bus high-side 50 mΩ shunt with 20x difference amplifier.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * High-side current sense {ia}A
                    Vbus bus 0 24
                    Rshunt bus load 0.05
                    Iload load 0 {ia:G4}
                    R1 load inv 1k
                    R2 inv out 20k
                    R3 bus vp 1k
                    R4 vp 0 20k
                    X1 vp inv out OP1P
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", vExp - 0.05, vExp + 0.05,
                Family: "Current Sensing",
                Notes: "Preserves clean load ground reference while rejecting the 24 V common-mode bus voltage."));
        }

        // 5. Piezoelectric Charge Amplifier (4 AC frequencies)
        double[] cfVals = [100e-12, 470e-12, 1e-9, 4.7e-9];
        foreach (double cf in cfVals)
        {
            // Gain = Cpiezo / Cf = 1n / Cf
            double vExp = 1e-9 / cf;
            list.Add(new CuratedExampleEntry(
                $"sens_piezo_charge_c{cf * 1e12:0}p", "sensors_instrumentation", $"Piezoelectric Charge Amplifier (Cf={cf * 1e12:0} pF)",
                $"Charge-to-voltage op-amp front-end insensitive to coaxial cable capacitance.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Piezo Charge Amp Cf={cf}
                    Vpiezo src 0 DC 0 AC 1
                    Cpiezo src inv 1n
                    Ccable inv 0 500p
                    Cf inv out {cf:G4}
                    Rf inv out 100meg
                    X1 0 inv out OP1P
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", vExp * 0.85, vExp * 1.15, FreqStartHz: 100.0, FreqStopHz: 10e3,
                Family: "Optical & Piezo",
                Notes: "Virtual ground nulls out cable capacitance Ccable so output depends solely on Q_piezo / Cf."));
        }
    }

    private static void AddControlSystems(List<CuratedExampleEntry> list)
    {
        // 1. Analog P, PI, PD, PID Op-Amp Compensators (8 AC Bode circuits)
        double[] piZeros = [10, 100, 1000, 10000];
        foreach (double fz in piZeros)
        {
            double c = 100e-9;
            double rf = 1.0 / (2.0 * Math.PI * fz * c);
            list.Add(new CuratedExampleEntry(
                $"ctrl_pi_fz{fz:0}hz", "control_systems", $"Analog PI Compensator (fz={fz:0} Hz)",
                $"Op-amp Proportional-Integral controller eliminating steady-state DC error.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * PI Controller fz={fz}Hz
                    V1 err 0 DC 0 AC 1
                    Rin err inv 10k
                    Rf inv mid {rf:G4}
                    Cf mid out {c:G4}
                    Rdc inv out 10meg
                    X1 0 inv out OP1P
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", 0.2, 2000.0, FreqStartHz: Math.Max(1.0, fz / 20.0), FreqStopHz: fz * 20.0,
                Family: "PID Compensators",
                Notes: "High DC gain drives steady-state error to zero while zero fz = 1/(2*pi*Rf*Cf) restores phase margin."));
        }
        double[] leadFreqs = [100, 1000, 10000, 50000];
        foreach (double fc in leadFreqs)
        {
            double c = 10e-9;
            double r1 = 1.0 / (2.0 * Math.PI * fc * c);
            list.Add(new CuratedExampleEntry(
                $"ctrl_lead_comp_{fc:0}hz", "control_systems", $"Passive Phase-Lead Compensator ({fc:0} Hz)",
                $"RC phase-lead network providing up to +55° phase boost near {fc:0} Hz.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Phase Lead {fc}Hz
                    V1 in 0 DC 0 AC 1
                    R1 in out {r1:G4}
                    C1 in out {c:G4}
                    R2 out 0 {r1 * 0.2:G4}
                    .end
                    """),
                "V(out)", 0.85, 1.02, FreqStartHz: fc / 20.0, FreqStopHz: fc * 50.0,
                Family: "PID Compensators",
                Notes: "Zero precedes pole to inject positive phase margin around loop crossover frequency."));
        }

        // 2. Type-II & Type-III SMPS Error Amplifiers (6 AC circuits)
        double[] smpsFc = [1e3, 5e3, 20e3];
        foreach (double fc in smpsFc)
        {
            double c1 = 10e-9;
            double r2 = 1.0 / (2.0 * Math.PI * (fc * 0.2) * c1);
            double c2 = 1.0 / (2.0 * Math.PI * (fc * 5.0) * r2);
            list.Add(new CuratedExampleEntry(
                $"ctrl_type2_ea_{fc / 1e3:0}khz", "control_systems", $"Type-II SMPS Error Amplifier (fc={fc / 1e3:0} kHz)",
                $"Current-mode SMPS compensator with origin pole, midband zero, and HF roll-off pole.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Type-II Error Amp {fc}Hz
                    V1 fb 0 DC 0 AC 1
                    R1 fb inv 10k
                    R2 inv n1 {r2:G4}
                    C1 n1 out {c1:G4}
                    C2 inv out {c2:G4}
                    Rdc inv out 10meg
                    X1 0 inv out OP1P
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", 0.5, 2000.0, FreqStartHz: fc / 50.0, FreqStopHz: fc * 50.0,
                Family: "SMPS Compensation",
                Notes: "Standard compensation for peak current-mode Buck/Boost converters offering up to 90° phase boost."));

            list.Add(new CuratedExampleEntry(
                $"ctrl_type3_ea_{fc / 1e3:0}khz", "control_systems", $"Type-III SMPS Error Amplifier (fc={fc / 1e3:0} kHz)",
                $"Voltage-mode SMPS compensator adding dual zeros to overcome LC double-pole -180° shift.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Type-III Error Amp {fc}Hz
                    V1 fb 0 DC 0 AC 1
                    R1 fb inv 10k
                    R3 fb n3 1k
                    C3 n3 inv {c1:G4}
                    R2 inv n1 {r2:G4}
                    C1 n1 out {c1:G4}
                    C2 inv out {c2:G4}
                    Rdc inv out 10meg
                    X1 0 inv out OP1P
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", 0.5, 2000.0, FreqStartHz: fc / 50.0, FreqStopHz: fc * 50.0,
                Family: "SMPS Compensation",
                Notes: "Dual-zero network provides up to +150° phase boost to stabilize voltage-mode LC power stages."));
        }

        // 3. Electromechanical & Thermal Analogies (DC Motor, Mass-Spring-Damper, Thermal RC Ladder, 16 circuits)
        (double Ra, double La, double Kb, string Tag)[] motors =
        [
            (2.0, 1e-3, 0.05, "small_12v"),
            (1.0, 2e-3, 0.10, "medium_24v"),
            (4.0, 0.5e-3, 0.02, "coreless_6v"),
            (0.5, 5e-3, 0.20, "servo_48v")
        ];
        foreach (var m in motors)
        {
            list.Add(new CuratedExampleEntry(
                $"ctrl_dcmotor_{m.Tag}", "control_systems", $"DC Motor Armature + Back-EMF ({m.Tag})",
                $"Coupled electrical armature (Ra={m.Ra}Ω, La={m.La * 1e3:G3}mH) and mechanical inertia Cj.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * DC Motor {m.Tag}
                    Vdrive in 0 PULSE(0 12 0 100u 100u 50m 100m)
                    Ra in n1 {m.Ra:G4}
                    La n1 n2 {m.La:G4}
                    Ebemf n2 n3 omega 0 {m.Kb:G4}
                    Vsense n3 0 0
                    Ftorque 0 omega Vsense {m.Kb:G4}
                    Cj omega 0 1e-3
                    Rfric omega 0 20
                    Eprobe out 0 omega 0 1
                    .end
                    """),
                "V(out)", 0.1, 200.0, StepS: 200e-6, StopS: 20e-3, CheckLiveEquivalence: true,
                Family: "Electro-Mechanical",
                Notes: "Node V(out) represents angular velocity omega (rad/s) spun up against mechanical inertia Cj and viscous friction."));
        }

        // 3-Stage Foster/Cauer Thermal RC Heatsink Ladder (6 power levels)
        double[] pWatts = [1, 2, 5, 10, 20, 50];
        foreach (double pw in pWatts)
        {
            // Ambient 25C + P * (Rjc=1 + Rcs=0.5 + Rsa=3.5) = 25 + 5*P
            double tExp = 25.0 + 5.0 * pw;
            list.Add(new CuratedExampleEntry(
                $"ctrl_thermal_{pw:0}w", "control_systems", $"Semiconductor Thermal RC Ladder ({pw:0} W)",
                $"3-node Cauer thermal model (Rjc=1, Rcs=0.5, Rsa=3.5 °C/W) above 25°C ambient.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Thermal Model {pw}W
                    Ipwr 0 out {pw:G4}
                    Rjc out case 1.0
                    Cdie out 0 10m
                    Rcs case sink 0.5
                    Ccase case 0 100m
                    Rsa sink amb 3.5
                    Csink sink 0 10
                    Vamb amb 0 25
                    .end
                    """),
                "V(out)", tExp - 0.1, tExp + 0.1,
                Family: "Thermal Analogies",
                Notes: "Voltage maps directly to temperature (°C) and current maps to dissipated power (W): Tj = Tamb + P*Rja."));
        }

        // Mechanical Mass-Spring-Damper RLC Analogies (6 damping ratios)
        double[] dampR = [0.2, 0.5, 1.0, 2.0, 4.0, 8.0];
        foreach (double b in dampR)
        {
            list.Add(new CuratedExampleEntry(
                $"ctrl_mech_msd_b{b * 10:0}", "control_systems", $"Mass-Spring-Damper Analogy (b={b:F1})",
                $"Electrical RLC force-voltage analogy for 2nd-order mechanical suspension.",
                AnalysisKind.Ac,
                FormattableString.Invariant($"""
                    * Mass-Spring-Damper b={b}
                    Vforce in 0 DC 0 AC 1
                    Lmass in n1 1
                    Rdamp n1 out {b:G4}
                    Cspring out 0 1
                    .end
                    """),
                "V(out)", 0.5, 12.0, FreqStartHz: 0.01, FreqStopHz: 10.0,
                Family: "Electro-Mechanical",
                Notes: "Force=Voltage, Mass=L, Damper=R, Compliance(1/k)=C; resonant peak Q = sqrt(M*k)/b."));
        }
    }

    private static void AddDataConverters(List<CuratedExampleEntry> list)
    {
        // 1. 6-Bit R-2R Ladder DAC across 8 digital codes (8 OP circuits)
        int[] codes6 = [0, 1, 7, 16, 32, 42, 55, 63];
        foreach (int code in codes6)
        {
            double vExp = 5.0 * code / 64.0;
            var sb = new System.Text.StringBuilder();
            sb.AppendLine($"* 6-bit R-2R DAC code {code}");
            for (int bit = 0; bit < 6; bit++)
            {
                double vb = ((code >> bit) & 1) != 0 ? 5.0 : 0.0;
                sb.AppendLine(FormattableString.Invariant($"Vb{bit} b{bit} 0 {vb}"));
            }
            sb.AppendLine("Rterm n0 0 2k");
            for (int bit = 0; bit < 6; bit++)
            {
                string node = bit == 5 ? "out" : $"n{bit}";
                sb.AppendLine($"Rbit{bit} b{bit} {node} 2k");
                if (bit < 5)
                {
                    string next = bit == 4 ? "out" : $"n{bit + 1}";
                    sb.AppendLine($"Rser{bit} n{bit} {next} 1k");
                }
            }
            sb.AppendLine(".end");
            list.Add(new CuratedExampleEntry(
                $"dac_r2r6_code{code}", "data_converters", $"6-Bit R-2R Ladder DAC (Code {code}/63)",
                $"Binary-weighted 6-bit R-2R ladder outputting {vExp:F3}V (LSB=78.1 mV).",
                AnalysisKind.OperatingPoint, sb.ToString(),
                "V(out)", vExp - 0.01, vExp + 0.01,
                Family: "R-2R & Summing DAC",
                Notes: "Only requires two resistor values (R and 2R) regardless of bit width; output impedance stays constant at R."));
        }

        // 2. Binary-Weighted Op-Amp Summing DAC (4-bit, 6 codes)
        int[] bwCodes = [1, 3, 6, 9, 12, 15];
        foreach (int code in bwCodes)
        {
            double b0 = (code & 1) != 0 ? 5.0 : 0.0;
            double b1 = (code & 2) != 0 ? 5.0 : 0.0;
            double b2 = (code & 4) != 0 ? 5.0 : 0.0;
            double b3 = (code & 8) != 0 ? 5.0 : 0.0;
            // Rf=1k, R3=2k, R2=4k, R1=8k, R0=16k -> Vout = -5*(b3/2 + b2/4 + b1/8 + b0/16)/5 = -5*code/16
            double vExp = -5.0 * code / 16.0;
            list.Add(new CuratedExampleEntry(
                $"dac_binwt_code{code}", "data_converters", $"4-Bit Binary-Weighted DAC (Code {code}/15)",
                $"Op-amp virtual-ground binary-weighted resistor DAC yielding {vExp:F3}V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Binary-Weighted DAC {code}
                    V0 b0 0 {b0}
                    V1 b1 0 {b1}
                    V2 b2 0 {b2}
                    V3 b3 0 {b3}
                    R0 b0 inv 16k
                    R1 b1 inv 8k
                    R2 b2 inv 4k
                    R3 b3 inv 2k
                    Rf inv out 1k
                    X1 0 inv out OP1P
                    {OpAmpSubckt}
                    .end
                    """),
                "V(out)", vExp - 0.03, vExp + 0.03,
                Family: "R-2R & Summing DAC",
                Notes: "Uses 2^k scaled resistors; simple for <=4 bits but R-2R scales better to high resolution."));
        }

        // 3. PWM-to-DC 2nd-Order Filtered DAC across Duty Cycles (6 transient circuits)
        double[] pwmDuties = [0.1, 0.25, 0.4, 0.6, 0.75, 0.9];
        foreach (double d in pwmDuties)
        {
            double vExp = 3.3 * d;
            double pw = d * 10e-6; // 100 kHz PWM
            list.Add(new CuratedExampleEntry(
                $"dac_pwm_d{d * 100:0}", "data_converters", $"PWM-to-DC Filtered DAC (D={d * 100:0}%)",
                $"100 kHz 3.3V PWM smoothed by 2-stage RC filter to {vExp:F2}V DC.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * PWM DAC D={d}
                    Vpwm in 0 PULSE(0 3.3 0 50n 50n {pw:G4} 10u)
                    R1 in n1 1k
                    C1 n1 0 100n
                    R2 n1 out 1k
                    C2 out 0 100n
                    .end
                    """),
                "V(out)", vExp - 0.25, vExp + 0.25, StepS: 2e-6, StopS: 1.5e-3, CheckLiveEquivalence: true,
                Family: "PWM & Sampling",
                Notes: "2-stage RC low-pass filter extracts the DC average D*Vdd while attenuating 100 kHz carrier ripple."));
        }

        // 4. Flash ADC Resistor Reference Ladder Taps (6 tap levels)
        for (int tap = 1; tap <= 6; tap++)
        {
            double vExp = 3.2 * tap / 8.0;
            list.Add(new CuratedExampleEntry(
                $"adc_flash_tap{tap}", "data_converters", $"3-Bit Flash ADC Ladder Tap #{tap}",
                $"Matched 8-resistor Kelvin divider generating {vExp:F2}V comparator threshold.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Flash ADC Tap {tap}
                    Vref n8 0 3.2
                    R8 n8 n7 1k
                    R7 n7 n6 1k
                    R6 n6 n5 1k
                    R5 n5 n4 1k
                    R4 n4 n3 1k
                    R3 n3 n2 1k
                    R2 n2 n1 1k
                    R1 n1 0 1k
                    Eprobe out 0 n{tap} 0 1
                    .end
                    """),
                "V(out)", vExp - 0.01, vExp + 0.01,
                Family: "ADC Front-Ends",
                Notes: "Flash ADCs compare Vin simultaneously against 2^N - 1 equally spaced reference taps in a single clock cycle."));
        }

        // 5. Track-and-Hold Switch-Capacitor Acquisition (4 transient circuits)
        double[] thVin = [1.0, 2.0, 3.0, 4.0];
        foreach (double vin in thVin)
        {
            list.Add(new CuratedExampleEntry(
                $"adc_trackhold_{vin:0}v", "data_converters", $"Track-and-Hold Sampler (Vin={vin:0}V)",
                $"Switched sampling capacitor acquiring {vin:0}V then holding across 10MΩ buffer.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * Track-and-Hold Vin={vin}V
                    Vin in 0 {vin:G4}
                    Vclk clk 0 PULSE(5 0 10u 100n 100n 20u 40u)
                    S1 in out clk 0 SWM
                    Chold out 0 1n
                    Rleak out 0 10meg
                    .MODEL SWM SW(VT=2.5 VH=0.1 RON=20 ROFF=1G)
                    .end
                    """),
                "V(out)", vin - 0.05, vin + 0.05, StepS: 200e-9, StopS: 25e-6,
                Family: "PWM & Sampling",
                Notes: "During track (clk=5V) Chold charges to Vin with tau = Ron*Chold = 20 ns; during hold it retains the sampled voltage."));
        }
    }

    private static void AddAnalogLogicTiming(List<CuratedExampleEntry> list)
    {
        // 1. RTL (Resistor-Transistor Logic) NOR Gate (4 truth-table combinations)
        (double A, double B, string Tag, bool Hi)[] rtl =
        [
            (0, 0, "00", true),
            (0, 5, "01", false),
            (5, 0, "10", false),
            (5, 5, "11", false)
        ];
        foreach (var r in rtl)
        {
            list.Add(new CuratedExampleEntry(
                $"logic_rtl_nor_{r.Tag}", "analog_logic_timing", $"RTL 2-Input NOR Gate ({r.Tag})",
                $"Historic Apollo-era resistor-transistor NOR gate for inputs A={r.A}V, B={r.B}V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * RTL NOR {r.Tag}
                    Vcc vcc 0 5
                    Rc vcc out 1k
                    Va a 0 {r.A}
                    Vb b 0 {r.B}
                    Ra a ba 10k
                    Rb b bb 10k
                    Qa out ba 0 QN
                    Qb out bb 0 QN
                    .MODEL QN NPN(IS=1.4e-14 BF=200 VAF=74)
                    .end
                    """),
                "V(out)", r.Hi ? 4.8 : -0.05, r.Hi ? 5.05 : 0.35,
                Family: "Classic Logic Families",
                Notes: "Either transistor turning ON saturates and pulls V(out) near Vce(sat) ~ 0.1 V."));
        }

        // 2. DTL (Diode-Transistor Logic) NAND Gate (4 truth-table combinations)
        (double A, double B, string Tag, bool Hi)[] dtl =
        [
            (0, 0, "00", true),
            (0, 5, "01", true),
            (5, 0, "10", true),
            (5, 5, "11", false)
        ];
        foreach (var d in dtl)
        {
            list.Add(new CuratedExampleEntry(
                $"logic_dtl_nand_{d.Tag}", "analog_logic_timing", $"DTL 2-Input NAND Gate ({d.Tag})",
                $"Diode-AND steering stage feeding inverting BJT output for A={d.A}V, B={d.B}V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * DTL NAND {d.Tag}
                    Vcc vcc 0 5
                    Rpu vcc n1 4.7k
                    Va a 0 {d.A}
                    Vb b 0 {d.B}
                    Da n1 a D1N4148
                    Db n1 b D1N4148
                    Ds1 n1 n2 D1N4148
                    Ds2 n2 qb D1N4148
                    Rpd qb 0 10k
                    Rc vcc out 1k
                    Q1 out qb 0 QN
                    .MODEL D1N4148 D(IS=2.52n RS=0.568 N=1.752)
                    .MODEL QN NPN(IS=1.4e-14 BF=200 VAF=74)
                    .end
                    """),
                "V(out)", d.Hi ? 4.5 : -0.05, d.Hi ? 5.05 : 0.40,
                Family: "Classic Logic Families",
                Notes: "Two level-shifting diodes Ds1-Ds2 guarantee noise margin so Q1 only saturates when both inputs are HIGH."));
        }

        // 3. Voltage-Controlled 2:1 Analog Multiplexer (4 channel x select cases)
        (double Sel, double V0, double V1, string Tag, double Exp)[] muxCases =
        [
            (0.0, 1.5, 4.0, "sel0_1v5", 1.5),
            (5.0, 1.5, 4.0, "sel1_4v0", 4.0),
            (0.0, 3.3, 0.8, "sel0_3v3", 3.3),
            (5.0, 3.3, 0.8, "sel1_0v8", 0.8)
        ];
        foreach (var mx in muxCases)
        {
            double selBar = 5.0 - mx.Sel;
            list.Add(new CuratedExampleEntry(
                $"logic_amux2_{mx.Tag}", "analog_logic_timing", $"2:1 Analog Multiplexer ({mx.Tag})",
                $"Break-before-make switch mux routing CH0={mx.V0}V or CH1={mx.V1}V to output.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * 2:1 Analog Mux {mx.Tag}
                    Vch0 ch0 0 {mx.V0:G4}
                    Vch1 ch1 0 {mx.V1:G4}
                    Vsel sel 0 {mx.Sel:G4}
                    Vselb selb 0 {selBar:G4}
                    S0 ch0 out selb 0 SWM
                    S1 ch1 out sel 0 SWM
                    Rload out 0 100k
                    .MODEL SWM SW(VT=2.5 VH=0.1 RON=10 ROFF=100MEG)
                    .end
                    """),
                "V(out)", mx.Exp - 0.05, mx.Exp + 0.05,
                Family: "Analog Mux & Timing",
                Notes: "Routes either analog channel to shared ADC/buffer node with <0.01% attenuation."));
        }

        // 4. RC Delay Lines, Debouncers & Monostable Pulse Stretchers (10 transient circuits)
        double[] rcDelays = [1e-6, 10e-6, 100e-6, 1e-3, 10e-3];
        foreach (double tau in rcDelays)
        {
            double c = tau / 1000.0;
            list.Add(new CuratedExampleEntry(
                $"logic_rc_delay_{tau * 1e6:G3}us", "analog_logic_timing", $"RC Reset Delay Timer (tau={tau * 1e6:G3} µs)",
                $"Power-on RC reset ramp reaching 63.2% of 3.3V at t = tau.",
                AnalysisKind.Transient,
                FormattableString.Invariant($"""
                    * RC Delay tau={tau}
                    V1 in 0 PULSE(0 3.3 0 {tau * 0.01:G4} {tau * 0.01:G4} {tau * 10:G4} {tau * 20:G4})
                    R1 in out 1k
                    C1 out 0 {c:G4}
                    .end
                    """),
                "V(out)", 1.90, 2.35, StepS: tau / 25.0, StopS: tau, CheckLiveEquivalence: true,
                Family: "Analog Mux & Timing",
                Notes: "At t = R*C, exponential step hits 1 - 1/e = 63.21% of final supply rail (2.086 V)."));
        }

        // 5. Comparator Schmitt Hysteresis Thresholds (8 circuits: rising/falling & reference levels)
        (double Vin, double Vref, string Tag, double MinV, double MaxV)[] cmpCases =
        [
            (1.0, 2.5, "lo_1v", -0.1, 0.2),
            (2.0, 2.5, "lo_2v", -0.1, 0.2),
            (3.0, 2.5, "hi_3v", 4.8, 5.1),
            (4.0, 2.5, "hi_4v", 4.8, 5.1),
            (1.0, 1.65, "3v3_lo", -0.1, 0.2),
            (2.2, 1.65, "3v3_hi", 4.8, 5.1),
            (0.5, 1.0, "1v_lo", -0.1, 0.2),
            (1.5, 1.0, "1v_hi", 4.8, 5.1)
        ];
        foreach (var cm in cmpCases)
        {
            list.Add(new CuratedExampleEntry(
                $"logic_comp_{cm.Tag}", "analog_logic_timing", $"Voltage Comparator ({cm.Tag})",
                $"Rail-to-rail comparator switching 0V/5V around Vref={cm.Vref:G3}V.",
                AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * Comparator {cm.Tag}
                    Vin in 0 {cm.Vin:G4}
                    Vref ref 0 {cm.Vref:G4}
                    Bcmp out 0 V=IF(V(in)>V(ref), 5.0, 0.0)
                    .end
                    """),
                "V(out)", cm.MinV, cm.MaxV, NgspiceComparable: false,
                Family: "Comparators",
                Notes: "Behavioral comparator switches cleanly between 0V and 5V based on V(in) > V(ref)."));
        }
    }
}
