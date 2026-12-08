using System.Diagnostics;
using System.Globalization;
using System.Text.RegularExpressions;
using Spice.Ir;
using Spice.Schematic;
using Spice.Sdk;

namespace Spice.App;

/// <summary>
/// Pre-flight resource estimate for a transient run (estimated steps, memory footprint, wall ms).
/// </summary>
public sealed record TransientPreflightEstimate(
    long EstimatedSteps,
    int SignalCount,
    double EstimatedMemoryMb,
    double EstimatedWallMs,
    bool IsHeavyRun,
    string Recommendation);

/// <summary>
/// Per-circuit outcome from <see cref="CircuitVerificationRunner"/>.
/// </summary>
public sealed record CircuitVerifyItemResult(
    string Id,
    string Category,
    string Analysis,
    bool Passed,
    double MeasuredValue,
    double ExpectedMin,
    double ExpectedMax,
    bool? LiveEquivalencePassed,
    double? LiveMaxAbsDiff,
    bool? NgspiceDiffPassed,
    double? NgspiceAbsDiff,
    double ElapsedMs,
    string? Error = null);

/// <summary>
/// Aggregate verification report produced by <c>spice-app verify</c>.
/// </summary>
public sealed record CircuitVerifySummary(
    int TotalCircuits,
    int PassedCircuits,
    int FailedCircuits,
    int LiveChecksPassed,
    int LiveChecksTotal,
    int NgspiceChecksPassed,
    int NgspiceChecksTotal,
    double TotalElapsedMs,
    IReadOnlyList<CircuitVerifyItemResult> Items);

/// <summary>
/// Executes automated verification over <see cref="CuratedExampleCatalog"/>:
/// 1) In-process C++26 physical &amp; bounds qualification,
/// 2) Live-vs-Batch equivalence checks (<see cref="NativeLiveSession"/> vs batch transient),
/// 3) Optional external <c>ngspice</c> differential checks when <c>ngspice</c> is available.
/// </summary>
public static partial class CircuitVerificationRunner
{
    public static TransientPreflightEstimate EstimateTransientPreflight(
        int nodeCount,
        int elementCount,
        double stepS,
        double stopS)
    {
        long steps = (stepS > 0 && stopS > 0) ? Math.Max(1L, (long)Math.Ceiling(stopS / stepS)) : 100L;
        int signals = Math.Max(2, nodeCount + Math.Max(1, elementCount / 3));
        double memMb = (steps * (double)(signals + 1) * sizeof(double)) / (1024.0 * 1024.0);
        // Empirical ~1.8 us per unknown-step on single-core C++26 KLU
        double wallMs = (steps * Math.Max(4, nodeCount) * 1.8e-3);
        bool heavy = steps > 50_000 || memMb > 128.0 || wallMs > 3_000.0;
        string rec = heavy
            ? $"Heavy run ({steps:N0} steps, ~{memMb:F1} MB, ~{wallMs / 1000.0:F1} s): consider increasing dt or enabling decimated storage."
            : $"Fast interactive run ({steps:N0} steps, ~{memMb:F2} MB, ~{wallMs:F0} ms).";
        return new TransientPreflightEstimate(steps, signals, memMb, wallMs, heavy, rec);
    }

    public static Task<CircuitVerifySummary> RunAsync(
        NativeCppBackend backend,
        string? category = null,
        bool checkLive = true,
        bool checkNgspice = false,
        int maxCircuits = 0,
        CancellationToken ct = default)
    {
        var entries = CuratedExampleCatalog.Query(category);
        if (maxCircuits > 0 && entries.Count > maxCircuits)
            entries = entries.Take(maxCircuits).ToList();
        return RunEntriesAsync(backend, entries, checkLive, checkNgspice, ct);
    }

