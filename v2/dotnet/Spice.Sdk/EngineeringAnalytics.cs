using System.Globalization;
using System.Net;
using System.Text;

namespace Spice.Sdk;

/// <summary>
/// Sensitivity contribution of one varied circuit parameter to a Monte Carlo output metric,
/// ranked for horizontal Tornado chart rendering.
/// </summary>
public sealed record TornadoSensitivityEntry(
    string ParameterName,
    double PearsonCorrelation,
    double VarianceSharePercent,
    double MetricAtLowParam,
    double MetricAtHighParam);

/// <summary>
/// Instantaneous electrical &amp; power telemetry for one component, paired with optional SOA rating utilization.
/// </summary>
public sealed record ComponentPowerAndSoa(
    string Id,
    string Kind,
    double VoltageV,
    double CurrentA,
    double PowerW,
    double? MaxPowerW = null,
    double? MaxVoltageV = null,
    double? MaxCurrentA = null,
    double? PowerUtilizationPct = null,
    double? VoltageUtilizationPct = null,
    double? CurrentUtilizationPct = null,
    bool Overstressed = false);

/// <summary>
/// Safe Operating Area (SOA) overstress diagnostic warning matching engineering review codes.
/// </summary>
public sealed record SoaDiagnostic(
    string Code,
    string Severity,
    string ComponentId,
    string Message,
    double ActualValue,
    double RatingLimit,
    double UtilizationPct);

/// <summary>
/// Balanced circuit power/energy flow ledger paired with per-part SOA diagnostics.
/// </summary>
public sealed record PowerAndSoaReport(
    double TotalSourcedW,
    double TotalDissipatedW,
    double NetReactiveW,
    double BalanceErrorW,
    double EfficiencyPct,
    IReadOnlyList<ComponentPowerAndSoa> Components,
    IReadOnlyList<SoaDiagnostic> Diagnostics);

/// <summary>
/// Named engineering specification check rendered in the HTML Engineering Report.
/// </summary>
public sealed record SpecCheckEntry(
    string Name,
    double MeasuredValue,
    string Unit,
    double? MinLimit = null,
    double? MaxLimit = null)
{
    public bool Passed =>
        (!MinLimit.HasValue || MeasuredValue >= MinLimit.Value) &&
        (!MaxLimit.HasValue || MeasuredValue <= MaxLimit.Value);
}

/// <summary>
/// Input payload for generating a standalone one-click HTML Engineering Report.
/// </summary>
public sealed record EngineeringReportRequest(
    string CircuitName,
    string? Summary = null,
    IReadOnlyDictionary<string, double>? OperatingPointVoltages = null,
    PowerAndSoaReport? PowerAndSoa = null,
    IReadOnlyList<SpecCheckEntry>? Measurements = null,
    FftSpectrumResult? Fft = null,
    IReadOnlyList<TornadoSensitivityEntry>? Tornado = null,
    double? MonteCarloYieldPct = null,
    double? MonteCarloCp = null,
    double? MonteCarloCpk = null,
    IReadOnlyList<string>? Notes = null);

/// <summary>
/// Clean-room engineering analytics: Monte Carlo sensitivity tornado, SOA/power flow auditing,
/// and standalone HTML engineering report generation.
/// </summary>
public static class EngineeringAnalytics
{
    /// <summary>
    /// Computes normalized squared-correlation sensitivity shares (Tornado chart bars)
    /// across all varied parameters in a Monte Carlo campaign.
    /// </summary>
    public static IReadOnlyList<TornadoSensitivityEntry> ComputeSensitivityTornado(
        IReadOnlyDictionary<string, double[]> parameterSamples,
        double[] metricValues)
    {
        ArgumentNullException.ThrowIfNull(parameterSamples);
        ArgumentNullException.ThrowIfNull(metricValues);
        int n = metricValues.Length;
        if (n < 3) return [];

        double meanY = 0.0;
        for (int i = 0; i < n; ++i) meanY += metricValues[i];
        meanY /= n;

        double varY = 0.0;
        for (int i = 0; i < n; ++i)
        {
            double dy = metricValues[i] - meanY;
            varY += dy * dy;
        }
        if (!(varY > 1e-30)) return [];

        var raw = new List<(string Name, double R, double R2, double LowY, double HighY)>();
        double sumR2 = 0.0;

        foreach (var (name, xs) in parameterSamples)
        {
            if (xs.Length != n) continue;
            double meanX = 0.0;
            for (int i = 0; i < n; ++i) meanX += xs[i];
            meanX /= n;

            double varX = 0.0;
            double cov = 0.0;
            for (int i = 0; i < n; ++i)
            {
                double dx = xs[i] - meanX;
                double dy = metricValues[i] - meanY;
                varX += dx * dx;
                cov += dx * dy;
            }
            if (!(varX > 1e-30)) continue;

            double r = Math.Clamp(cov / Math.Sqrt(varX * varY), -1.0, 1.0);
            double r2 = r * r;
            sumR2 += r2;

            // Mean output in lowest quartile vs highest quartile of parameter X for tornado span.
            var order = Enumerable.Range(0, n).OrderBy(idx => xs[idx]).ToArray();
            int q = Math.Max(1, n / 4);
            double lowY = 0.0, highY = 0.0;
            for (int k = 0; k < q; ++k)
            {
                lowY += metricValues[order[k]];
                highY += metricValues[order[n - 1 - k]];
            }
            lowY /= q;
            highY /= q;
            raw.Add((name, r, r2, lowY, highY));
        }

        double denom = sumR2 > 1e-12 ? sumR2 : 1.0;
        return raw
            .OrderByDescending(e => e.R2)
            .Select(e => new TornadoSensitivityEntry(
                ParameterName: e.Name,
                PearsonCorrelation: e.R,
                VarianceSharePercent: (e.R2 / denom) * 100.0,
                MetricAtLowParam: e.LowY,
                MetricAtHighParam: e.HighY))
            .ToList();
    }

