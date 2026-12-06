using System.Globalization;
using Spice.Ir;

namespace Spice.Sdk;

/// <summary>
/// Input datasheet specification for synthesizing a calibrated SPICE .MODEL or .SUBCKT card.
/// </summary>
public sealed record PartWizardRequest(
    string DeviceFamily,
    string ModelName,
    IReadOnlyDictionary<string, double> DatasheetParams);

/// <summary>
/// Synthesized SPICE model/subcircuit produced by <see cref="PartWizard"/> with extracted key figures.
/// </summary>
public sealed record PartWizardResult(
    string DeviceFamily,
    string ModelName,
    string SpiceKind,
    string SpiceCard,
    IReadOnlyDictionary<string, double> ExtractedParameters,
    string Summary);

/// <summary>
/// One model's bench curve and measured electrical figures returned by <see cref="ModelCompareEngine"/>.
/// </summary>
public sealed record ModelBenchProfile(
    string ModelName,
    string BenchKind,
    string AxisLabel,
    string AxisUnit,
    string ValueLabel,
    string ValueUnit,
    double[] Axis,
    double[] Values,
    IReadOnlyDictionary<string, double> KeyFigures);

/// <summary>
/// Side-by-side comparison across 2-3 SPICE device models evaluated natively on C++26 <see cref="NativeCppBackend"/>.
/// </summary>
public sealed record ModelCompareResult(
    string DeviceFamily,
    string BenchTitle,
    IReadOnlyList<ModelBenchProfile> Profiles);

/// <summary>
/// Clean-room datasheet-to-SPICE Part Wizard covering 6 primary device families:
/// Diode/LED/Zener, BJT (NPN/PNP), Power MOSFET (NMOS/PMOS), Op-Amp macromodel, LDO regulator, and JFET.
/// </summary>
public static class PartWizard
{
    private const double ThermalVoltage27C = 0.02586419;