    /// <summary>
    /// Runs the full physical bounds, Live==Batch equivalence, and optional external <c>ngspice</c>
    /// verification pipeline against an explicit set of <see cref="CuratedExampleEntry"/> entries
    /// (also used by the Verification Mutation Suite to prove planted bugs are caught).
    /// </summary>
    public static async Task<CircuitVerifySummary> RunEntriesAsync(
        NativeCppBackend backend,
        IReadOnlyList<CuratedExampleEntry> entries,
        bool checkLive = true,
        bool checkNgspice = false,
        CancellationToken ct = default)
    {
        var swTotal = Stopwatch.StartNew();

        bool ngspiceReady = checkNgspice && IsNgspiceAvailable();
        var results = new CircuitVerifyItemResult[entries.Count];
        int passed = 0, livePassed = 0, liveTotal = 0, ngPassed = 0, ngTotal = 0;

        var parallelOpts = new ParallelOptions
        {
            MaxDegreeOfParallelism = Math.Clamp(Environment.ProcessorCount, 2, 8),
            CancellationToken = ct
        };

        await Parallel.ForEachAsync(Enumerable.Range(0, entries.Count), parallelOpts, async (idx, token) =>
        {
            var ex = entries[idx];
            var sw = Stopwatch.StartNew();
            try
            {
                var numOpts = new Dictionary<string, double>(StringComparer.OrdinalIgnoreCase);
                if (ex.StepS.HasValue) numOpts["step_s"] = ex.StepS.Value;
                if (ex.StopS.HasValue) numOpts["stop_s"] = ex.StopS.Value;
                if (ex.FreqStartHz.HasValue) numOpts["f_start_hz"] = ex.FreqStartHz.Value;
                if (ex.FreqStopHz.HasValue) numOpts["f_stop_hz"] = ex.FreqStopHz.Value;
                if (ex.Analysis is AnalysisKind.Ac or AnalysisKind.Noise) numOpts["points_per_decade"] = 5.0;
                if (ex.Analysis == AnalysisKind.Transient)
                {
                    numOpts["method"] = 0.0; // BackwardEuler deterministic parity
                    if (ex.Netlist.Contains("IC=", StringComparison.OrdinalIgnoreCase))
                    {
                        numOpts["uic"] = 1.0;
                    }
                }

                var deckOpts = new SpiceDeckExecutionOptions(
                    NoiseOutPositive: ex.Analysis == AnalysisKind.Noise ? "out" : null,
                    NoiseOutNegative: "0",
                    NoiseInputSourceId: ex.Analysis == AnalysisKind.Noise ? "V1" : null,
                    NumericOptions: numOpts);

                var res = await backend.RunSpiceDeckAsync(ex.Id, ex.Netlist, ex.Analysis, deckOpts, token);
                double measured = ExtractMetric(res, ex.PrimarySignal, ex.Analysis);
                bool boundsOk = double.IsFinite(measured) && measured >= ex.ExpectedMin && measured <= ex.ExpectedMax;

                bool? liveOk = null;
                double? liveDiff = null;
                if (checkLive && ex.CheckLiveEquivalence && ex.Analysis == AnalysisKind.Transient &&
                    ex.StepS.HasValue && ex.StopS.HasValue && res.RealData is not null)
                {
                    Interlocked.Increment(ref liveTotal);
                    int steps = Math.Clamp((int)Math.Round(ex.StopS.Value / ex.StepS.Value), 2, 2000);
                    int startup = ex.Netlist.Contains("IC=", StringComparison.OrdinalIgnoreCase) ? 1 : 0;
                    using var live = backend.CreateLiveSession(ex.Netlist, method: 0, startup: startup);
                    var liveRes = live.Step(ex.StepS.Value, steps, $"live_{ex.Id}");
                    double liveVal = ExtractMetric(liveRes, ex.PrimarySignal, AnalysisKind.Transient);
                    double span = Math.Max(1.0, Math.Abs(ex.ExpectedMax - ex.ExpectedMin));
                    liveDiff = Math.Abs(liveVal - measured);
                    liveOk = double.IsFinite(liveVal) && liveDiff.Value <= Math.Max(0.05, 0.02 * span);
                    if (liveOk.Value) Interlocked.Increment(ref livePassed);
                }

                bool? ngOk = null;
                double? ngDiff = null;
                if (ngspiceReady && ex.NgspiceComparable && ex.Analysis == AnalysisKind.OperatingPoint)
                {
                    Interlocked.Increment(ref ngTotal);
                    var ngVal = TryRunNgspiceOp(ex.Netlist, ex.PrimarySignal);
                    if (ngVal.HasValue)
                    {
                        ngDiff = Math.Abs(ngVal.Value - measured);
                        ngOk = ngDiff.Value <= Math.Max(5e-3, 0.02 * Math.Abs(ngVal.Value));
                        if (ngOk.Value) Interlocked.Increment(ref ngPassed);
                    }
                    else
                    {
                        ngOk = false;
                    }
                }

                bool allOk = boundsOk && (liveOk ?? true) && (ngOk ?? true);
                if (allOk) Interlocked.Increment(ref passed);
                results[idx] = new CircuitVerifyItemResult(
                    ex.Id, ex.Category, ex.Analysis.ToString(), allOk, measured, ex.ExpectedMin, ex.ExpectedMax,
                    liveOk, liveDiff, ngOk, ngDiff, sw.Elapsed.TotalMilliseconds,
                    allOk ? null : $"boundsOk={boundsOk}, liveOk={liveOk}, ngOk={ngOk}");
            }
            catch (Exception exc)
            {
                results[idx] = new CircuitVerifyItemResult(
                    ex.Id, ex.Category, ex.Analysis.ToString(), false, double.NaN, ex.ExpectedMin, ex.ExpectedMax,
                    null, null, null, null, sw.Elapsed.TotalMilliseconds, exc.Message);
            }
        });

        return new CircuitVerifySummary(
            entries.Count, passed, entries.Count - passed,
            livePassed, liveTotal, ngPassed, ngTotal,
            swTotal.Elapsed.TotalMilliseconds, results);
    }

