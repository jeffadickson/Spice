using System.Globalization;
using System.Text.Json;
using Spice.Ir;
using Spice.Schematic.Examples;

namespace Spice.Schematic;

/// <summary>
/// Clean-room curated circuit example with SPICE deck, category/family metadata, educational notes,
/// analysis settings, expected physical sanity window, and optional ngspice differential comparability flag.
/// </summary>
public sealed record CuratedExampleEntry(
    string Id,
    string Category,
    string Name,
    string Description,
    AnalysisKind Analysis,
    string Netlist,
    string PrimarySignal,
    double ExpectedMin,
    double ExpectedMax,
    bool NgspiceComparable = true,
    double? StepS = null,
    double? StopS = null,
    double? FreqStartHz = null,
    double? FreqStopHz = null,
    bool CheckLiveEquivalence = false,
    string Family = "",
    string Notes = "");

/// <summary>
/// Result summary produced by <see cref="CuratedExampleCatalog.ExportDataset"/>.
/// </summary>
public sealed record ExampleDatasetExportResult(
    string OutputDirectory,
    int TotalCircuits,
    int CategoryCount,
    string IndexJsonPath);

/// <summary>
/// Programmatic generator of 1,000+ deterministic, clean-room SPICE V2 example and verification circuits
/// across 25+ engineering categories.
/// </summary>
public static class CuratedExampleCatalog
{
    private static readonly JsonSerializerOptions DatasetJsonOptions = new()
    {
        WriteIndented = true,
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase
    };

    private static readonly Lazy<IReadOnlyList<CuratedExampleEntry>> Cached = new(BuildAll);

    public static IReadOnlyList<CuratedExampleEntry> All => Cached.Value;

    public static IReadOnlyList<string> Categories =>
        All.Select(e => e.Category).Distinct(StringComparer.OrdinalIgnoreCase).OrderBy(c => c).ToList();

    public static IReadOnlyDictionary<string, int> CategoryCounts =>
        All.GroupBy(e => e.Category, StringComparer.OrdinalIgnoreCase)
           .OrderBy(g => g.Key, StringComparer.OrdinalIgnoreCase)
           .ToDictionary(g => g.Key, g => g.Count(), StringComparer.OrdinalIgnoreCase);

    public static IReadOnlyList<CuratedExampleEntry> Query(string? category = null, string? search = null)
    {
        IEnumerable<CuratedExampleEntry> q = All;
        if (!string.IsNullOrWhiteSpace(category) && !category.Equals("all", StringComparison.OrdinalIgnoreCase))
            q = q.Where(e => e.Category.Equals(category.Trim(), StringComparison.OrdinalIgnoreCase));
        if (!string.IsNullOrWhiteSpace(search))
        {
            string s = search.Trim();
            q = q.Where(e =>
                e.Id.Contains(s, StringComparison.OrdinalIgnoreCase) ||
                e.Name.Contains(s, StringComparison.OrdinalIgnoreCase) ||
                e.Description.Contains(s, StringComparison.OrdinalIgnoreCase) ||
                e.Family.Contains(s, StringComparison.OrdinalIgnoreCase) ||
                e.Notes.Contains(s, StringComparison.OrdinalIgnoreCase));
        }
        return q.ToList();
    }

    public static CuratedExampleEntry? FindById(string id) =>
        All.FirstOrDefault(e => e.Id.Equals(id, StringComparison.OrdinalIgnoreCase));

    /// <summary>
    /// Materializes the entire programmatic example dataset on disk:
    /// <c>index.json</c>, per-category <c>&lt;category&gt;/&lt;id&gt;.cir</c> SPICE decks with educational header notes,
    /// and <c>&lt;category&gt;/&lt;id&gt;.verify.json</c> verification manifests.
    /// </summary>
    public static ExampleDatasetExportResult ExportDataset(string outputDirectory, string? category = null)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(outputDirectory);
        Directory.CreateDirectory(outputDirectory);

        var entries = Query(category);
        var indexItems = new List<object>(entries.Count);
        var catSet = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

        foreach (var ex in entries)
        {
            catSet.Add(ex.Category);
            string catDir = Path.Combine(outputDirectory, ex.Category);
            Directory.CreateDirectory(catDir);

            string cirRel = $"{ex.Category}/{ex.Id}.cir";
            string verifyRel = $"{ex.Category}/{ex.Id}.verify.json";
            string cirPath = Path.Combine(outputDirectory, ex.Category, $"{ex.Id}.cir");
            string verifyPath = Path.Combine(outputDirectory, ex.Category, $"{ex.Id}.verify.json");

            string header =
                $"* Spice V2 Curated Example: {ex.Name}\n" +
                $"* ID: {ex.Id} | Category: {ex.Category} | Family: {(string.IsNullOrWhiteSpace(ex.Family) ? ex.Category : ex.Family)}\n" +
                $"* Description: {ex.Description}\n" +
                (string.IsNullOrWhiteSpace(ex.Notes) ? "" : $"* Notes: {ex.Notes}\n") +
                $"* Analysis: {ex.Analysis} | Probe: {ex.PrimarySignal} | Bounds: [{ex.ExpectedMin:G6}, {ex.ExpectedMax:G6}]\n";
            File.WriteAllText(cirPath, header + ex.Netlist.Trim() + "\n");

            var verifyManifest = new
            {
                ex.Id,
                ex.Category,
                Family = string.IsNullOrWhiteSpace(ex.Family) ? ex.Category : ex.Family,
                ex.Name,
                ex.Description,
                ex.Notes,
                Analysis = ex.Analysis.ToString(),
                ex.PrimarySignal,
                ex.ExpectedMin,
                ex.ExpectedMax,
                ex.NgspiceComparable,
                ex.CheckLiveEquivalence,
                ex.StepS,
                ex.StopS,
                ex.FreqStartHz,
                ex.FreqStopHz,
                CircuitFile = cirRel
            };
            File.WriteAllText(verifyPath, JsonSerializer.Serialize(verifyManifest, DatasetJsonOptions));

            indexItems.Add(new
            {
                ex.Id,
                ex.Category,
                Family = string.IsNullOrWhiteSpace(ex.Family) ? ex.Category : ex.Family,
                ex.Name,
                ex.Description,
                ex.Notes,
                Analysis = ex.Analysis.ToString(),
                ex.PrimarySignal,
                ex.NgspiceComparable,
                ex.CheckLiveEquivalence,
                CircuitFile = cirRel,
                VerifyFile = verifyRel
            });
        }