    public static PartWizardResult Synthesize(PartWizardRequest req)
    {
        ArgumentNullException.ThrowIfNull(req);
        string family = (req.DeviceFamily ?? "diode").Trim().ToLowerInvariant();
        string name = SanitizeModelName(string.IsNullOrWhiteSpace(req.ModelName) ? $"WIZ_{family.ToUpperInvariant()}" : req.ModelName);
        var p = req.DatasheetParams ?? new Dictionary<string, double>();

        double Get(string key, double fallback) =>
            p.TryGetValue(key, out var v) && double.IsFinite(v) ? v : fallback;

        switch (family)
        {
            case "diode" or "led" or "zener" or "schottky":
            {
                double vf = Math.Clamp(Get("vf_v", family == "led" ? 2.1 : (family == "schottky" ? 0.35 : 0.72)), 0.12, 6.0);
                double ifA = Math.Max(1e-6, Get("if_a", 0.01));
                double rs = Math.Max(1e-3, Get("rs_ohm", family == "led" ? 5.0 : 0.5));
                double n = Math.Clamp(Get("n_emission", family == "led" ? 2.0 : (family == "schottky" ? 1.05 : 1.75)), 1.0, 4.0);
                double cjo = Math.Max(0.0, Get("cjo_pf", 4.0)) * 1e-12;
                double tt = Math.Max(0.0, Get("trr_ns", 4.0)) * 1e-9;
                double bv = Math.Max(0.0, Get("bv_v", family == "zener" ? 5.1 : 100.0));
                double ibv = Math.Max(1e-6, Get("ibv_a", 5e-3));

                double vJunction = Math.Max(0.05, vf - ifA * rs);
                double isA = Math.Clamp(ifA / Math.Max(1.0, Math.Exp(vJunction / (n * ThermalVoltage27C))), 1e-22, 1e-4);

                string bvClause = bv > 0 ? FormattableString.Invariant($" BV={bv:G5} IBV={ibv:G4}") : "";
                string card = FormattableString.Invariant(
                    $".MODEL {name} D(IS={isA:E4} N={n:G4} RS={rs:G4} CJO={cjo:E3} TT={tt:E3}{bvClause})");

                return new PartWizardResult(
                    family, name, "D", card,
                    new Dictionary<string, double>
                    {
                        ["IS"] = isA, ["N"] = n, ["RS"] = rs, ["CJO"] = cjo, ["TT"] = tt, ["BV"] = bv
                    },
                    $"Synthesized {family} '{name}': Vf={vf:F2}V @ {ifA * 1e3:F1}mA, Rs={rs:G3}Ω, BV={bv:G3}V.");
            }

            case "npn" or "pnp" or "bjt":
            {
                bool isPnp = family == "pnp";
                string type = isPnp ? "PNP" : "NPN";
                double bf = Math.Clamp(Get("hfe", 150.0), 5.0, 2000.0);
                double vbeOn = Math.Clamp(Get("vbe_v", 0.7), 0.4, 1.2);
                double icTest = Math.Max(1e-6, Get("ic_a", 0.01));
                double vaf = Math.Max(5.0, Get("vaf_v", 100.0));
                double rb = Math.Max(0.0, Get("rb_ohm", 10.0));
                double rc = Math.Max(0.0, Get("rc_ohm", 1.0));
                double ftHz = Math.Max(1e5, Get("ft_mhz", 250.0) * 1e6);
                double cje = Math.Max(0.0, Get("cje_pf", 25.0)) * 1e-12;
                double cjc = Math.Max(0.0, Get("cjc_pf", 8.0)) * 1e-12;

                double isA = Math.Clamp(icTest / Math.Exp(vbeOn / ThermalVoltage27C), 1e-18, 1e-9);
                double tf = 1.0 / (2.0 * Math.PI * ftHz);

                string card = FormattableString.Invariant(
                    $".MODEL {name} {type}(IS={isA:E4} BF={bf:G5} VAF={vaf:G4} RB={rb:G4} RC={rc:G4} CJE={cje:E3} CJC={cjc:E3} TF={tf:E3})");

                return new PartWizardResult(
                    family, name, type, card,
                    new Dictionary<string, double>
                    {
                        ["IS"] = isA, ["BF"] = bf, ["VAF"] = vaf, ["TF"] = tf, ["CJE"] = cje, ["CJC"] = cjc
                    },
                    $"Synthesized {type} BJT '{name}': hFE={bf:F0}, Vaf={vaf:F0}V, fT={ftHz / 1e6:F1}MHz.");
            }

            case "nmos" or "pmos" or "mosfet":
            {
                bool isPmos = family == "pmos";
                string type = isPmos ? "PMOS" : "NMOS";
                double vth = Math.Clamp(Math.Abs(Get("vth_v", 1.8)), 0.2, 6.0);
                double vgsTest = Math.Max(vth + 0.5, Math.Abs(Get("vgs_test_v", 10.0)));
                double rdsOn = Math.Max(1e-3, Get("rds_on_ohm", 0.05));
                double lambda = Math.Clamp(Get("lambda", 0.01), 0.0, 0.2);
                double ciss = Math.Max(0.0, Get("ciss_pf", 500.0)) * 1e-12;
                double crss = Math.Max(0.0, Get("crss_pf", 80.0)) * 1e-12;

                // Level-1 triode conductance at small Vds: gds = KP * (W/L) * (Vgs - Vth) -> KP*(W/L) = 1 / (Rds_on * (Vgs - Vth))
                double vov = vgsTest - vth;
                double kpEff = 1.0 / Math.Max(1e-6, rdsOn * vov);
                double vtoSigned = isPmos ? -vth : vth;
                double cgso = Math.Max(0.0, ciss - crss);

                string card = FormattableString.Invariant(
                    $".MODEL {name} {type}(LEVEL=1 VTO={vtoSigned:G4} KP={kpEff:E4} LAMBDA={lambda:G4} CGSO={cgso:E3} CGDO={crss:E3})");

                return new PartWizardResult(
                    family, name, type, card,
                    new Dictionary<string, double>
                    {
                        ["VTO"] = vtoSigned, ["KP"] = kpEff, ["RDS_ON_EST"] = rdsOn, ["LAMBDA"] = lambda
                    },
                    $"Synthesized {type} '{name}': Vth={vth:F2}V, Rds(on)≈{rdsOn:G3}Ω @ Vgs={vgsTest:F1}V.");
            }

            case "opamp":
            {
                double aolDb = Math.Clamp(Get("aol_db", 100.0), 20.0, 140.0);
                double gbwHz = Math.Max(1e3, Get("gbw_hz", 1e6));
                double rout = Math.Max(1.0, Get("rout_ohm", 50.0));
                double rin = Math.Max(1e3, Get("rin_ohm", 1e7));
                double aol = Math.Pow(10.0, aolDb / 20.0);
                double fpHz = gbwHz / aol;
                // Dominant-pole RC stage: R_p = 1k, C_p = 1 / (2*pi*R_p*fpHz)
                double rp = 1000.0;
                double cp = 1.0 / (2.0 * Math.PI * rp * fpHz);

                string card = FormattableString.Invariant($"""
                    .SUBCKT {name} inp inn out
                    Rin inp inn {rin:E3}
                    G1 0 mid inp inn {aol / rp:E4}
                    Rp mid 0 {rp:G4}
                    Cp mid 0 {cp:E4}
                    Eout out_i 0 mid 0 1.0
                    Rout out_i out {rout:G4}
                    .ENDS {name}
                    """);

                return new PartWizardResult(
                    family, name, "SUBCKT", card,
                    new Dictionary<string, double>
                    {
                        ["AOL_DB"] = aolDb, ["GBW_HZ"] = gbwHz, ["FP_HZ"] = fpHz, ["ROUT_OHM"] = rout
                    },
                    $"Synthesized Op-Amp macromodel '{name}': Aol={aolDb:F0}dB, GBW={gbwHz / 1e6:G3}MHz, Rout={rout:G3}Ω.");
            }

            case "ldo" or "regulator":
            {
                double vout = Math.Clamp(Get("vout_v", 3.3), 0.5, 48.0);
                double vdrop = Math.Clamp(Get("dropout_v", 0.3), 0.02, 5.0);
                double iqA = Math.Max(1e-6, Get("iq_ma", 1.0) * 1e-3);
                double rout = Math.Max(1e-3, Get("rout_ohm", 0.05));

                string card = FormattableString.Invariant($$"""
                    .SUBCKT {{name}} vin gnd vout
                    Iq vin gnd {{iqA:E3}}
                    Breg vreg gnd V={min({{vout:G5}}, max(0, v(vin,gnd)-{{vdrop:G4}}))}
                    Rout vreg vout {{rout:G4}}
                    .ENDS {{name}}
                    """);

                return new PartWizardResult(
                    family, name, "SUBCKT", card,
                    new Dictionary<string, double>
                    {
                        ["VOUT_V"] = vout, ["DROPOUT_V"] = vdrop, ["IQ_A"] = iqA, ["ROUT_OHM"] = rout
                    },
                    $"Synthesized LDO regulator '{name}': Vout={vout:F2}V, Vdrop={vdrop:F2}V, Iq={iqA * 1e3:G3}mA.");
            }

            case "njf" or "pjf" or "jfet":
            {
                bool isPjf = family == "pjf";
                string type = isPjf ? "PJF" : "NJF";
                double vp = -Math.Clamp(Math.Abs(Get("vp_v", 2.5)), 0.3, 12.0);
                double idss = Math.Max(1e-5, Get("idss_ma", 10.0) * 1e-3);
                double lambda = Math.Clamp(Get("lambda", 0.01), 0.0, 0.2);
                double beta = idss / (vp * vp);

                string card = FormattableString.Invariant(
                    $".MODEL {name} {type}(VTO={vp:G4} BETA={beta:E4} LAMBDA={lambda:G4})");

                return new PartWizardResult(
                    family, name, type, card,
                    new Dictionary<string, double> { ["VTO"] = vp, ["BETA"] = beta, ["IDSS_A"] = idss },
                    $"Synthesized {type} JFET '{name}': Vp={vp:F2}V, Idss={idss * 1e3:F2}mA.");
            }

            default:
                throw new ArgumentException($"Unsupported Part Wizard family '{family}'. Supported: diode, led, zener, schottky, npn, pnp, nmos, pmos, opamp, ldo, njf, pjf.");
        }
    }