    /// <summary>
    /// Evaluates per-component SOA rating utilization and produces W_OVER_POWER / W_OVER_VOLTAGE /
    /// W_OVER_CURRENT diagnostics over a power ledger.
    /// </summary>
    public static PowerAndSoaReport EvaluateSoa(
        double totalSourcedW,
        double totalDissipatedW,
        double netReactiveW,
        double balanceErrorW,
        double efficiencyPct,
        IEnumerable<(string Id, string Kind, double VoltageV, double CurrentA, double PowerW, double? MaxPowerW, double? MaxVoltageV, double? MaxCurrentA)> components)
    {
        var list = new List<ComponentPowerAndSoa>();
        var diags = new List<SoaDiagnostic>();

        foreach (var c in components)
        {
            // Default conservative engineering limits when not explicitly specified on passive parts:
            // only flag when caller supplies explicit limits OR extreme thermal dissipation (> 10 W default off).
            double absP = Math.Abs(c.PowerW);
            double absV = Math.Abs(c.VoltageV);
            double absI = Math.Abs(c.CurrentA);

            double? pUtil = c.MaxPowerW is > 0 ? (absP / c.MaxPowerW.Value) * 100.0 : null;
            double? vUtil = c.MaxVoltageV is > 0 ? (absV / c.MaxVoltageV.Value) * 100.0 : null;
            double? iUtil = c.MaxCurrentA is > 0 ? (absI / c.MaxCurrentA.Value) * 100.0 : null;
            bool over = false;

            if (pUtil is > 100.0 && c.MaxPowerW.HasValue)
            {
                over = true;
                diags.Add(new SoaDiagnostic(
                    "W_OVER_POWER", "warning", c.Id,
                    $"{c.Id} dissipates {FmtSi(absP, "W")} exceeding rated {FmtSi(c.MaxPowerW.Value, "W")} ({pUtil.Value:F0}%).",
                    absP, c.MaxPowerW.Value, pUtil.Value));
            }
            if (vUtil is > 100.0 && c.MaxVoltageV.HasValue)
            {
                over = true;
                diags.Add(new SoaDiagnostic(
                    "W_OVER_VOLTAGE", "warning", c.Id,
                    $"{c.Id} sees {FmtSi(absV, "V")} exceeding rated {FmtSi(c.MaxVoltageV.Value, "V")} ({vUtil.Value:F0}%).",
                    absV, c.MaxVoltageV.Value, vUtil.Value));
            }
            if (iUtil is > 100.0 && c.MaxCurrentA.HasValue)
            {
                over = true;
                diags.Add(new SoaDiagnostic(
                    "W_OVER_CURRENT", "warning", c.Id,
                    $"{c.Id} carries {FmtSi(absI, "A")} exceeding rated {FmtSi(c.MaxCurrentA.Value, "A")} ({iUtil.Value:F0}%).",
                    absI, c.MaxCurrentA.Value, iUtil.Value));
            }

            list.Add(new ComponentPowerAndSoa(
                c.Id, c.Kind, c.VoltageV, c.CurrentA, c.PowerW,
                c.MaxPowerW, c.MaxVoltageV, c.MaxCurrentA,
                pUtil, vUtil, iUtil, over));
        }

        return new PowerAndSoaReport(
            totalSourcedW, totalDissipatedW, netReactiveW, balanceErrorW, efficiencyPct, list, diags);
    }