    public static object BuildStatusObject(CircuitVerifySummary summary)
    {
        var byCat = summary.Items
            .GroupBy(i => i.Category, StringComparer.OrdinalIgnoreCase)
            .OrderBy(g => g.Key, StringComparer.OrdinalIgnoreCase)
            .Select(g => new
            {
                Category = g.Key,
                Total = g.Count(),
                Passed = g.Count(x => x.Passed),
                Failed = g.Count(x => !x.Passed),
                LivePassed = g.Count(x => x.LiveEquivalencePassed == true),
                LiveTotal = g.Count(x => x.LiveEquivalencePassed.HasValue),
                WorstLiveDiff = g.Where(x => x.LiveMaxAbsDiff.HasValue).Select(x => x.LiveMaxAbsDiff!.Value).DefaultIfEmpty(0.0).Max(),
                NgspicePassed = g.Count(x => x.NgspiceDiffPassed == true),
                NgspiceTotal = g.Count(x => x.NgspiceDiffPassed.HasValue),
                WorstNgspiceDiff = g.Where(x => x.NgspiceAbsDiff.HasValue).Select(x => x.NgspiceAbsDiff!.Value).DefaultIfEmpty(0.0).Max()
            })
            .ToList();

        return new
        {
            Schema = "spice-v2.verification.status.v1",
            GeneratedUtc = DateTimeOffset.UtcNow.ToString("O"),
            summary.TotalCircuits,
            summary.PassedCircuits,
            summary.FailedCircuits,
            summary.LiveChecksPassed,
            summary.LiveChecksTotal,
            summary.NgspiceChecksPassed,
            summary.NgspiceChecksTotal,
            summary.TotalElapsedMs,
            Categories = byCat
        };
    }

    public static string GenerateHtmlReport(CircuitVerifySummary summary)
    {
        var sb = new System.Text.StringBuilder(16384);
        string statusColor = summary.FailedCircuits == 0 ? "#22c55e" : "#ef4444";
        sb.Append(FormattableString.Invariant($$"""
            <!doctype html>
            <html lang="en"><head><meta charset="utf-8"><title>Spice V2 Verification Report</title>
            <style>
            body{font-family:system-ui,Segoe UI,sans-serif;background:#0f172a;color:#e2e8f0;margin:0;padding:24px}
            h1,h2{margin:0 0 12px} .cards{display:grid;grid-template-columns:repeat(auto-fit,minmax(190px,1fr));gap:12px;margin:16px 0}
            .card{background:#1e293b;border:1px solid #334155;border-radius:10px;padding:14px}
            .card .v{font-size:24px;font-weight:700} .ok{color:#22c55e} .bad{color:#ef4444}
            table{width:100%;border-collapse:collapse;margin-top:12px;background:#1e293b;border-radius:8px;overflow:hidden}
            th,td{padding:8px 10px;border-bottom:1px solid #334155;text-align:left;font-size:13px}
            th{background:#0b1220;color:#94a3b8}
            </style></head><body>
            <h1>Spice V2 Native C++26 Verification Report</h1>
            <p style="color:#94a3b8">Generated {{DateTimeOffset.UtcNow:yyyy-MM-dd HH:mm:ss}} UTC · Elapsed {{summary.TotalElapsedMs:F0}} ms</p>
            <div class="cards">
              <div class="card"><div>Circuits Passed</div><div class="v" style="color:{{statusColor}}">{{summary.PassedCircuits}} / {{summary.TotalCircuits}}</div></div>
              <div class="card"><div>Live == Batch Parity</div><div class="v ok">{{summary.LiveChecksPassed}} / {{summary.LiveChecksTotal}}</div></div>
              <div class="card"><div>ngspice OP Differential</div><div class="v ok">{{summary.NgspiceChecksPassed}} / {{summary.NgspiceChecksTotal}}</div></div>
              <div class="card"><div>Categories</div><div class="v">{{summary.Items.Select(i => i.Category).Distinct(StringComparer.OrdinalIgnoreCase).Count()}}</div></div>
            </div>
            <h2>Category Breakdown</h2>
            <table><thead><tr><th>Category</th><th>Passed</th><th>Live==Batch</th><th>Worst Live Diff</th><th>ngspice OP</th><th>Worst ngspice Diff</th></tr></thead><tbody>
            """));
        foreach (var g in summary.Items.GroupBy(i => i.Category, StringComparer.OrdinalIgnoreCase).OrderBy(x => x.Key, StringComparer.OrdinalIgnoreCase))
        {
            int p = g.Count(x => x.Passed);
            int lp = g.Count(x => x.LiveEquivalencePassed == true);
            int lt = g.Count(x => x.LiveEquivalencePassed.HasValue);
            double wl = g.Where(x => x.LiveMaxAbsDiff.HasValue).Select(x => x.LiveMaxAbsDiff!.Value).DefaultIfEmpty(0.0).Max();
            int np = g.Count(x => x.NgspiceDiffPassed == true);
            int nt = g.Count(x => x.NgspiceDiffPassed.HasValue);
            double wn = g.Where(x => x.NgspiceAbsDiff.HasValue).Select(x => x.NgspiceAbsDiff!.Value).DefaultIfEmpty(0.0).Max();
            string cls = p == g.Count() ? "ok" : "bad";
            sb.Append(FormattableString.Invariant(
                $"<tr><td>{System.Net.WebUtility.HtmlEncode(g.Key)}</td><td class=\"{cls}\">{p}/{g.Count()}</td><td>{lp}/{lt}</td><td>{(lt > 0 ? wl.ToString("G3", CultureInfo.InvariantCulture) : "-")}</td><td>{np}/{nt}</td><td>{(nt > 0 ? wn.ToString("G3", CultureInfo.InvariantCulture) : "-")}</td></tr>\n"));
        }
        sb.Append("</tbody></table></body></html>");
        return sb.ToString();
    }