        string indexPath = Path.Combine(outputDirectory, "index.json");
        var indexDoc = new
        {
            Schema = "spice-v2.examples.index.v1",
            TotalCircuits = entries.Count,
            Categories = catSet.OrderBy(c => c, StringComparer.OrdinalIgnoreCase).ToList(),
            Examples = indexItems
        };
        File.WriteAllText(indexPath, JsonSerializer.Serialize(indexDoc, DatasetJsonOptions));
        return new ExampleDatasetExportResult(outputDirectory, entries.Count, catSet.Count, indexPath);
    }

    private static IReadOnlyList<CuratedExampleEntry> BuildAll()
    {
        var list = new List<CuratedExampleEntry>(1100);

        // 1. BASICS (15 parametric linear/bridge/ladder/controlled-source circuits)
        (double Vin, double R1, double R2, string Tag)[] dividers =
        [
            (10.0, 1000, 1000, "half"),
            (12.0, 2000, 1000, "third"),
            (5.0, 1000, 2000, "3v3"),
            (24.0, 10000, 2000, "4v_sense"),
            (3.3, 4700, 4700, "midrail")
        ];
        foreach (var d in dividers)
        {
            double vExp = d.Vin * d.R2 / (d.R1 + d.R2);
            list.Add(new CuratedExampleEntry(
                $"basics_div_{d.Tag}", "basics", $"Voltage Divider ({d.Vin:G3}V -> {vExp:F2}V)",
                $"Resistive divider R1={d.R1:G4}Ω, R2={d.R2:G4}Ω.", AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"* Divider {d.Tag}\nV1 in 0 {d.Vin}\nR1 in out {d.R1}\nR2 out 0 {d.R2}\n.end"),
                "V(out)", vExp - 0.02, vExp + 0.02));
        }

        // Wheatstone bridges (balanced & unbalanced)
        (double R4, string Tag, double DiffExp)[] bridges =
        [
            (1000, "balanced", 0.0),
            (1100, "strain_pos", 10.0 * (1100.0 / 2100.0 - 0.5)),
            (900, "strain_neg", 10.0 * (900.0 / 1900.0 - 0.5))
        ];
        foreach (var b in bridges)
        {
            list.Add(new CuratedExampleEntry(
                $"basics_bridge_{b.Tag}", "basics", $"Wheatstone Bridge ({b.Tag})",
                $"10V Wheatstone sensor bridge with R4={b.R4}Ω.", AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"* Bridge {b.Tag}\nV1 vin 0 10\nR1 vin va 1000\nR2 va 0 1000\nR3 vin vb 1000\nR4 vb 0 {b.R4}\nE1 out 0 vb va 1\n.end"),
                "V(out)", b.DiffExp - 0.02, b.DiffExp + 0.02));
        }

        // R-2R DAC codes (4 codes)
        int[] dacCodes = [1, 5, 10, 15];
        foreach (int code in dacCodes)
        {
            double b0 = (code & 1) != 0 ? 5.0 : 0.0;
            double b1 = (code & 2) != 0 ? 5.0 : 0.0;
            double b2 = (code & 4) != 0 ? 5.0 : 0.0;
            double b3 = (code & 8) != 0 ? 5.0 : 0.0;
            double vExp = 5.0 * code / 16.0;
            list.Add(new CuratedExampleEntry(
                $"basics_r2r_code{code}", "basics", $"4-Bit R-2R Ladder DAC (Code {code}/15)",
                $"4-bit binary R-2R ladder expecting {vExp:F3}V.", AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"""
                    * 4-bit R-2R DAC code {code}
                    V0 b0 0 {b0}
                    V1 b1 0 {b1}
                    V2 b2 0 {b2}
                    V3 b3 0 {b3}
                    Rterm n0 0 2k
                    R0 b0 n0 2k
                    Rs0 n0 n1 1k
                    R1 b1 n1 2k
                    Rs1 n1 n2 1k
                    R2 b2 n2 2k
                    Rs2 n2 out 1k
                    R3 b3 out 2k
                    .end
                    """),
                "V(out)", vExp - 0.02, vExp + 0.02));
        }

        // VCVS, VCCS, Norton equivalent (3 circuits)
        list.Add(new CuratedExampleEntry(
            "basics_vcvs_gain4", "basics", "VCVS Gain-of-4 Buffer",
            "Ideal voltage-controlled voltage source with gain 4.", AnalysisKind.OperatingPoint,
            "* VCVS\nV1 in 0 1.5\nR1 in 0 10k\nE1 out 0 in 0 4\nRload out 0 1k\n.end",
            "V(out)", 5.99, 6.01));
        list.Add(new CuratedExampleEntry(
            "basics_vccs_gm", "basics", "VCCS Transconductance Stage",
            "gm = 2 mS driving 1 kOhm load -> Av = -2.", AnalysisKind.OperatingPoint,
            "* VCCS\nV1 in 0 2.0\nR1 in 0 10k\nG1 out 0 in 0 2e-3\nRload out 0 1k\n.end",
            "V(out)", -4.01, -3.99));
        list.Add(new CuratedExampleEntry(
            "basics_norton_current", "basics", "Norton Current Divider",
            "10 mA source split between 1k and 3k -> Vout = 7.5V.", AnalysisKind.OperatingPoint,
            "* Norton\nI1 0 out 10e-3\nR1 out 0 1k\nR2 out 0 3k\n.end",
            "V(out)", 7.49, 7.51));

        // 2. FILTERS (16 circuits: RC/RL/RLC transient + AC Bode)
        (double R, double C, double Step, double Stop, string Tag)[] rcSteps =
        [
            (1000, 1e-6, 20e-6, 1e-3, "1ms_tau"),
            (10000, 100e-9, 20e-6, 1e-3, "10k_100n"),
            (470, 2.2e-6, 20e-6, 1e-3, "470_2u2"),
            (2200, 470e-9, 20e-6, 1e-3, "2k2_470n")
        ];
        foreach (var rc in rcSteps)
        {
            double tau = rc.R * rc.C;
            double v1 = 5.0 * (1.0 - Math.Exp(-rc.Stop / tau));
            list.Add(new CuratedExampleEntry(
                $"filters_rc_step_{rc.Tag}", "filters", $"RC Low-Pass Step ({rc.Tag})",
                $"1st-order RC step charging to {v1:F2}V at t={rc.Stop * 1e3:F1}ms.", AnalysisKind.Transient,
                FormattableString.Invariant($"* RC Step {rc.Tag}\nV1 in 0 PULSE(0 5 0 1u 1u 10m 20m)\nR1 in out {rc.R}\nC1 out 0 {rc.C}\n.end"),
                "V(out)", v1 - 0.15, v1 + 0.15, NgspiceComparable: true, StepS: rc.Step, StopS: rc.Stop, CheckLiveEquivalence: true));
        }

        (double R, double C, string Tag)[] rcAc =
        [
            (1000, 159.155e-9, "1khz_lp"),
            (1000, 15.9155e-9, "10khz_lp"),
            (1000, 1.59155e-9, "100khz_lp"),
            (1591.55, 100e-9, "1khz_hp")
        ];
        foreach (var f in rcAc)
        {
            bool isHp = f.Tag.EndsWith("hp");
            string net = isHp
                ? FormattableString.Invariant($"* RC HP {f.Tag}\nV1 in 0 DC 0 AC 1\nC1 in out {f.C}\nR1 out 0 {f.R}\n.end")
                : FormattableString.Invariant($"* RC LP {f.Tag}\nV1 in 0 DC 0 AC 1\nR1 in out {f.R}\nC1 out 0 {f.C}\n.end");
            list.Add(new CuratedExampleEntry(
                $"filters_ac_{f.Tag}", "filters", $"RC AC Filter ({f.Tag})",
                "1st-order AC frequency response.", AnalysisKind.Ac, net,
                "V(out)", 0.01, 1.05, NgspiceComparable: true, FreqStartHz: 100, FreqStopHz: 1e6));
        }

        // 2nd-order RLC filters (4 transient damping cases + 4 AC resonant filters)
        (double R, string Tag)[] rlcDamp = [(20, "underdamped"), (100, "near_crit"), (200, "crit_damped"), (500, "overdamped")];
        foreach (var d in rlcDamp)
        {
            list.Add(new CuratedExampleEntry(
                $"filters_rlc_tran_{d.Tag}", "filters", $"Series RLC Step ({d.Tag}, R={d.R}Ω)",
                "Series RLC step response across damping ratios.", AnalysisKind.Transient,
                FormattableString.Invariant($"* RLC {d.Tag}\nV1 in 0 PULSE(0 5 0 1u 1u 5m 10m)\nR1 in n1 {d.R}\nL1 n1 out 10m\nC1 out 0 1u\n.end"),
                "V(out)", 0.0, 9.0, NgspiceComparable: true, StepS: 10e-6, StopS: 1.5e-3, CheckLiveEquivalence: true));
        }

        (double L, double C, double R, string Tag)[] rlcAc =
        [
            (1e-3, 1e-6, 10, "bandpass_5khz"),
            (100e-6, 100e-9, 5, "bandpass_50khz"),
            (10e-6, 10e-9, 2, "bandpass_500khz"),
            (10e-3, 10e-6, 20, "notch_500hz")
        ];
        foreach (var r in rlcAc)
        {
            bool notch = r.Tag.StartsWith("notch");
            string net = notch
                ? FormattableString.Invariant($"* RLC Notch\nV1 in 0 DC 0 AC 1\nRsrc in out {r.R}\nL1 out n1 {r.L}\nC1 n1 0 {r.C}\n.end")
                : FormattableString.Invariant($"* RLC Bandpass\nV1 in 0 DC 0 AC 1\nL1 in n1 {r.L}\nC1 n1 out {r.C}\nRload out 0 {r.R}\n.end");
            list.Add(new CuratedExampleEntry(
                $"filters_rlc_ac_{r.Tag}", "filters", $"RLC AC {r.Tag}",
                "2nd-order RLC resonant AC sweep.", AnalysisKind.Ac, net,
                "V(out)", 0.0, 1.5, NgspiceComparable: true, FreqStartHz: 100, FreqStopHz: 1e6));
        }

        // 3. DIODES & RECTIFIERS (12 circuits)
        double[] diodeSupplyV = [1.5, 3.3, 5.0, 12.0];
        foreach (double vs in diodeSupplyV)
        {
            list.Add(new CuratedExampleEntry(
                $"diodes_fwd_{vs:0.#}v", "diodes", $"Silicon Diode Bias ({vs:0.#}V)",
                $"Forward-biased diode drop at Vs={vs:0.#}V through 1kΩ.", AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"* Diode {vs}V\nV1 in 0 {vs}\nR1 in out 1k\nD1 out 0 D1N4148\n.MODEL D1N4148 D(IS=2.52e-9 N=1.752 RS=0.568)\n.end"),
                "V(out)", 0.45, 0.85));
        }
        double[] zenerV = [3.3, 5.1, 9.1, 12.0];
        foreach (double vz in zenerV)
        {
            list.Add(new CuratedExampleEntry(
                $"diodes_zener_{vz:0.#}v", "diodes", $"Zener Shunt Regulator ({vz:0.#}V)",
                $"Zener regulation clamping to ~{vz:0.#}V.", AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"* Zener {vz}V\nV1 in 0 {vz + 6.0}\nR1 in out 470\nD1 0 out DZ\n.MODEL DZ D(IS=1e-14 N=1 RS=1 BV={vz} IBV=5e-3)\n.end"),
                "V(out)", vz - 0.3, vz + 0.5));
        }
        list.Add(new CuratedExampleEntry(
            "diodes_halfwave_rect", "diodes", "Half-Wave Rectifier + Filter",
            "1 kHz AC rectified into RC load.", AnalysisKind.Transient,
            "* Half-wave\nV1 in 0 SIN(0 10 1k)\nD1 in out DMOD\nR1 out 0 1k\nC1 out 0 10u\n.MODEL DMOD D(IS=1e-12 N=1.2 RS=0.5)\n.end",
            "V(out)", 3.0, 9.8, StepS: 25e-6, StopS: 3e-3, CheckLiveEquivalence: true));
        list.Add(new CuratedExampleEntry(
            "diodes_fullwave_bridge", "diodes", "Full-Wave Diode Bridge Rectifier",
            "4-diode bridge feeding filtered RC load.", AnalysisKind.Transient,
            "* Full-wave bridge\nV1 acp acn SIN(0 12 1k)\nRg acn 0 1meg\nD1 acp out DMOD\nD2 acn out DMOD\nD3 0 acp DMOD\nD4 0 acn DMOD\nRload out 0 1k\nC1 out 0 10u\n.MODEL DMOD D(IS=1e-12 N=1.2 RS=0.5)\n.end",
            "V(out)", 1.0, 11.8, StepS: 25e-6, StopS: 2e-3, CheckLiveEquivalence: true));
        list.Add(new CuratedExampleEntry(
            "diodes_clipper", "diodes", "Symmetric Diode Clipper",
            "Antiparallel diodes clamping sine wave to ±0.7V.", AnalysisKind.Transient,
            "* Clipper\nV1 in 0 SIN(0 5 1k)\nR1 in out 1k\nD1 out 0 DMOD\nD2 0 out DMOD\n.MODEL DMOD D(IS=1e-14 N=1 RS=1)\n.end",
            "V(out)", -0.9, 0.9, StepS: 25e-6, StopS: 2e-3, CheckLiveEquivalence: true));
        list.Add(new CuratedExampleEntry(
            "diodes_schottky_clamp", "diodes", "Schottky Low-Vf Clamp",
            "Low forward-voltage Schottky diode clamp (~0.3V).", AnalysisKind.OperatingPoint,
            "* Schottky\nV1 in 0 3.3\nR1 in out 1k\nD1 out 0 DSH\n.MODEL DSH D(IS=1e-7 N=1.05 RS=0.2)\n.end",
            "V(out)", 0.15, 0.45));

        // 4. BJT STAGES (12 circuits)
        double[] ceRc = [1000, 2200, 3300, 4700];
        foreach (double rc in ceRc)
        {
            list.Add(new CuratedExampleEntry(
                $"bjt_ce_rc{rc:0}", "bjt", $"NPN Common-Emitter (Rc={rc:0}Ω)",
                "Voltage-divider biased 2N2222 common-emitter stage.", AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"* NPN CE\nVcc vcc 0 12\nR1 vcc b 47k\nR2 b 0 10k\nRc vcc out {rc}\nRe e 0 1k\nQ1 out b e Q2N\n.MODEL Q2N NPN(IS=1e-14 BF=150 VAF=100)\n.end"),
                "V(out)", 1.0, 11.5));
        }
        double[] efVin = [2.0, 3.3, 5.0, 8.0];
        foreach (double vin in efVin)
        {
            list.Add(new CuratedExampleEntry(
                $"bjt_ef_{vin:0.#}v", "bjt", $"NPN Emitter Follower (Vin={vin:0.#}V)",
                $"Unity-gain emitter follower expecting ~{vin - 0.7:F2}V.", AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"* EF\nVcc vcc 0 12\nVin b 0 {vin}\nQ1 vcc b out Q2N\nRe out 0 1k\n.MODEL Q2N NPN(IS=1e-14 BF=150)\n.end"),
                "V(out)", vin - 0.9, vin - 0.5));
        }
        list.Add(new CuratedExampleEntry(
            "bjt_current_mirror", "bjt", "NPN Widlar/Simple Current Mirror",
            "Two-transistor BJT current mirror mirroring ~11 mA.", AnalysisKind.OperatingPoint,
            "* BJT Mirror\nVcc vcc 0 12\nRref vcc b 1k\nQ1 b b 0 Q2N\nQ2 out b 0 Q2N\nRload vcc out 500\n.MODEL Q2N NPN(IS=1e-14 BF=150 VAF=100)\n.end",
            "V(out)", 4.5, 7.5));
        list.Add(new CuratedExampleEntry(
            "bjt_diff_pair", "bjt", "BJT Differential Pair",
            "Balanced NPN long-tailed pair with 1mA tail bias.", AnalysisKind.OperatingPoint,
            "* BJT Diff Pair\nVcc vcc 0 10\nVin1 b1 0 3.0\nVin2 b2 0 3.0\nRc1 vcc out 2k\nRc2 vcc c2 2k\nQ1 out b1 tail Q2N\nQ2 c2 b2 tail Q2N\nItail tail 0 2e-3\n.MODEL Q2N NPN(IS=1e-14 BF=150)\n.end",
            "V(out)", 7.8, 8.2));
        list.Add(new CuratedExampleEntry(
            "bjt_pnp_highside", "bjt", "PNP High-Side Switch",
            "PNP common-emitter high-side load driver.", AnalysisKind.OperatingPoint,
            "* PNP switch\nVcc vcc 0 12\nVb b 0 10.5\nRb b b1 10k\nQ1 out b1 vcc QPNP\nRload out 0 1k\n.MODEL QPNP PNP(IS=1e-14 BF=120)\n.end",
            "V(out)", 4.0, 12.0));
        list.Add(new CuratedExampleEntry(
            "bjt_ce_ac_gain", "bjt", "NPN Common-Emitter AC Small-Signal",
            "AC gain sweep of capacitively coupled CE amplifier.", AnalysisKind.Ac,
            "* CE AC\nVcc vcc 0 12\nVin in 0 DC 0 AC 1m\nCin in b 10u\nR1 vcc b 47k\nR2 b 0 10k\nRc vcc out 2.2k\nRe e 0 1k\nCe e 0 100u\nQ1 out b e Q2N\n.MODEL Q2N NPN(IS=1e-14 BF=150 VAF=100)\n.end",
            "V(out)", 0.005, 0.5, FreqStartHz: 100, FreqStopHz: 1e6));

        // 5. MOSFET STAGES (12 circuits)
        double[] mosVg = [1.5, 2.0, 2.5, 3.3];
        foreach (double vg in mosVg)
        {
            list.Add(new CuratedExampleEntry(
                $"mosfet_cs_vg{vg:0.#}v", "mosfet", $"NMOS Common-Source (Vg={vg:0.#}V)",
                "Level-1 NMOS common-source amplifier DC operating point.", AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"* NMOS CS\nVdd vdd 0 5\nVg g 0 {vg}\nRd vdd out 1k\nM1 out g 0 0 MN W=20u L=1u\n.MODEL MN NMOS(LEVEL=1 VTO=0.7 KP=1e-4 LAMBDA=0.02)\n.end"),
                "V(out)", 0.05, 4.95));
        }
        double[] cmosVin = [0.0, 0.9, 1.8, 3.3];
        foreach (double vin in cmosVin)
        {
            list.Add(new CuratedExampleEntry(
                $"mosfet_cmos_inv_{vin:0.#}v", "mosfet", $"CMOS Inverter DC (Vin={vin:0.#}V)",
                "Complementary NMOS+PMOS inverter transfer point.", AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"* CMOS Inv\nVdd vdd 0 3.3\nVin in 0 {vin}\nMp out in vdd vdd MP W=20u L=1u\nMn out in 0 0 MN W=10u L=1u\n.MODEL MN NMOS(LEVEL=1 VTO=0.7 KP=1e-4 LAMBDA=0.02)\n.MODEL MP PMOS(LEVEL=1 VTO=-0.7 KP=5e-5 LAMBDA=0.02)\n.end"),
                "V(out)", -0.05, 3.35));
        }
        list.Add(new CuratedExampleEntry(
            "mosfet_source_follower", "mosfet", "NMOS Source Follower",
            "Common-drain MOSFET buffer stage.", AnalysisKind.OperatingPoint,
            "* SF\nVdd vdd 0 5\nVg g 0 3.0\nM1 vdd g out 0 MN W=50u L=1u\nRs out 0 1k\n.MODEL MN NMOS(LEVEL=1 VTO=0.7 KP=1e-4)\n.end",
            "V(out)", 1.0, 2.4));
        list.Add(new CuratedExampleEntry(
            "mosfet_current_mirror", "mosfet", "NMOS Current Mirror",
            "Matched 1:1 NMOS current mirror.", AnalysisKind.OperatingPoint,
            "* MOS Mirror\nVdd vdd 0 5\nRref vdd g 10k\nM1 g g 0 0 MN W=20u L=1u\nM2 out g 0 0 MN W=20u L=1u\nRload vdd out 5k\n.MODEL MN NMOS(LEVEL=1 VTO=0.7 KP=1e-4 LAMBDA=0.01)\n.end",
            "V(out)", 2.5, 4.2));
        list.Add(new CuratedExampleEntry(
            "mosfet_cmos_inv_tran", "mosfet", "CMOS Inverter Transient Switching",
            "Transient pulse propagation through CMOS inverter.", AnalysisKind.Transient,
            "* CMOS Tran\nVdd vdd 0 3.3\nVin in 0 PULSE(0 3.3 100n 20n 20n 300n 600n)\nMp out in vdd vdd MP W=20u L=1u\nMn out in 0 0 MN W=10u L=1u\nCload out 0 10p\n.MODEL MN NMOS(LEVEL=1 VTO=0.7 KP=1e-4)\n.MODEL MP PMOS(LEVEL=1 VTO=-0.7 KP=5e-5)\n.end",
            "V(out)", -0.1, 3.4, StepS: 10e-9, StopS: 1e-6, CheckLiveEquivalence: true));
        list.Add(new CuratedExampleEntry(
            "mosfet_bsim4_inv", "mosfet", "BSIM4 65nm CMOS Inverter",
            "Native BSIM4 LEVEL=54 CMOS inverter OP.", AnalysisKind.OperatingPoint,
            "* BSIM4 Inv\nVdd vdd 0 1.2\nVin in 0 0.0\nMp out in vdd vdd PMOS4 W=2u L=65n\nMn out in 0 0 NMOS4 W=1u L=65n\n.MODEL NMOS4 NMOS(LEVEL=54 VTH0=0.35 TOXE=2e-9 U0=0.04)\n.MODEL PMOS4 PMOS(LEVEL=54 VTH0=-0.35 TOXE=2e-9 U0=0.02)\n.end",
            "V(out)", 1.0, 1.25, NgspiceComparable: false));

        // 6. OP-AMP CIRCUITS (12 circuits using canonical E-macromodel)
        double[] invGains = [1, 2, 5, 10];
        foreach (double g in invGains)
        {
            list.Add(new CuratedExampleEntry(
                $"opamp_inv_g{g:0}", "opamp", $"Inverting Op-Amp (Gain = -{g:0})",
                $"Inverting amplifier Rf={g:0}k, Rin=1k.", AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"* Inv OpAmp\nVin in 0 1.0\nRin in inv 1k\nRf inv out {g * 1000}\nEop out 0 0 inv 1e5\nRload out 0 10k\n.end"),
                "V(out)", -g - 0.05, -g + 0.05));
        }
        double[] nonInvGains = [1, 2, 3, 11];
        foreach (double g in nonInvGains)
        {
            double rf = (g - 1.0) * 1000.0;
            string fb = rf > 0
                ? FormattableString.Invariant($"Rf out inv {rf}\nRg inv 0 1k")
                : "Rf out inv 1";
            list.Add(new CuratedExampleEntry(
                $"opamp_noninv_g{g:0}", "opamp", $"Non-Inverting Op-Amp (Gain = +{g:0})",
                $"Non-inverting amplifier targeting +{g:0} V/V.", AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"* NonInv OpAmp\nVin in 0 0.5\n{fb}\nEop out 0 in inv 1e5\nRload out 0 10k\n.end"),
                "V(out)", 0.5 * g - 0.05, 0.5 * g + 0.05));
        }
        list.Add(new CuratedExampleEntry(
            "opamp_summing", "opamp", "Inverting Summing Amplifier",
            "Sums 1V and 2V with equal 10k weights -> -3.0V.", AnalysisKind.OperatingPoint,
            "* Summing\nV1 a 0 1.0\nV2 b 0 2.0\nR1 a inv 10k\nR2 b inv 10k\nRf inv out 10k\nEop out 0 0 inv 1e5\n.end",
            "V(out)", -3.05, -2.95));
        list.Add(new CuratedExampleEntry(
            "opamp_diff", "opamp", "Difference Amplifier",
            "Subtracts Va=2V from Vb=5V -> +3.0V.", AnalysisKind.OperatingPoint,
            "* Diff Amp\nVa a 0 2.0\nVb b 0 5.0\nR1 a inv 10k\nR2 inv out 10k\nR3 b noninv 10k\nR4 noninv 0 10k\nEop out 0 noninv inv 1e5\n.end",
            "V(out)", 2.95, 3.05));
        list.Add(new CuratedExampleEntry(
            "opamp_integrator_tran", "opamp", "Active Op-Amp Integrator",
            "Integrating 1V DC step through R=10k, C=100nF (tau=1ms).", AnalysisKind.Transient,
            "* Integrator\nVin in 0 PULSE(0 1 0 1u 1u 5m 10m)\nRin in inv 10k\nCf inv out 100n\nRdc inv out 1meg\nEop out 0 0 inv 1e5\n.end",
            "V(out)", -2.0, 0.1, StepS: 20e-6, StopS: 1e-3, CheckLiveEquivalence: true));
        list.Add(new CuratedExampleEntry(
            "opamp_active_lp_ac", "opamp", "Active 1st-Order Low-Pass AC",
            "Inverting active low-pass filter AC sweep.", AnalysisKind.Ac,
            "* Active LP\nVin in 0 DC 0 AC 1\nRin in inv 10k\nRf inv out 10k\nCf inv out 15.9n\nEop out 0 0 inv 1e5\n.end",
            "V(out)", 0.001, 1.05, FreqStartHz: 100, FreqStopHz: 1e6));

        // 7. POWER CONVERTERS & SEMICONDUCTORS (12 circuits)
        double[] buckDuties = [0.25, 0.42, 0.50, 0.75];
        foreach (double d in buckDuties)
        {
            double vTarget = 12.0 * d;
            list.Add(new CuratedExampleEntry(
                $"power_buck_d{(int)(d * 100)}", "power", $"Buck Averaged Stage (12V -> {vTarget:F1}V)",
                $"LC buck stage at {d * 100:F0}% duty settling to ~{vTarget:F1}V.", AnalysisKind.Transient,
                FormattableString.Invariant($"* Buck D={d}\nVsw sw 0 PULSE(0 12 0 100n 100n {d * 20e-6:E4} 20u)\nRsw sw n1 0.1\nL1 n1 out 220u\nC1 out 0 47u\nRload out 0 10\n.end"),
                "V(out)", vTarget - 1.5, vTarget + 1.5, StepS: 2e-6, StopS: 2e-3, CheckLiveEquivalence: true));
        }
        list.Add(new CuratedExampleEntry(
            "power_rc_snubber", "power", "RC Switching Snubber",
            "Damped RC snubber suppressing inductive turn-off ring.", AnalysisKind.Transient,
            "* Snubber\nV1 in 0 PULSE(0 24 0 1u 1u 2m 4m)\nL1 in out 100u\nCpar out 0 1u\nRsnub out sn 10\nCsnub sn 0 4.7u\nRload out 0 50\n.end",
            "V(out)", 0.0, 35.0, StepS: 5e-6, StopS: 500e-6, CheckLiveEquivalence: true));
        list.Add(new CuratedExampleEntry(
            "power_softstart_rc", "power", "Power Rail Soft-Start Ramp",
            "RC soft-start ramping 12V load smoothly.", AnalysisKind.Transient,
            "* Softstart\nV1 in 0 PULSE(0 12 0 1u 1u 10m 20m)\nR1 in out 100\nC1 out 0 10u\nRload out 0 1k\n.end",
            "V(out)", 4.0, 11.5, StepS: 25e-6, StopS: 2e-3, CheckLiveEquivalence: true));
        list.Add(new CuratedExampleEntry(
            "power_ldo_reg", "power", "LDO 5V -> 3.3V Behavioral Regulator",
            "Part-Wizard synthesized LDO regulating 5V down to 3.3V.", AnalysisKind.OperatingPoint,
            "* LDO\nVin in 0 5.0\nIq in 0 1e-3\nBreg reg 0 V={min(3.3, max(0, v(in)-0.3))}\nRout reg out 0.05\nRload out 0 33\n.end",
            "V(out)", 3.25, 3.31, NgspiceComparable: false));
        list.Add(new CuratedExampleEntry(
            "power_vdmos_switch", "power", "Power VDMOS Low-Side Switch",
            "Native VDMOS power switch driving 24V resistive load.", AnalysisKind.OperatingPoint,
            "* VDMOS\nVdd vdd 0 24\nVg g 0 10\nRload vdd out 10\nM1 out g 0 0 VDM\n.MODEL VDM VDMOS(VTO=2.0 KP=10 RD=0.05 RS=0.02)\n.end",
            "V(out)", 0.0, 3.0, NgspiceComparable: false));
        list.Add(new CuratedExampleEntry(
            "power_igbt_stage", "power", "Power IGBT High-Voltage Switch",
            "Native Hefner-style NIGBT switching 100V bus.", AnalysisKind.OperatingPoint,
            "* IGBT\nVbus bus 0 100\nVg g 0 15\nRload bus out 20\nZ1 out g 0 QIGBT\n.MODEL QIGBT NIGBT(VTO=4.0 KP=5 VCE_KNEE=1.2 RC_ON=0.1)\n.end",
            "V(out)", 0.5, 15.0, NgspiceComparable: false));
        list.Add(new CuratedExampleEntry(
            "power_scr_triggered", "power", "Power SCR Thyristor Gate-Triggered Latch",
            "Native SCR forward-blocking then latched ON by 5V gate trigger pulse.", AnalysisKind.Transient,
            "* SCR Latch\n.MODEL S2N5060 SCR(VTM=0.9 RTM=0.05 IGT=5m VGT=0.7 RGK=100 IH=15m VBO=400 VBR=400 TON=0.5u CAK=20p)\nVs sup 0 50\nRload sup out 10\nVg gdrv 0 PULSE(0 5 5u 0.5u 0.5u 10u 200u)\nRg gdrv gate 100\nZ1 out gate 0 S2N5060\n.end",
            "V(out)", 0.5, 5.0, NgspiceComparable: false, StepS: 1e-6, StopS: 30e-6, CheckLiveEquivalence: true));
        list.Add(new CuratedExampleEntry(
            "power_coupled_xfmr", "power", "1:2 Coupled Transformer AC",
            "Ideal/high-k coupled inductor 1:2 step-up transformer.", AnalysisKind.Ac,
            "* Xfmr\nV1 in 0 DC 0 AC 1\nR1 in p1 1\nL1 p1 0 10m\nL2 out 0 40m\nK1 L1 L2 0.999\nRload out 0 10k\n.end",
            "V(out)", 1.8, 2.05, FreqStartHz: 1e3, FreqStopHz: 1e5));
        list.Add(new CuratedExampleEntry(
            "power_3winding_flyback", "power", "3-Winding Coupled Transformer AC",
            "Multi-winding K1 L1 L2 L3 producing dual secondary outputs.", AnalysisKind.Ac,
            "* 3-winding\nV1 in 0 DC 0 AC 1\nR1 in p1 1\nL1 p1 0 1m\nL2 out 0 4m\nL3 s2 0 9m\nK1 L1 L2 L3 0.999\nRl1 out 0 10k\nRl2 s2 0 10k\n.end",
            "V(out)", 1.8, 2.05, FreqStartHz: 10e3, FreqStopHz: 100e3));

        // 8. OSCILLATORS & WAVEFORM GENERATORS (9 circuits)
        double[] tankFreqs = [10e3, 100e3, 1e6];
        foreach (double f0 in tankFreqs)
        {
            double l = 100e-6;
            double c = 1.0 / (4.0 * Math.PI * Math.PI * f0 * f0 * l);
            double tPer = 1.0 / f0;
            list.Add(new CuratedExampleEntry(
                $"osc_lc_tank_{f0 / 1e3:0}khz", "oscillators", $"LC Resonant Ring ({f0 / 1e3:0} kHz)",
                "High-Q LC tank excited by initial capacitor voltage.", AnalysisKind.Transient,
                FormattableString.Invariant($"* LC Tank {f0}Hz\nL1 out 0 {l:E4}\nC1 out 0 {c:E4} IC=5\nRloss out 0 10k\n.end"),
                "V(out)", -5.2, 5.2, NgspiceComparable: true, StepS: tPer / 40.0, StopS: 3.0 * tPer, CheckLiveEquivalence: true));
        }
        list.Add(new CuratedExampleEntry(
            "osc_sin_1khz", "oscillators", "1 kHz Sine Source Reference",
            "Clean sinusoidal source through matched load.", AnalysisKind.Transient,
            "* 1kHz Sine\nV1 in 0 SIN(0 2 1k)\nR1 in out 100\nR2 out 0 100\n.end",
            "V(out)", -1.05, 1.05, StepS: 25e-6, StopS: 2e-3, CheckLiveEquivalence: true));
        list.Add(new CuratedExampleEntry(
            "osc_pulse_clock", "oscillators", "1 MHz Digital Clock + RC Load",
            "1 MHz square clock driving 10pF bus load.", AnalysisKind.Transient,
            "* 1MHz Clock\nV1 in 0 PULSE(0 3.3 0 10n 10n 480n 1u)\nR1 in out 100\nC1 out 0 10p\n.end",
            "V(out)", -0.1, 3.4, StepS: 25e-9, StopS: 2e-6, CheckLiveEquivalence: true));
        list.Add(new CuratedExampleEntry(
            "osc_pwl_ramp", "oscillators", "Periodic PWL Sawtooth Ramp",
            "Repeating piecewise-linear sawtooth waveform.", AnalysisKind.Transient,
            "* PWL Ramp\nV1 in 0 PWL(0 0 90u 5 100u 0 R=0)\nR1 in out 1k\nC1 out 0 1n\n.end",
            "V(out)", -0.1, 5.1, StepS: 5e-6, StopS: 250e-6, CheckLiveEquivalence: true));
        list.Add(new CuratedExampleEntry(
            "osc_exp_surge", "oscillators", "Double-Exponential Lightning Surge",
            "EXP waveform driving damped surge clamp.", AnalysisKind.Transient,
            "* EXP Surge\nV1 in 0 EXP(0 10 10u 20u 100u 100u)\nR1 in out 100\nR2 out 0 100\n.end",
            "V(out)", -0.1, 5.5, StepS: 10e-6, StopS: 300e-6, CheckLiveEquivalence: true));
        list.Add(new CuratedExampleEntry(
            "osc_am_modulated", "oscillators", "AM Modulated Carrier",
            "100 kHz carrier modulated by 5 kHz envelope.", AnalysisKind.Transient,
            "* AM\nV1 in 0 AM(1 1 5k 100k 0)\nR1 in out 50\nR2 out 0 50\n.end",
            "V(out)", -1.2, 1.2, StepS: 1e-6, StopS: 200e-6, CheckLiveEquivalence: true));
        list.Add(new CuratedExampleEntry(
            "osc_ring3_cmos", "oscillators", "3-Stage CMOS Ring Oscillator",
            "Self-oscillating 3-stage CMOS inverter ring.", AnalysisKind.Transient,
            """
            * 3-Stage CMOS Ring Oscillator
            Vdd vdd 0 3.3
            Mp1 n2 n1 vdd vdd MP W=20u L=1u
            Mn1 n2 n1 0 0 MN W=10u L=1u
            C1 n2 0 1p
            Mp2 n3 n2 vdd vdd MP W=20u L=1u
            Mn2 n3 n2 0 0 MN W=10u L=1u
            C2 n3 0 1p
            Mp3 n1 n3 vdd vdd MP W=20u L=1u
            Mn3 n1 n3 0 0 MN W=10u L=1u
            C3 n1 0 1p IC=3.3
            .MODEL MN NMOS(LEVEL=1 VTO=0.7 KP=1e-4)
            .MODEL MP PMOS(LEVEL=1 VTO=-0.7 KP=5e-5)
            .end
            """,
            "V(n1)", -0.2, 3.5, NgspiceComparable: false, StepS: 2e-9, StopS: 100e-9, CheckLiveEquivalence: true));

        // 9. RF & TRANSMISSION LINES (10 circuits)
        double[] attenDb = [3.0, 6.0, 10.0, 20.0];
        foreach (double db in attenDb)
        {
            double k = Math.Pow(10.0, db / 20.0);
            double r1 = 50.0 * (k + 1.0) / (k - 1.0);
            double r2 = 50.0 * (k * k - 1.0) / (2.0 * k);
            double vExp = 0.5 / k; // Matched 50 Ohm source + 50 Ohm load
            list.Add(new CuratedExampleEntry(
                $"rf_pi_pad_{db:0}db", "rf_tline", $"50Ω Pi Attenuator ({db:0} dB)",
                $"Matched 50Ω Pi-pad attenuating by {db:0} dB.", AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"* {db}dB Pi Pad\nV1 s 0 1.0\nRs s in 50\nRa in 0 {r1:G6}\nRb in out {r2:G6}\nRc out 0 {r1:G6}\nRl out 0 50\n.end"),
                "V(out)", vExp - 0.01, vExp + 0.01));
        }
        double[] tAttenDb = [3.0, 6.0, 10.0];
        foreach (double db in tAttenDb)
        {
            double k = Math.Pow(10.0, db / 20.0);
            double r1 = 50.0 * (k - 1.0) / (k + 1.0);
            double r2 = 50.0 * (2.0 * k) / (k * k - 1.0);
            double vExp = 0.5 / k;
            list.Add(new CuratedExampleEntry(
                $"rf_t_pad_{db:0}db", "rf_tline", $"50Ω T Attenuator ({db:0} dB)",
                $"Matched 50Ω T-pad attenuating by {db:0} dB.", AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"* {db}dB T Pad\nV1 s 0 1.0\nRs s in 50\nR1 in mid {r1:G6}\nR2 mid 0 {r2:G6}\nR3 mid out {r1:G6}\nRl out 0 50\n.end"),
                "V(out)", vExp - 0.01, vExp + 0.01));
        }
        list.Add(new CuratedExampleEntry(
            "rf_lmatch_50_200", "rf_tline", "100 MHz L-Match (50Ω -> 200Ω)",
            "LC L-network impedance matching at 100 MHz.", AnalysisKind.Ac,
            "* L-Match\nV1 s 0 DC 0 AC 1\nRs s in 50\nL1 in out 137.8n\nC1 out 0 13.78p\nRl out 0 200\n.end",
            "V(out)", 0.5, 1.2, FreqStartHz: 10e6, FreqStopHz: 500e6));
        list.Add(new CuratedExampleEntry(
            "rf_urc_line", "rf_tline", "Uniform Distributed RC Line (U)",
            "10-section distributed RC line AC response.", AnalysisKind.Ac,
            "* URC\nV1 in 0 DC 0 AC 1\nU1 in out 0 URCMOD L=1m\n.MODEL URCMOD URC(RPERL=1000 CPERL=100p)\nRload out 0 1meg\n.end",
            "V(out)", 0.1, 1.05, FreqStartHz: 1e4, FreqStopHz: 1e7));
        list.Add(new CuratedExampleEntry(
            "rf_ideal_tline", "rf_tline", "50Ω Lossless Transmission Line (T)",
            "Matched 50Ω coax delay line transient pulse.", AnalysisKind.Transient,
            "* TLINE\nV1 s 0 PULSE(0 2 0 1n 1n 20n 50n)\nRs s in 50\nT1 in 0 out 0 Z0=50 TD=10n\nRl out 0 50\n.end",
            "V(out)", -0.1, 1.1, StepS: 1e-9, StopS: 40e-9, CheckLiveEquivalence: true));

        // 10. PRECISION, NOISE & TEMPERATURE (10 circuits)
        double[] noiseR = [1000, 10000, 100000];
        foreach (double r in noiseR)
        {
            double vnExp = Math.Sqrt(4.0 * 1.380649e-23 * 300.15 * r);
            list.Add(new CuratedExampleEntry(
                $"noise_thermal_{r:0}", "precision_noise", $"Thermal Noise ({r / 1e3:0}kΩ Johnson-Nyquist)",
                $"Adjoint .NOISE verifying sqrt(4kTR) = {vnExp * 1e9:F2} nV/√Hz.", AnalysisKind.Noise,
                FormattableString.Invariant($"* Noise {r}\nV1 in 0 DC 0 AC 1\nR1 in out {r}\n.end"),
                "onoise_v_per_sqrt_hz", vnExp * 0.9, vnExp * 1.1, NgspiceComparable: true, FreqStartHz: 1e3, FreqStopHz: 100e3));
        }
        double[] temps = [0.0, 27.0, 85.0, 125.0];
        foreach (double tc in temps)
        {
            double r1 = 1000.0 * (1.0 + 0.002 * (tc - 27.0));
            double vExp = 10.0 * 1000.0 / (r1 + 1000.0);
            list.Add(new CuratedExampleEntry(
                $"precision_temp_{tc:0}c", "precision_noise", $"TC1 Temp-Compensated Divider ({tc:0}°C)",
                $"Resistor TC1=2000 ppm/°C evaluated at .TEMP {tc:0}°C.", AnalysisKind.OperatingPoint,
                FormattableString.Invariant($"* Temp {tc}C\n.TEMP {tc}\nV1 in 0 10\nR1 in out 1000 TC1=0.002\nR2 out 0 1000\n.end"),
                "V(out)", vExp - 0.02, vExp + 0.02));
        }
        list.Add(new CuratedExampleEntry(
            "precision_jfet_bias", "precision_noise", "Low-Noise JFET Self-Biased Stage",
            "NJF common-source bias with source degeneration.", AnalysisKind.OperatingPoint,
            "* JFET\nVdd vdd 0 15\nRd vdd out 2.2k\nRs s 0 470\nRg g 0 1meg\nJ1 out g s J2N\n.MODEL J2N NJF(VTO=-2.5 BETA=1.6e-3 LAMBDA=0.01)\n.end",
            "V(out)", 5.0, 14.0));
        list.Add(new CuratedExampleEntry(
            "precision_mesfet_stage", "precision_noise", "GaAs Statz MESFET Bias",
            "Native Statz MESFET DC operating point.", AnalysisKind.OperatingPoint,
            "* MESFET\nVdd vdd 0 5\nVg g 0 -0.5\nRd vdd out 200\nZ1 out g 0 MES1\n.MODEL MES1 NMF(VTO=-2.0 BETA=2.5e-3 ALPHA=2.0 LAMBDA=0.03)\n.end",
            "V(out)", 1.0, 4.8));
        list.Add(new CuratedExampleEntry(
            "precision_noiseless_r", "precision_noise", "NOISELESS Resistor Isolation",
            "Verifies NOISELESS suppresses Johnson-Nyquist thermal noise on R1.", AnalysisKind.Noise,
            "* Noiseless R\nV1 in 0 DC 0 AC 1\nR1 in mid 10k NOISELESS\nR2 mid out 1k\n.end",
            "onoise_v_per_sqrt_hz", 3.5e-9, 4.5e-9, FreqStartHz: 1e3, FreqStopHz: 100e3));

        // Modular programmatic category generators (100% clean-room)
        AnalogCoreGenerators.Populate(list);
        OpAmpAndPowerGenerators.Populate(list);
        RfMixedAndControlGenerators.Populate(list);
        SpecialtyAndSystemGenerators.Populate(list);

        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var ex in list)
        {
            if (!seen.Add(ex.Id))
            {
                throw new InvalidOperationException($"Duplicate CuratedExampleCatalog circuit ID '{ex.Id}'.");
            }
        }

        return list;
    }
}