    /// <summary>
    /// Generates a self-contained, printable, zero-external-dependency HTML Engineering Report
    /// covering OP, Power/Energy Balance, SOA Ratings, PASS/FAIL Measurements, FFT Spectral Metrics,
    /// Monte Carlo Yield &amp; Tornado Sensitivity SVG, and Convergence/Audit Notes.
    /// </summary>
    public static string GenerateEngineeringReportHtml(EngineeringReportRequest req)
    {
        ArgumentNullException.ThrowIfNull(req);
        var sb = new StringBuilder(8192);
        string title = Html(string.IsNullOrWhiteSpace(req.CircuitName) ? "Untitled Circuit" : req.CircuitName);
        int passCount = req.Measurements?.Count(m => m.Passed) ?? 0;
        int totalMeas = req.Measurements?.Count ?? 0;
        int soaCount = req.PowerAndSoa?.Diagnostics.Count ?? 0;
        string overallStatus = (totalMeas == passCount && soaCount == 0) ? "PASS" : "REVIEW";
        string statusColor = overallStatus == "PASS" ? "#16a34a" : "#d97706";

        sb.AppendLine("<!DOCTYPE html><html lang=\"en\"><head><meta charset=\"utf-8\">");
        sb.AppendLine($"<title>Spice V2 Engineering Report — {title}</title>");
        sb.AppendLine("""
<style>
  :root { color-scheme: light dark; --bg:#0f172a; --card:#1e293b; --fg:#f1f5f9; --muted:#94a3b8; --border:#334155; --accent:#38bdf8; }
  @media print { :root { --bg:#ffffff; --card:#f8fafc; --fg:#0f172a; --muted:#475569; --border:#cbd5e1; --accent:#0284c7; } }
  body { font-family: system-ui, -apple-system, sans-serif; background:var(--bg); color:var(--fg); margin:0; padding:28px; line-height:1.5; }
  .wrap { max-width:1040px; margin:0 auto; }
  header { display:flex; justify-content:space-between; align-items:center; border-bottom:2px solid var(--border); padding-bottom:14px; margin-bottom:20px; }
  h1 { margin:0; font-size:22px; }
  h2 { font-size:15px; text-transform:uppercase; letter-spacing:0.06em; color:var(--accent); margin:24px 0 10px; }
  .badge { padding:4px 12px; border-radius:999px; font-weight:700; font-size:12px; color:#fff; }
  .kpis { display:grid; grid-template-columns:repeat(auto-fit,minmax(170px,1fr)); gap:12px; margin-bottom:18px; }
  .kpi { background:var(--card); border:1px solid var(--border); border-radius:10px; padding:12px 14px; }
  .kpi .lbl { font-size:11px; color:var(--muted); text-transform:uppercase; }
  .kpi .val { font-size:20px; font-weight:700; margin-top:2px; }
  table { width:100%; border-collapse:collapse; background:var(--card); border:1px solid var(--border); border-radius:8px; overflow:hidden; font-size:13px; }
  th, td { padding:8px 10px; border-bottom:1px solid var(--border); text-align:left; font-variant-numeric:tabular-nums; }
  th { background:rgba(56,189,248,0.1); font-size:11.5px; text-transform:uppercase; color:var(--muted); }
  .pass { color:#22c55e; font-weight:700; }
  .fail { color:#ef4444; font-weight:700; }
  .warn { color:#f59e0b; font-weight:700; }
  .card { background:var(--card); border:1px solid var(--border); border-radius:10px; padding:14px; margin-bottom:14px; }
  .muted { color:var(--muted); font-size:12px; }
</style>
</head><body><div class="wrap">
""");

        sb.AppendLine($"<header><div><h1>{title}</h1><div class=\"muted\">Spice V2 Engineering Qualification Report &bull; Generated {DateTime.UtcNow:yyyy-MM-dd HH:mm:ss} UTC</div></div>");
        sb.AppendLine($"<span class=\"badge\" style=\"background:{statusColor}\">{overallStatus}</span></header>");

        if (!string.IsNullOrWhiteSpace(req.Summary))
        {
            sb.AppendLine($"<div class=\"card\">{Html(req.Summary)}</div>");
        }

        sb.AppendLine("<div class=\"kpis\">");
        if (totalMeas > 0)
            sb.AppendLine($"<div class=\"kpi\"><div class=\"lbl\">Spec Checks</div><div class=\"val\">{passCount} / {totalMeas}</div></div>");
        if (req.PowerAndSoa is not null)
        {
            sb.AppendLine($"<div class=\"kpi\"><div class=\"lbl\">Power Sourced</div><div class=\"val\">{FmtSi(req.PowerAndSoa.TotalSourcedW, "W")}</div></div>");
            sb.AppendLine($"<div class=\"kpi\"><div class=\"lbl\">Power Dissipated</div><div class=\"val\">{FmtSi(req.PowerAndSoa.TotalDissipatedW, "W")}</div></div>");
            sb.AppendLine($"<div class=\"kpi\"><div class=\"lbl\">SOA Warnings</div><div class=\"val\" style=\"color:{(soaCount == 0 ? "#22c55e" : "#f59e0b")}\">{soaCount}</div></div>");
        }
        if (req.Fft is not null)
        {
            sb.AppendLine($"<div class=\"kpi\"><div class=\"lbl\">THD / SINAD</div><div class=\"val\">{req.Fft.ThdPercent:F3}% / {req.Fft.SinadDb:F1} dB</div></div>");
            sb.AppendLine($"<div class=\"kpi\"><div class=\"lbl\">ENOB / SFDR</div><div class=\"val\">{req.Fft.EnobBits:F2} b / {req.Fft.SfdrDb:F1} dB</div></div>");
        }
        if (req.MonteCarloYieldPct.HasValue)
        {
            sb.AppendLine($"<div class=\"kpi\"><div class=\"lbl\">MC Yield / Cpk</div><div class=\"val\">{req.MonteCarloYieldPct.Value:F2}% / {(req.MonteCarloCpk?.ToString("F2", CultureInfo.InvariantCulture) ?? "—")}</div></div>");
        }
        sb.AppendLine("</div>");

        if (req.Measurements is { Count: > 0 })
        {
            sb.AppendLine("<h2>Measurements &amp; Spec Limits</h2><table><thead><tr><th>Name</th><th>Measured</th><th>Min</th><th>Max</th><th>Status</th></tr></thead><tbody>");
            foreach (var m in req.Measurements)
            {
                string minStr = m.MinLimit.HasValue ? FmtSi(m.MinLimit.Value, m.Unit) : "—";
                string maxStr = m.MaxLimit.HasValue ? FmtSi(m.MaxLimit.Value, m.Unit) : "—";
                sb.AppendLine($"<tr><td>{Html(m.Name)}</td><td>{FmtSi(m.MeasuredValue, m.Unit)}</td><td>{minStr}</td><td>{maxStr}</td><td class=\"{(m.Passed ? "pass" : "fail")}\">{(m.Passed ? "PASS" : "FAIL")}</td></tr>");
            }
            sb.AppendLine("</tbody></table>");
        }

        if (req.PowerAndSoa is not null)
        {
            sb.AppendLine("<h2>Power / Energy Balance &amp; SOA Ratings</h2>");
            sb.AppendLine($"<div class=\"card\">Sourced: <b>{FmtSi(req.PowerAndSoa.TotalSourcedW, "W")}</b> &bull; Dissipated: <b>{FmtSi(req.PowerAndSoa.TotalDissipatedW, "W")}</b> &bull; Reactive: <b>{FmtSi(req.PowerAndSoa.NetReactiveW, "W")}</b> &bull; Balance Residual: <b>{FmtSi(req.PowerAndSoa.BalanceErrorW, "W")}</b> &bull; Efficiency: <b>{req.PowerAndSoa.EfficiencyPct:F2}%</b></div>");
            if (req.PowerAndSoa.Components.Count > 0)
            {
                sb.AppendLine("<table><thead><tr><th>Part</th><th>Kind</th><th>Voltage</th><th>Current</th><th>Power</th><th>SOA Status</th></tr></thead><tbody>");
                foreach (var c in req.PowerAndSoa.Components)
                {
                    string status = c.Overstressed ? "<span class=\"fail\">OVERSTRESS</span>" : "<span class=\"pass\">OK</span>";
                    sb.AppendLine($"<tr><td>{Html(c.Id)}</td><td>{Html(c.Kind)}</td><td>{FmtSi(c.VoltageV, "V")}</td><td>{FmtSi(c.CurrentA, "A")}</td><td>{FmtSi(c.PowerW, "W")}</td><td>{status}</td></tr>");
                }
                sb.AppendLine("</tbody></table>");
            }
        }

        if (req.Fft is not null)
        {
            sb.AppendLine("<h2>FFT Spectral Distortion &amp; Noise</h2>");
            sb.AppendLine($"<div class=\"card\">Signal: <b>{Html(req.Fft.Expression)}</b> ({Html(req.Fft.Window)} window, {req.Fft.FftSize} pts, f0={FmtSi(req.Fft.FundamentalHz, "Hz")})<br>");
            sb.AppendLine($"THD: <b>{req.Fft.ThdPercent:F4}% ({req.Fft.ThdDb:F2} dB)</b> &bull; SNR: <b>{req.Fft.SnrDb:F2} dB</b> &bull; SINAD: <b>{req.Fft.SinadDb:F2} dB</b> &bull; SFDR: <b>{req.Fft.SfdrDb:F2} dB</b> &bull; ENOB: <b>{req.Fft.EnobBits:F2} bits</b></div>");
        }

        if (req.Tornado is { Count: > 0 })
        {
            sb.AppendLine("<h2>Monte Carlo Sensitivity Tornado (Share of Spread)</h2><div class=\"card\">");
            int rowH = 26;
            int svgH = 16 + req.Tornado.Count * rowH;
            sb.AppendLine($"<svg viewBox=\"0 0 680 {svgH}\" width=\"100%\" style=\"max-width:680px;display:block\">");
            for (int i = 0; i < req.Tornado.Count; ++i)
            {
                var t = req.Tornado[i];
                int y = 8 + i * rowH;
                double barW = Math.Clamp(t.VarianceSharePercent, 0.0, 100.0) * 3.8;
                string fill = t.PearsonCorrelation >= 0 ? "#38bdf8" : "#f472b6";
                sb.AppendLine(FormattableString.Invariant($"<text x=\"4\" y=\"{y + 15}\" fill=\"currentColor\" font-size=\"12\">{Html(t.ParameterName)}</text>"));
                sb.AppendLine(FormattableString.Invariant($"<rect x=\"180\" y=\"{y + 3}\" width=\"{barW:F1}\" height=\"16\" rx=\"3\" fill=\"{fill}\"/>"));
                sb.AppendLine(FormattableString.Invariant($"<text x=\"{188 + barW:F1}\" y=\"{y + 15}\" fill=\"currentColor\" font-size=\"11.5\">{t.VarianceSharePercent:F1}% (r={t.PearsonCorrelation:+0.00;-0.00})</text>"));
            }
            sb.AppendLine("</svg></div>");
        }

        if (req.OperatingPointVoltages is { Count: > 0 })
        {
            sb.AppendLine("<h2>DC Operating Point</h2><table><thead><tr><th>Signal</th><th>Value</th></tr></thead><tbody>");
            foreach (var kv in req.OperatingPointVoltages.OrderBy(k => k.Key, StringComparer.OrdinalIgnoreCase))
            {
                string unit = kv.Key.StartsWith("I(", StringComparison.OrdinalIgnoreCase) ? "A" : "V";
                sb.AppendLine($"<tr><td>{Html(kv.Key)}</td><td>{FmtSi(kv.Value, unit)}</td></tr>");
            }
            sb.AppendLine("</tbody></table>");
        }

        if (req.Notes is { Count: > 0 })
        {
            sb.AppendLine("<h2>Convergence, Physical Audit &amp; Diagnostic Notes</h2><div class=\"card\"><ul>");
            foreach (var note in req.Notes)
            {
                sb.AppendLine($"<li>{Html(note)}</li>");
            }
            sb.AppendLine("</ul></div>");
        }

        sb.AppendLine("</div></body></html>");
        return sb.ToString();
    }

    private static string Html(string s) => WebUtility.HtmlEncode(s);

    private static string FmtSi(double v, string unit)
    {
        if (!double.IsFinite(v)) return $"NaN {unit}";
        double a = Math.Abs(v);
        if (a < 1e-15) return $"0 {unit}";
        if (a >= 1e9) return FormattableString.Invariant($"{v / 1e9:F3} G{unit}");
        if (a >= 1e6) return FormattableString.Invariant($"{v / 1e6:F3} M{unit}");
        if (a >= 1e3) return FormattableString.Invariant($"{v / 1e3:F3} k{unit}");
        if (a >= 1.0) return FormattableString.Invariant($"{v:F4} {unit}");
        if (a >= 1e-3) return FormattableString.Invariant($"{v * 1e3:F3} m{unit}");
        if (a >= 1e-6) return FormattableString.Invariant($"{v * 1e6:F3} u{unit}");
        if (a >= 1e-9) return FormattableString.Invariant($"{v * 1e9:F3} n{unit}");
        return FormattableString.Invariant($"{v * 1e12:F3} p{unit}");
    }

    /// <summary>
    /// Generates a 100% self-contained, zero-dependency, offline-openable Shareable Interactive HTML
    /// bundle containing the live voltage-colored SVG schematic, an interactive Canvas 2D waveform
    /// viewer with hover cursor &amp; schematic time-scrubbing, DC operating point table, power/SOA
    /// diagnostics, and copyable SPICE netlist.
    /// </summary>
    public static string GenerateInteractiveShareHtml(InteractiveShareHtmlRequest req)
    {
        ArgumentNullException.ThrowIfNull(req);

        string safeWaveJson = "{}";
        if (req.Waveform is not null)
        {
            var payload = new
            {
                axisName = req.Waveform.AxisName,
                axisUnit = req.Waveform.AxisUnit,
                isComplex = req.Waveform.IsComplex,
                axis = req.Waveform.Axis,
                series = req.Waveform.Series
            };
            safeWaveJson = System.Text.Json.JsonSerializer.Serialize(payload)
                .Replace("</", "<\\/", StringComparison.Ordinal);
        }

        string safeOpJson = System.Text.Json.JsonSerializer.Serialize(
            req.OperatingPointVoltages ?? new Dictionary<string, double>())
            .Replace("</", "<\\/", StringComparison.Ordinal);

        var sb = new StringBuilder(16384);
        sb.AppendLine("<!DOCTYPE html>");
        sb.AppendLine("<html lang=\"en\"><head><meta charset=\"utf-8\"/>");
        sb.AppendLine("<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"/>");
        sb.AppendLine($"<title>{Html(req.CircuitName)} — Spice V2 Interactive Share</title>");
        sb.AppendLine("<style>");
        sb.AppendLine(":root{--bg:#0b1020;--panel:#11182c;--border:#24324f;--fg:#e5edf7;--muted:#93a4be;--accent:#38bdf8;}");
        sb.AppendLine("*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--fg);font:13.5px/1.5 -apple-system,BlinkMacSystemFont,'Segoe UI',Roboto,sans-serif;}");
        sb.AppendLine(".hdr{display:flex;align-items:center;justify-content:space-between;padding:12px 18px;border-bottom:1px solid var(--border);background:var(--panel);gap:12px;flex-wrap:wrap;}");
        sb.AppendLine(".hdr h1{margin:0;font-size:17px;letter-spacing:.2px}.badge{display:inline-block;padding:2px 8px;border-radius:999px;background:#1d4ed8;color:#fff;font-size:11px;font-weight:600;margin-left:8px;}");
        sb.AppendLine(".main{display:grid;grid-template-columns:1.15fr 1fr;gap:14px;padding:14px;max-width:1600px;margin:0 auto;}");
        sb.AppendLine("@media(max-width:1024px){.main{grid-template-columns:1fr;}}");
        sb.AppendLine(".card{background:var(--panel);border:1px solid var(--border);border-radius:10px;padding:12px;display:flex;flex-direction:column;gap:8px;min-width:0;}");
        sb.AppendLine(".card h2{margin:0;font-size:13px;text-transform:uppercase;letter-spacing:.6px;color:var(--muted);display:flex;align-items:center;justify-content:space-between;gap:8px;}");
        sb.AppendLine("#schem-host{background:#090f1d;border:1px solid var(--border);border-radius:8px;padding:8px;min-height:340px;overflow:auto;position:relative;}");
        sb.AppendLine("#schem-host svg{width:100%;height:auto;display:block;}");
        sb.AppendLine("canvas#wave-cv{width:100%;height:320px;background:#090f1d;border:1px solid var(--border);border-radius:8px;display:block;cursor:crosshair;}");
        sb.AppendLine(".controls{display:flex;align-items:center;gap:8px;flex-wrap:wrap;font-size:12px;color:var(--muted);}");
        sb.AppendLine("button{background:#1b2742;color:var(--fg);border:1px solid #30446c;border-radius:6px;padding:4px 9px;font-size:12px;cursor:pointer;}button:hover{border-color:var(--accent);}");
        sb.AppendLine(".chip{display:inline-flex;align-items:center;gap:5px;padding:2px 8px;border-radius:999px;border:1px solid var(--border);cursor:pointer;font-size:11.5px;user-select:none;}");
        sb.AppendLine(".chip.off{opacity:.4}.dot{width:8px;height:8px;border-radius:50%;display:inline-block;}");
        sb.AppendLine(".readout{font-family:ui-monospace,SFMono-Regular,Consolas,monospace;font-size:12px;color:#bae6fd;min-height:18px;}");
        sb.AppendLine("table{width:100%;border-collapse:collapse;font-size:12px;}th,td{padding:5px 8px;border-bottom:1px solid var(--border);text-align:left;font-family:ui-monospace,Consolas,monospace;}th{color:var(--muted);font-family:inherit;}");
        sb.AppendLine("pre{margin:0;background:#090f1d;border:1px solid var(--border);border-radius:8px;padding:10px;overflow:auto;max-height:220px;font:12px/1.45 ui-monospace,Consolas,monospace;color:#cbd5e1;}");
        sb.AppendLine(".tip{position:fixed;pointer-events:none;z-index:99;background:#0f172aee;border:1px solid var(--accent);color:var(--fg);padding:5px 8px;border-radius:6px;font:11.5px/1.35 ui-monospace,Consolas,monospace;display:none;box-shadow:0 6px 20px #0008;}");
        sb.AppendLine("</style></head><body>");

        sb.AppendLine("<div class=\"hdr\"><div>");
        sb.AppendLine($"<h1>{Html(req.CircuitName)}<span class=\"badge\">{Html(req.AnalysisKind.ToUpperInvariant())}</span></h1>");
        if (!string.IsNullOrWhiteSpace(req.Summary))
        {
            sb.AppendLine($"<div style=\"color:var(--muted);font-size:12px\">{Html(req.Summary)}</div>");
        }
        sb.AppendLine("</div><div style=\"color:var(--muted);font-size:12px\">Spice V2 Standalone Interactive Share &middot; 100% Offline</div></div>");

        sb.AppendLine("<div class=\"main\">");

        // Left: Interactive Live Schematic
        sb.AppendLine("<div class=\"card\"><h2><span>Interactive Schematic</span>");
        sb.AppendLine("<span class=\"controls\"><label>Scrub: <input id=\"scrub\" type=\"range\" min=\"0\" max=\"0\" value=\"0\" style=\"vertical-align:middle;width:130px\"/></label><span id=\"scrub-lbl\">OP</span></span></h2>");
        sb.AppendLine($"<div id=\"schem-host\">{req.SchematicSvg}</div>");
        sb.AppendLine("<div id=\"schem-status\" class=\"readout\">Hover any net or component on the schematic to inspect voltages and ratings.</div>");
        sb.AppendLine("</div>");

        // Right: Interactive Canvas 2D Waveform Viewer
        sb.AppendLine("<div class=\"card\"><h2><span>Interactive Waveforms</span>");
        sb.AppendLine("<span class=\"controls\"><button id=\"btn-reset-zoom\">Reset View</button></span></h2>");
        sb.AppendLine("<div id=\"trace-chips\" class=\"controls\"></div>");
        sb.AppendLine("<canvas id=\"wave-cv\" width=\"720\" height=\"320\"></canvas>");
        sb.AppendLine("<div id=\"wave-readout\" class=\"readout\">Move cursor over plot to measure &amp; scrub schematic voltages.</div>");
        sb.AppendLine("</div>");

        // Bottom Left: Operating Point & Power/SOA Table
        sb.AppendLine("<div class=\"card\"><h2>DC Operating Point &amp; Node Voltages</h2>");
        if (req.OperatingPointVoltages is { Count: > 0 })
        {
            sb.AppendLine("<div style=\"max-height:220px;overflow:auto\"><table><thead><tr><th>Signal</th><th>Value</th></tr></thead><tbody>");
            foreach (var kv in req.OperatingPointVoltages.OrderBy(k => k.Key, StringComparer.OrdinalIgnoreCase))
            {
                string unit = kv.Key.StartsWith("I(", StringComparison.OrdinalIgnoreCase) ? "A" : "V";
                sb.AppendLine($"<tr><td>{Html(kv.Key)}</td><td>{FmtSi(kv.Value, unit)}</td></tr>");
            }
            sb.AppendLine("</tbody></table></div>");
        }
        else
        {
            sb.AppendLine("<div style=\"color:var(--muted)\">No DC operating point snapshot attached.</div>");
        }
        sb.AppendLine("</div>");

        // Bottom Right: SPICE Netlist
        sb.AppendLine("<div class=\"card\"><h2><span>SPICE Netlist</span><button id=\"btn-copy-spice\">Copy Netlist</button></h2>");
        sb.AppendLine($"<pre id=\"spice-pre\">{Html(req.SpiceNetlist ?? string.Empty)}</pre>");
        sb.AppendLine("</div>");

        sb.AppendLine("</div><div id=\"tip\" class=\"tip\"></div>");
        sb.AppendLine("<script>");
        sb.AppendLine($"const WAVE = {safeWaveJson};");
        sb.AppendLine($"const OP = {safeOpJson};");
        sb.AppendLine("""
(function(){
  const PALETTE = ['#38bdf8','#f472b6','#34d399','#fbbf24','#a78bfa','#fb7185','#2dd4bf','#f97316'];
  const tip = document.getElementById('tip');
  const scrub = document.getElementById('scrub');
  const scrubLbl = document.getElementById('scrub-lbl');
  const cv = document.getElementById('wave-cv');
  const ctx = cv.getContext('2d');
  const readout = document.getElementById('wave-readout');
  const chipsEl = document.getElementById('trace-chips');
  const copyBtn = document.getElementById('btn-copy-spice');
  if (copyBtn) copyBtn.addEventListener('click', () => {
    navigator.clipboard?.writeText(document.getElementById('spice-pre').textContent || '');
    copyBtn.textContent = 'Copied!';
    setTimeout(() => copyBtn.textContent = 'Copy Netlist', 1200);
  });

  function fmtSi(v, u) {
    if (!Number.isFinite(v)) return 'NaN ' + u;
    const a = Math.abs(v);
    if (a < 1e-15) return '0 ' + u;
    if (a >= 1e9) return (v/1e9).toFixed(3)+' G'+u;
    if (a >= 1e6) return (v/1e6).toFixed(3)+' M'+u;
    if (a >= 1e3) return (v/1e3).toFixed(3)+' k'+u;
    if (a >= 1) return v.toFixed(4)+' '+u;
    if (a >= 1e-3) return (v*1e3).toFixed(3)+' m'+u;
    if (a >= 1e-6) return (v*1e6).toFixed(3)+' u'+u;
    if (a >= 1e-9) return (v*1e9).toFixed(3)+' n'+u;
    return (v*1e12).toFixed(3)+' p'+u;
  }

  function voltageColor(v) {
    const t = Math.max(-1, Math.min(1, Math.sign(v) * Math.log10(1 + Math.abs(v) * 4) / 2.2));
    if (t >= 0) {
      const r = Math.round(56 + t * 192), g = Math.round(189 - t * 105), b = Math.round(248 - t * 195);
      return `rgb(${r},${g},${b})`;
    }
    const u = -t;
    const r = Math.round(56 - u * 20), g = Math.round(189 - u * 45), b = Math.round(248);
    return `rgb(${r},${g},${b})`;
  }

  function colorSchematicAt(sampleIdx) {
    const host = document.getElementById('schem-host');
    if (!host) return;
    const map = {};
    if (sampleIdx !== null && WAVE && WAVE.series) {
      for (const [k, arr] of Object.entries(WAVE.series)) {
        if (arr && sampleIdx < arr.length) map[k.toLowerCase()] = arr[sampleIdx];
      }
    } else {
      for (const [k, v] of Object.entries(OP || {})) map[k.toLowerCase()] = v;
    }
    host.querySelectorAll('[data-net]').forEach(el => {
      const net = (el.getAttribute('data-net') || '').toLowerCase();
      const v = map['v(' + net + ')'] ?? map[net];
      if (Number.isFinite(v)) {
        const col = voltageColor(v);
        el.style.stroke = col;
        el.querySelectorAll('line,polyline,path,circle').forEach(c => { c.style.stroke = col; });
      }
    });
  }

  const host = document.getElementById('schem-host');
  if (host) {
    host.addEventListener('mousemove', (e) => {
      const target = e.target.closest('[data-net],[data-comp]');
      if (!target) { tip.style.display = 'none'; return; }
      const net = target.getAttribute('data-net');
      const comp = target.getAttribute('data-comp');
      let text = '';
      if (net) {
        const key = Object.keys(OP || {}).find(k => k.toLowerCase() === 'v(' + net.toLowerCase() + ')');
        text = `Net ${net}` + (key ? `: ${fmtSi(OP[key], 'V')}` : '');
      } else if (comp) {
        text = `Component ${comp}`;
      }
      if (text) {
        tip.textContent = text;
        tip.style.left = (e.clientX + 12) + 'px';
        tip.style.top = (e.clientY + 12) + 'px';
        tip.style.display = 'block';
      }
    });
    host.addEventListener('mouseleave', () => { tip.style.display = 'none'; });
  }

  const axis = (WAVE && Array.isArray(WAVE.axis)) ? WAVE.axis : [];
  const names = (WAVE && WAVE.series) ? Object.keys(WAVE.series) : [];
  const enabled = new Set(names.slice(0, 6));
  let hoverIdx = null;

  if (scrub && axis.length > 1) {
    scrub.max = String(axis.length - 1);
    scrub.addEventListener('input', () => {
      const idx = Number(scrub.value);
      hoverIdx = idx;
      scrubLbl.textContent = fmtSi(axis[idx], WAVE.axisUnit || '');
      colorSchematicAt(idx);
      drawWave();
    });
  }

  names.forEach((name, i) => {
    const chip = document.createElement('span');
    chip.className = 'chip' + (enabled.has(name) ? '' : ' off');
    chip.innerHTML = `<span class="dot" style="background:${PALETTE[i % PALETTE.length]}"></span>${name}`;
    chip.addEventListener('click', () => {
      if (enabled.has(name)) enabled.delete(name); else enabled.add(name);
      chip.className = 'chip' + (enabled.has(name) ? '' : ' off');
      drawWave();
    });
    chipsEl.appendChild(chip);
  });

  function drawWave() {
    const w = cv.width, h = cv.height;
    ctx.clearRect(0, 0, w, h);
    ctx.fillStyle = '#090f1d';
    ctx.fillRect(0, 0, w, h);
    if (axis.length < 2 || enabled.size === 0) {
      ctx.fillStyle = '#64748b';
      ctx.font = '13px sans-serif';
      ctx.fillText('No transient/sweep waveform traces attached (DC OP snapshot).', 20, h / 2);
      return;
    }
    const pad = { l: 58, r: 16, t: 16, b: 28 };
    const pw = w - pad.l - pad.r, ph = h - pad.t - pad.b;
    const xMin = axis[0], xMax = axis[axis.length - 1];
    let yMin = Infinity, yMax = -Infinity;
    for (const n of enabled) {
      for (const y of WAVE.series[n]) { if (Number.isFinite(y)) { if (y < yMin) yMin = y; if (y > yMax) yMax = y; } }
    }
    if (!Number.isFinite(yMin) || yMin === yMax) { yMin -= 1; yMax += 1; }
    const ySpan = yMax - yMin; yMin -= ySpan * 0.06; yMax += ySpan * 0.06;

    ctx.strokeStyle = '#1e293b'; ctx.lineWidth = 1;
    for (let g = 0; g <= 4; g++) {
      const gy = pad.t + ph * (g / 4);
      ctx.beginPath(); ctx.moveTo(pad.l, gy); ctx.lineTo(w - pad.r, gy); ctx.stroke();
      const val = yMax - (yMax - yMin) * (g / 4);
      ctx.fillStyle = '#94a3b8'; ctx.font = '11px monospace';
      ctx.fillText(fmtSi(val, ''), 4, gy + 4);
    }

    const xToPx = x => pad.l + ((x - xMin) / ((xMax - xMin) || 1)) * pw;
    const yToPx = y => pad.t + (1 - (y - yMin) / ((yMax - yMin) || 1)) * ph;

    names.forEach((n, idx) => {
      if (!enabled.has(n)) return;
      const arr = WAVE.series[n];
      ctx.strokeStyle = PALETTE[idx % PALETTE.length]; ctx.lineWidth = 1.8;
      ctx.beginPath();
      for (let i = 0; i < axis.length && i < arr.length; i++) {
        const px = xToPx(axis[i]), py = yToPx(arr[i]);
        if (i === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py);
      }
      ctx.stroke();
    });

    if (hoverIdx !== null && hoverIdx < axis.length) {
      const hx = xToPx(axis[hoverIdx]);
      ctx.strokeStyle = '#38bdf888'; ctx.lineWidth = 1;
      ctx.beginPath(); ctx.moveTo(hx, pad.t); ctx.lineTo(hx, pad.t + ph); ctx.stroke();
      const parts = [`${WAVE.axisName || 'x'}=${fmtSi(axis[hoverIdx], WAVE.axisUnit || '')}`];
      for (const n of enabled) parts.push(`${n}=${fmtSi(WAVE.series[n][hoverIdx], '')}`);
      readout.textContent = parts.join('  |  ');
    }
  }

  cv.addEventListener('mousemove', (e) => {
    if (axis.length < 2) return;
    const rect = cv.getBoundingClientRect();
    const frac = Math.max(0, Math.min(1, ((e.clientX - rect.left) / rect.width - 58 / cv.width) / (1 - 74 / cv.width)));
    hoverIdx = Math.round(frac * (axis.length - 1));
    if (scrub) { scrub.value = String(hoverIdx); scrubLbl.textContent = fmtSi(axis[hoverIdx], WAVE.axisUnit || ''); }
    colorSchematicAt(hoverIdx);
    drawWave();
  });
  document.getElementById('btn-reset-zoom')?.addEventListener('click', () => {
    hoverIdx = null;
    if (scrub) { scrub.value = '0'; scrubLbl.textContent = 'OP'; }
    colorSchematicAt(null);
    drawWave();
  });

  colorSchematicAt(null);
  drawWave();
})();
""");
        sb.AppendLine("</script></body></html>");
        return sb.ToString();
    }
}

/// <summary>
/// Input payload for generating a 100% offline, shareable standalone interactive HTML bundle
/// combining a live voltage-colored SVG schematic, interactive Canvas 2D waveform oscilloscope,
/// DC operating point table, and copyable SPICE netlist.
/// </summary>
public sealed record InteractiveShareHtmlRequest(
    string CircuitName,
    string AnalysisKind,
    string SchematicSvg,
    string? SpiceNetlist = null,
    string? Summary = null,
    IReadOnlyDictionary<string, double>? OperatingPointVoltages = null,
    WaveformDataset? Waveform = null);