    private static string SanitizeModelName(string raw)
    {
        var chars = raw.Trim().Select(c => char.IsLetterOrDigit(c) || c == '_' ? c : '_').ToArray();
        return chars.Length > 0 ? new string(chars) : "WIZ_PART";
    }
}

/// <summary>
/// Evaluates 2-3 SPICE device models side-by-side through in-process C++26 <see cref="NativeCppBackend"/>
/// test benches to produce overlaid comparison curves and measured key figures.
/// </summary>
public static class ModelCompareEngine
{
    public static async Task<ModelCompareResult> CompareAsync(
        NativeCppBackend backend,
        string deviceFamily,
        IReadOnlyList<(string ModelName, string SpiceCard)> models,
        CancellationToken ct = default)
    {
        ArgumentNullException.ThrowIfNull(backend);
        if (models is null || models.Count == 0)
            throw new ArgumentException("At least one model is required for comparison.", nameof(models));

        string family = (deviceFamily ?? "diode").Trim().ToLowerInvariant();
        var profiles = new List<ModelBenchProfile>(models.Count);

        foreach (var (modelName, spiceCard) in models.Take(4))
        {
            if (family is "diode" or "led" or "zener" or "schottky")
            {
                string deck = $"""
                    * Diode I-V Compare Bench
                    V1 a 0 0.7
                    R1 a k 10
                    D1 k 0 {modelName}
                    {spiceCard}
                    .end
                    """;
                var dc = await backend.RunSpiceDeckAsync(
                    $"cmp_{modelName}", deck, AnalysisKind.DcSweep,
                    new SpiceDeckExecutionOptions(
                        SweepSourceId: "V1",
                        NumericOptions: new Dictionary<string, double> { ["start"] = 0.0, ["stop"] = 2.5, ["step"] = 0.05 }),
                    ct);
                var vs = dc.RealData!.AxisValues.ToArray();
                var ik = dc.RealData.SignalValues["I(V1)"].Select(i => -i).ToArray();
                var vd = dc.RealData.SignalValues["V(k)"].ToArray();
                double vf10mA = InterpolateAtTarget(ik, vd, 0.01);
                double iMax = ik.Length > 0 ? ik[^1] : 0.0;
                profiles.Add(new ModelBenchProfile(
                    modelName, "Diode Forward I-V", "Vd", "V", "If", "A", vd, ik,
                    new Dictionary<string, double> { ["Vf_at_10mA_V"] = vf10mA, ["If_max_A"] = iMax }));
            }
            else if (family is "nmos" or "pmos" or "mosfet")
            {
                bool isPmos = family == "pmos";
                double vdd = isPmos ? -5.0 : 5.0;
                string deck = FormattableString.Invariant($"""
                    * MOSFET Transfer Id(Vgs) Bench
                    Vdd d_sup 0 {vdd}
                    Rd d_sup d 1
                    Vgs g 0 0
                    M1 d g 0 0 {modelName} W=1 L=1
                    {spiceCard}
                    .end
                    """);
                double start = isPmos ? -5.0 : 0.0;
                double stop = isPmos ? 0.0 : 5.0;
                var dc = await backend.RunSpiceDeckAsync(
                    $"cmp_{modelName}", deck, AnalysisKind.DcSweep,
                    new SpiceDeckExecutionOptions(
                        SweepSourceId: "Vgs",
                        NumericOptions: new Dictionary<string, double> { ["start"] = start, ["stop"] = stop, ["step"] = 0.1 }),
                    ct);
                var vgs = dc.RealData!.AxisValues.Select(Math.Abs).ToArray();
                var id = dc.RealData.SignalValues["I(Vdd)"].Select(Math.Abs).ToArray();
                double vthMeas = InterpolateAtTarget(id, vgs, 1e-3);
                double id5v = id.Length > 0 ? (isPmos ? id[0] : id[^1]) : 0.0;
                profiles.Add(new ModelBenchProfile(
                    modelName, "MOSFET Id vs |Vgs|", "|Vgs|", "V", "|Id|", "A", vgs, id,
                    new Dictionary<string, double> { ["Vth_at_1mA_V"] = vthMeas, ["Id_at_5V_A"] = id5v }));
            }
            else if (family is "opamp")
            {
                string deck = $"""
                    * Op-Amp Open-Loop AC Bode Bench
                    Vin inp 0 DC 0 AC 1
                    X1 inp 0 out {modelName}
                    Rload out 0 10k
                    {spiceCard}
                    .end
                    """;
                var ac = await backend.RunSpiceDeckAsync(
                    $"cmp_{modelName}", deck, AnalysisKind.Ac,
                    new SpiceDeckExecutionOptions(
                        NumericOptions: new Dictionary<string, double>
                        {
                            ["f_start_hz"] = 1.0, ["f_stop_hz"] = 1e8, ["points_per_decade"] = 10.0
                        }),
                    ct);
                var freqs = ac.ComplexData!.AxisValues.ToArray();
                var vout = ac.ComplexData!.SignalValues["V(out)"];
                var magDb = vout.Select(c => 20.0 * Math.Log10(Math.Max(1e-15, double.Hypot(c.Real, c.Imaginary)))).ToArray();
                double aolDb = magDb.Length > 0 ? magDb[0] : 0.0;
                double gbwHz = 0.0;
                double pmDeg = 90.0;
                for (int i = 1; i < magDb.Length; ++i)
                {
                    if (magDb[i - 1] >= 0.0 && magDb[i] <= 0.0)
                    {
                        double frac = magDb[i - 1] / Math.Max(1e-12, magDb[i - 1] - magDb[i]);
                        gbwHz = freqs[i - 1] + frac * (freqs[i] - freqs[i - 1]);
                        double ph = Math.Atan2(vout[i].Imaginary, vout[i].Real) * 180.0 / Math.PI;
                        pmDeg = 180.0 + ph;
                        break;
                    }
                }
                profiles.Add(new ModelBenchProfile(
                    modelName, "Op-Amp Open-Loop Bode", "Frequency", "Hz", "|Aol|", "dB", freqs, magDb,
                    new Dictionary<string, double> { ["Aol_dB"] = aolDb, ["GBW_Hz"] = gbwHz, ["PhaseMargin_deg"] = pmDeg }));
            }
            else
            {
                // BJT Ic(Vbe) transfer comparison
                bool isPnp = family == "pnp";
                double vcc = isPnp ? -5.0 : 5.0;
                string deck = FormattableString.Invariant($"""
                    * BJT Ic(Vbe) Compare Bench
                    Vcc c_sup 0 {vcc}
                    Rc c_sup c 10
                    Vbe b 0 0
                    Q1 c b 0 {modelName}
                    {spiceCard}
                    .end
                    """);
                var dc = await backend.RunSpiceDeckAsync(
                    $"cmp_{modelName}", deck, AnalysisKind.DcSweep,
                    new SpiceDeckExecutionOptions(
                        SweepSourceId: "Vbe",
                        NumericOptions: new Dictionary<string, double>
                        {
                            ["start"] = isPnp ? -0.9 : 0.4,
                            ["stop"] = isPnp ? -0.4 : 0.9,
                            ["step"] = 0.02
                        }),
                    ct);
                var vbe = dc.RealData!.AxisValues.Select(Math.Abs).ToArray();
                var ic = dc.RealData.SignalValues["I(Vcc)"].Select(Math.Abs).ToArray();
                var ib = dc.RealData.SignalValues["I(Vbe)"].Select(Math.Abs).ToArray();
                int mid = Math.Clamp(ic.Length / 2, 0, Math.Max(0, ic.Length - 1));
                double hfe = (ic.Length > 0 && ib[mid] > 1e-12) ? ic[mid] / ib[mid] : 0.0;
                double vbe10mA = InterpolateAtTarget(ic, vbe, 0.01);
                profiles.Add(new ModelBenchProfile(
                    modelName, "BJT Ic vs |Vbe|", "|Vbe|", "V", "|Ic|", "A", vbe, ic,
                    new Dictionary<string, double> { ["hFE_measured"] = hfe, ["Vbe_at_10mA_V"] = vbe10mA }));
            }
        }

        return new ModelCompareResult(family, $"{family.ToUpperInvariant()} Model Comparison", profiles);
    }

    private static double InterpolateAtTarget(double[] y, double[] x, double targetY)
    {
        for (int i = 1; i < Math.Min(x.Length, y.Length); ++i)
        {
            if ((y[i - 1] <= targetY && y[i] >= targetY) || (y[i - 1] >= targetY && y[i] <= targetY))
            {
                double dy = y[i] - y[i - 1];
                double frac = Math.Abs(dy) > 1e-18 ? (targetY - y[i - 1]) / dy : 0.0;
                return x[i - 1] + frac * (x[i] - x[i - 1]);
            }
        }
        return x.Length > 0 ? x[^1] : 0.0;
    }
}