    private static double ExtractMetric(ResultManifestIr res, string signal, AnalysisKind kind)
    {
        if (res.RealData is not null)
        {
            if (TryLookup(res.RealData.SignalValues, signal, out var series) && series.Count > 0)
            {
                return kind == AnalysisKind.Transient ? series[^1] : series[0];
            }
            // Fallback first signal
            var first = res.RealData.SignalValues.Values.FirstOrDefault();
            if (first is { Count: > 0 }) return first[^1];
        }
        if (res.ComplexData is not null)
        {
            if (TryLookup(res.ComplexData.SignalValues, signal, out var cseries) && cseries.Count > 0)
            {
                // Return maximum AC magnitude across the sweep
                return cseries.Max(c => double.Hypot(c.Real, c.Imaginary));
            }
        }
        return double.NaN;
    }

    private static bool TryLookup<T>(IReadOnlyDictionary<string, T> map, string key, out T value)
    {
        if (map.TryGetValue(key, out value!)) return true;
        foreach (var kv in map)
        {
            if (kv.Key.Equals(key, StringComparison.OrdinalIgnoreCase))
            {
                value = kv.Value;
                return true;
            }
        }
        value = default!;
        return false;
    }

    private static bool IsNgspiceAvailable()
    {
        try
        {
            using var p = Process.Start(new ProcessStartInfo("ngspice", "--version")
            {
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                UseShellExecute = false
            });
            if (p is null) return false;
            p.WaitForExit(3000);
            return p.ExitCode == 0;
        }
        catch { return false; }
    }

    private static double? TryRunNgspiceOp(string netlist, string signal)
    {
        string tmp = Path.Combine(Path.GetTempPath(), $"spice_v2_ng_{Guid.NewGuid():N}.cir");
        try
        {
            string trimmed = signal.Trim();
            string expr;
            if ((trimmed.StartsWith("V(", StringComparison.OrdinalIgnoreCase) ||
                 trimmed.StartsWith("I(", StringComparison.OrdinalIgnoreCase)) && trimmed.EndsWith(')'))
            {
                expr = trimmed.ToLowerInvariant();
            }
            else
            {
                expr = $"v({trimmed.ToLowerInvariant()})";
            }

            string controlBlock = $".control\nset noaskquit\nop\nprint {expr}\nquit\n.endc\n.end";
            int endIdx = netlist.LastIndexOf(".end", StringComparison.OrdinalIgnoreCase);
            string patched = endIdx >= 0
                ? string.Concat(netlist.AsSpan(0, endIdx), controlBlock)
                : $"{netlist}\n{controlBlock}";
            File.WriteAllText(tmp, patched);

            using var p = Process.Start(new ProcessStartInfo("ngspice", $"-b \"{tmp}\"")
            {
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                UseShellExecute = false
            });
            if (p is null) return null;
            string stdout = p.StandardOutput.ReadToEnd();
            p.WaitForExit(5000);
            var m = NgspiceValRegex().Match(stdout);
            if (m.Success && double.TryParse(m.Groups[1].Value, NumberStyles.Float, CultureInfo.InvariantCulture, out var v))
                return v;
            return null;
        }
        catch { return null; }
        finally
        {
            try { if (File.Exists(tmp)) File.Delete(tmp); } catch { }
        }
    }

    [GeneratedRegex(@"^\s*[a-zA-Z0-9_().#]+\s*=\s*([+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?)\s*$", RegexOptions.Multiline)]
    private static partial Regex NgspiceValRegex();
}
