using System.Diagnostics;
using System.Globalization;
using System.Text.Json;
using Cameo.Netlist;
using Cameo.Netlist.Scripting;
using Spice.Cameo;
using Spice.Ir;
using Spice.Schematic;
using Spice.Sdk;

namespace Spice.App;

/// <summary>
/// .NET 11 Spice V2 Workbench Host consuming strictly public Cameo.Netlist,
/// Cameo.Netlist.Scripting, Spice.Cameo, Spice.Ir, Spice.Schematic, and Spice.Sdk APIs
/// over the in-process C++20 libspice_capi ABI (ARCH-API-002).
/// </summary>
public static class Program
{
    private static readonly JsonSerializerOptions JsonOpts = new() { WriteIndented = true };

    public static async Task<int> Main(string[] args)
    {
        if (args.Length == 0 || args[0] is "-h" or "--help" or "help")
        {
            PrintUsage();
            return 0;
        }

        try
        {
            return args[0].ToLowerInvariant() switch
            {
                "info" => RunInfo(),
                "bench-simd" => RunBenchSimd(args[1..]),
                "serve" => await RunServeAsync(args[1..]),
                "run" => await RunDeckAsync(args[1..]),
                "cameo" => await RunCameoAsync(args[1..]),
                "schematic" => await RunSchematicAsync(args[1..]),
                "library" => RunLibrary(args[1..]),
                "campaign" => await RunCampaignAsync(args[1..]),
                "mcp" => await RunMcpAsync(),
                "import" => RunExternalImport(args[1..]),
                "report" => await RunReportAsync(args[1..]),
                "verify" => await RunVerifyAsync(args[1..]),
                "generate-examples" => RunGenerateExamples(args[1..]),
                _ => UnknownCommand(args[0])
            };
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine($"error: {ex.Message}");
            return 1;
        }
    }

    private static int UnknownCommand(string cmd)
    {
        Console.Error.WriteLine($"error: unknown command '{cmd}'");
        PrintUsage();
        return 2;
    }

    private static void PrintUsage()
    {
        Console.WriteLine("""
            Spice V2 .NET 11 Workbench Host (spice-app)
            Usage:
              spice-app info
              spice-app bench-simd [--samples 65536] [--iters 200] [--json]
              spice-app serve [--port 5180]
              spice-app mcp
              spice-app generate-examples --out <dir> [--category all|basics|filters|...]
              spice-app verify [--category all|basics|filters|...] [--ngspice] [--no-live] [--json out.json] [--html report.html] [--status status.json]
              spice-app import <file(.asc|.kicad_sch|.esch)> [--out out.spice.json] [--spice out.cir]
              spice-app report <deck.cir|schematic.spice.json> [--out report.html]
              spice-app run <deck.cir> [--analysis op|dc|ac|tran|noise|hb|pss|sp]
                                       [--source V1] [--start 0] [--stop 1.2] [--step 0.1]
                                       [--f0 1e6] [--harmonics 7] [--out-p out]
              spice-app cameo <script.cameo>
                                       [--max-steps 2000000]
                                       [--spicenet out.spicenet] [--polyglot-svg out.spice.svg]
                                       [--velosim out.velosim.json] [--circuit-json out.circuit.json]
                                       [--spice out.cir]
              spice-app schematic <file(.cameo|.spicenet|.spice.svg|.velosim.json|.spice.json)>
                                       [--analysis op|dc|ac|tran]
                                       [--dialect spice|ngspice|xyce|ltspice|spectre]
                                       [--svg out.svg] [--polyglot-svg out.spice.svg]
                                       [--spicenet out.spicenet] [--velosim out.velosim.json]
                                       [--circuit-json out.circuit.json]
                                       [--spice out.cir] [--bom out.csv]
                                       [--cameo out.cameo] [--bundle out.bundle.json]
              spice-app library [list]
              spice-app campaign [--preset rc-sweep]
            """);
    }

    private static int RunGenerateExamples(string[] args)
    {
        string outDir = Path.Combine(Directory.GetCurrentDirectory(), "generated-examples");
        string? category = null;
        for (int i = 0; i < args.Length; ++i)
        {
            if (args[i] == "--out" && i + 1 < args.Length) outDir = args[++i];
            else if (args[i] == "--category" && i + 1 < args.Length) category = args[++i];
        }
        var res = CuratedExampleCatalog.ExportDataset(outDir, category);
        Console.WriteLine(
            $"Spice V2 Example Dataset Generated: {res.TotalCircuits} circuits across {res.CategoryCount} categories -> {res.OutputDirectory} (index: {res.IndexJsonPath})");
        return 0;
    }

    private static async Task<int> RunVerifyAsync(string[] args)
    {
        string? category = null;
        bool checkLive = true;
        bool checkNgspice = false;
        string? outJson = null;
        string? outHtml = null;
        string? outStatus = null;
        for (int i = 0; i < args.Length; ++i)
        {
            if (args[i] == "--category" && i + 1 < args.Length) category = args[++i];
            else if (args[i] == "--ngspice") checkNgspice = true;
            else if (args[i] == "--no-live") checkLive = false;
            else if (args[i] == "--json" && i + 1 < args.Length) outJson = args[++i];
            else if (args[i] == "--html" && i + 1 < args.Length) outHtml = args[++i];
            else if (args[i] == "--status" && i + 1 < args.Length) outStatus = args[++i];
        }
        using var backend = new NativeCppBackend(enableAudits: false);
        var summary = await CircuitVerificationRunner.RunAsync(backend, category, checkLive, checkNgspice);
        if (!string.IsNullOrWhiteSpace(outJson))
        {
            File.WriteAllText(outJson, JsonSerializer.Serialize(summary, JsonOpts));
        }
        if (!string.IsNullOrWhiteSpace(outHtml))
        {
            File.WriteAllText(outHtml, CircuitVerificationRunner.GenerateHtmlReport(summary));
        }
        if (!string.IsNullOrWhiteSpace(outStatus))
        {
            File.WriteAllText(outStatus, JsonSerializer.Serialize(CircuitVerificationRunner.BuildStatusObject(summary), JsonOpts));
        }
        Console.WriteLine(
            $"Spice V2 Verify: {summary.PassedCircuits}/{summary.TotalCircuits} circuits passed " +
            $"| Live==Batch: {summary.LiveChecksPassed}/{summary.LiveChecksTotal} " +
            $"| ngspice diff: {summary.NgspiceChecksPassed}/{summary.NgspiceChecksTotal} " +
            $"({summary.TotalElapsedMs:F0} ms)");
        foreach (var fail in summary.Items.Where(i => !i.Passed))
        {
            Console.Error.WriteLine($"  FAIL {fail.Id} ({fail.Category}): val={fail.MeasuredValue} [{fail.ExpectedMin}, {fail.ExpectedMax}] {fail.Error}");
        }
        return summary.FailedCircuits == 0 ? 0 : 1;
    }

    private static async Task<int> RunMcpAsync()
    {
        using var mcp = new SpiceMcpServer();
        await mcp.RunStdioAsync(Console.In, Console.Out);
        return 0;
    }

    private static int RunExternalImport(string[] args)
    {
        if (args.Length == 0)
        {
            Console.Error.WriteLine("usage: spice-app import <file(.asc|.kicad_sch)> [--out out.spice.json] [--spice out.cir]");
            return 2;
        }
        string inputPath = args[0];
        string? outJson = null;
        string? outSpice = null;
        for (int i = 1; i < args.Length; ++i)
        {
            if (args[i] == "--out" && i + 1 < args.Length) outJson = args[++i];
            else if (args[i] == "--spice" && i + 1 < args.Length) outSpice = args[++i];
        }
        var res = ExternalSchematicImporters.ImportAuto(inputPath, File.ReadAllText(inputPath));
        if (!string.IsNullOrWhiteSpace(outJson))
        {
            File.WriteAllText(outJson, SchematicCompiler.SerializeJson(res.Document));
        }
        if (!string.IsNullOrWhiteSpace(outSpice))
        {
            File.WriteAllText(outSpice, SchematicCompiler.ExportSpiceNetlist(res.Document));
        }
        Console.WriteLine(JsonSerializer.Serialize(new
        {
            res.SourceFormat,
            name = res.Document.Name,
            res.MappedComponentCount,
            res.NetCount,
            res.DirectiveCount,
            res.UnmappedSymbols,
            res.Warnings
        }, JsonOpts));
        return 0;
    }

    private static async Task<int> RunReportAsync(string[] args)
    {
        if (args.Length == 0)
        {
            Console.Error.WriteLine("usage: spice-app report <deck.cir|schematic.spice.json> [--out report.html]");
            return 2;
        }
        string inputPath = args[0];
        string? outHtml = null;
        for (int i = 1; i < args.Length; ++i)
        {
            if (args[i] == "--out" && i + 1 < args.Length) outHtml = args[++i];
        }
        string raw = File.ReadAllText(inputPath);
        string netlist = Path.GetExtension(inputPath).Equals(".json", StringComparison.OrdinalIgnoreCase)
            ? SchematicCompiler.ExportSpiceNetlist(SchematicCompiler.DeserializeJson(raw))
            : raw;

        using var backend = new NativeCppBackend(enableAudits: false);
        var op = await backend.RunSpiceDeckAsync("report_op", netlist, AnalysisKind.OperatingPoint);
        var opMap = new Dictionary<string, double>(StringComparer.OrdinalIgnoreCase);
        if (op.RealData is not null)
        {
            foreach (var kv in op.RealData.SignalValues)
            {
                if (kv.Value.Count > 0) opMap[kv.Key] = kv.Value[0];
            }
        }
        using var live = backend.CreateLiveSession(netlist);
        using var ldoc = JsonDocument.Parse(live.GetPowerLedgerJson());
        var lroot = ldoc.RootElement;
        var items = lroot.GetProperty("components").EnumerateArray().Select(el => (
            el.GetProperty("id").GetString() ?? "",
            el.GetProperty("kind").GetString() ?? "",
            el.GetProperty("voltageV").GetDouble(),
            el.GetProperty("currentA").GetDouble(),
            el.GetProperty("powerW").GetDouble(),
            (double?)null, (double?)null, (double?)null)).ToList();
        var soa = EngineeringAnalytics.EvaluateSoa(
            lroot.GetProperty("totalSourcedW").GetDouble(),
            lroot.GetProperty("totalDissipatedW").GetDouble(),
            lroot.GetProperty("netReactiveW").GetDouble(),
            lroot.GetProperty("balanceErrorW").GetDouble(),
            lroot.GetProperty("efficiencyPct").GetDouble(),
            items);
        var auto = backend.RecommendAutoTimestep(netlist);
        var html = EngineeringAnalytics.GenerateEngineeringReportHtml(new EngineeringReportRequest(
            CircuitName: Path.GetFileNameWithoutExtension(inputPath),
            Summary: $"Auto-timestep advisory: {auto.Reason}",
            OperatingPointVoltages: opMap,
            PowerAndSoa: soa,
            Notes: [auto.Reason]));

        if (!string.IsNullOrWhiteSpace(outHtml))
        {
            File.WriteAllText(outHtml, html);
            Console.WriteLine($"Wrote engineering report ({html.Length} bytes) to {outHtml}");
        }
        else
        {
            Console.WriteLine(html);
        }
        return 0;
    }

    private static async Task<int> RunServeAsync(string[] args)
    {
        int port = 5180;
        for (int i = 0; i < args.Length; ++i)
        {
            if (args[i] == "--port" && i + 1 < args.Length && int.TryParse(args[++i], out var p) && p >= 0 && p <= 65535)
            {
                port = p;
            }
        }
        await using var server = new WorkbenchServer(port);
        server.Start();
        Console.WriteLine($"Spice V2 Workbench listening at {server.BaseUrl} (Ctrl+C to stop)");
        using var stop = new ManualResetEventSlim(false);
        Console.CancelKeyPress += (_, e) =>
        {
            e.Cancel = true;
            stop.Set();
        };
        stop.Wait();
        return 0;
    }

    private static int RunInfo()
    {
        using var backend = new NativeCppBackend(enableAudits: true);
        var caps = backend.QueryCapabilities();
        Console.WriteLine(JsonSerializer.Serialize(new
        {
            backend = backend.BackendId,
            abi = $"{caps.AbiMajor}.{caps.AbiMinor}",
            klu_available = caps.KluAvailable,
            osdi_available = caps.OsdiAvailable,
            audits_available = caps.AuditsAvailable,
            dotnet_runtime = Environment.Version.ToString(),
            dotnet_simd_isa = SimdWaveformOps.RuntimeIsaName,
            dotnet_simd_double_lanes = SimdWaveformOps.DoubleLaneCount
        }, JsonOpts));
        return 0;
    }

    private sealed record SimdBenchRow(
        string Kernel,
        int Samples,
        double ScalarUs,
        double SimdUs,
        double Speedup,
        double MaxAbsDelta);

    private static int RunBenchSimd(string[] args)
    {
        int n = 65_536;
        int iters = 200;
        bool jsonOut = false;
        for (int i = 0; i < args.Length; ++i)
        {
            if (args[i] == "--samples" && i + 1 < args.Length && int.TryParse(args[++i], out var s) && s >= 16) n = s;
            else if (args[i] == "--iters" && i + 1 < args.Length && int.TryParse(args[++i], out var it) && it >= 1) iters = it;
            else if (args[i] == "--json") jsonOut = true;
        }

        var rng = new Random(20261201);
        var axis = new double[n];
        var a = new double[n];
        var b = new double[n];
        var yScalar = new double[n];
        var ySimd = new double[n];
        var mag = new double[n];
        var outScalar = new double[n];
        var outSimd = new double[n];
        var cRef = new ComplexSample[n];
        var cCand = new ComplexSample[n];

        for (int i = 0; i < n; ++i)
        {
            axis[i] = i * 1e-9;
            a[i] = Math.Sin(i * 0.013) * 2.5 + (rng.NextDouble() - 0.5) * 0.1;
            b[i] = a[i] + (rng.NextDouble() - 0.5) * 1e-5;
            mag[i] = Math.Pow(10.0, -6.0 + 8.0 * rng.NextDouble());
            double re = Math.Cos(i * 0.017) * 1.2 + 0.05;
            double im = Math.Sin(i * 0.017) * 1.2 - 0.03;
            cRef[i] = new ComplexSample(re, im);
            cCand[i] = new ComplexSample(re + (rng.NextDouble() - 0.5) * 1e-5, im + (rng.NextDouble() - 0.5) * 1e-5);
        }

        double sink = 0.0;
        var rows = new List<SimdBenchRow>();

        static double MeasureMedianUs(Action fn, int iterations)
        {
            // Warmup for Tier-1 RyuJIT optimization
            for (int w = 0; w < Math.Max(8, iterations / 4); ++w) fn();
            const int rounds = 5;
            var samplesUs = new double[rounds];
            int perRound = Math.Max(1, iterations / rounds);
            if (iterations >= 50)
            {
                // Auto-calibrate so each timing round takes >= 20ms, avoiding coarse VM timer jitter.
                var cal = Stopwatch.StartNew();
                for (int k = 0; k < perRound; ++k) fn();
                cal.Stop();
                if (cal.Elapsed.TotalMilliseconds < 20.0 && cal.Elapsed.TotalMilliseconds > 0.01)
                {
                    int scale = (int)Math.Ceiling(20.0 / cal.Elapsed.TotalMilliseconds);
                    perRound = Math.Min(perRound * scale, 10_000);
                }
            }
            for (int r = 0; r < rounds; ++r)
            {
                var sw = Stopwatch.StartNew();
                for (int k = 0; k < perRound; ++k) fn();
                sw.Stop();
                samplesUs[r] = sw.Elapsed.TotalMicroseconds / perRound;
            }
            Array.Sort(samplesUs);
            return Math.Max(samplesUs[rounds / 2], 1e-3);
        }

        // 1. MinMax vs LINQ Min()+Max()
        {
            double sMin = 0, sMax = 0, vMin = 0, vMax = 0;
            double tScalar = MeasureMedianUs(() => { sMin = a.Min(); sMax = a.Max(); sink += sMin + sMax; }, iters);
            double tSimd = MeasureMedianUs(() => { (vMin, vMax) = SimdWaveformOps.MinMax(a); sink += vMin + vMax; }, iters);
            rows.Add(new("MinMax (vs LINQ Min+Max)", n, tScalar, tSimd, tScalar / tSimd, Math.Max(Math.Abs(sMin - vMin), Math.Abs(sMax - vMax))));
        }

        // 2. MinMax vs scalar loop
        {
            double sMin = 0, sMax = 0, vMin = 0, vMax = 0;
            double tScalar = MeasureMedianUs(() =>
            {
                double lo = a[0], hi = a[0];
                for (int i = 1; i < a.Length; ++i)
                {
                    double v = a[i];
                    if (v < lo) lo = v;
                    if (v > hi) hi = v;
                }
                sMin = lo; sMax = hi; sink += lo + hi;
            }, iters);
            double tSimd = MeasureMedianUs(() => { (vMin, vMax) = SimdWaveformOps.MinMax(a); sink += vMin + vMax; }, iters);
            rows.Add(new("MinMax (vs scalar loop)", n, tScalar, tSimd, tScalar / tSimd, Math.Max(Math.Abs(sMin - vMin), Math.Abs(sMax - vMax))));
        }

        // 3. Dot / RMS
        {
            double sDot = 0, vDot = 0;
            double tScalar = MeasureMedianUs(() =>
            {
                double acc = 0.0;
                for (int i = 0; i < a.Length; ++i) acc += a[i] * b[i];
                sDot = acc; sink += acc;
            }, iters);
            double tSimd = MeasureMedianUs(() => { vDot = SimdWaveformOps.Dot(a, b); sink += vDot; }, iters);
            rows.Add(new("Dot (FMA 4-acc)", n, tScalar, tSimd, tScalar / tSimd, Math.Abs(sDot - vDot)));
        }

        // 4. TrapezoidalIntegral
        {
            double sInt = 0, vInt = 0;
            double tScalar = MeasureMedianUs(() =>
            {
                double acc = 0.0;
                for (int i = 0; i < a.Length - 1; ++i) acc += 0.5 * (axis[i + 1] - axis[i]) * (a[i + 1] + a[i]);
                sInt = acc; sink += acc;
            }, iters);
            double tSimd = MeasureMedianUs(() => { vInt = SimdWaveformOps.TrapezoidalIntegral(axis, a); sink += vInt; }, iters);
            rows.Add(new("TrapezoidalIntegral", n, tScalar, tSimd, tScalar / tSimd, Math.Abs(sInt - vInt)));
        }

        // 5. MeanAndStdDev
        {
            double sStd = 0, vStd = 0;
            double tScalar = MeasureMedianUs(() =>
            {
                double sum = 0.0;
                for (int i = 0; i < a.Length; ++i) sum += a[i];
                double mean = sum / a.Length;
                double sq = 0.0;
                for (int i = 0; i < a.Length; ++i) { double d = a[i] - mean; sq += d * d; }
                sStd = Math.Sqrt(sq / a.Length); sink += sStd;
            }, iters);
            double tSimd = MeasureMedianUs(() => { vStd = SimdWaveformOps.MeanAndStdDev(a).StdDev; sink += vStd; }, iters);
            rows.Add(new("MeanAndStdDev", n, tScalar, tSimd, tScalar / tSimd, Math.Abs(sStd - vStd)));
        }

        // 6. Axpy
        {
            Array.Copy(a, yScalar, n);
            Array.Copy(a, ySimd, n);
            double tScalar = MeasureMedianUs(() =>
            {
                for (int i = 0; i < n; ++i) yScalar[i] += 0.125 * b[i];
                sink += yScalar[0];
            }, iters);
            double tSimd = MeasureMedianUs(() =>
            {
                SimdWaveformOps.Axpy(ySimd, 0.125, b);
                sink += ySimd[0];
            }, iters);
            Array.Copy(a, yScalar, n);
            Array.Copy(a, ySimd, n);
            for (int i = 0; i < n; ++i) yScalar[i] += 0.125 * b[i];
            SimdWaveformOps.Axpy(ySimd, 0.125, b);
            double delta = 0.0;
            for (int i = 0; i < n; ++i) delta = Math.Max(delta, Math.Abs(yScalar[i] - ySimd[i]));
            rows.Add(new("Axpy (y += alpha*x)", n, tScalar, tSimd, tScalar / tSimd, delta));
        }

        // 7. ComplexMagnitude (SOA real/imag)
        {
            double tScalar = MeasureMedianUs(() =>
            {
                for (int i = 0; i < n; ++i) outScalar[i] = Math.Sqrt(a[i] * a[i] + b[i] * b[i]);
                sink += outScalar[0];
            }, iters);
            double tSimd = MeasureMedianUs(() =>
            {
                SimdWaveformOps.ComplexMagnitude(a, b, outSimd);
                sink += outSimd[0];
            }, iters);
            double delta = 0.0;
            for (int i = 0; i < n; ++i) delta = Math.Max(delta, Math.Abs(outScalar[i] - outSimd[i]));
            rows.Add(new("ComplexMagnitude (SOA)", n, tScalar, tSimd, tScalar / tSimd, delta));
        }

        // 8. ComplexMagnitude (ComplexSample[] vs LINQ)
        {
            double[] linqMag = [];
            double[] simdMag = [];
            double tScalar = MeasureMedianUs(() =>
            {
                linqMag = cRef.Select(c => Math.Sqrt(c.Real * c.Real + c.Imaginary * c.Imaginary)).ToArray();
                sink += linqMag[0];
            }, Math.Max(20, iters / 4));
            double tSimd = MeasureMedianUs(() =>
            {
                simdMag = SimdWaveformOps.ComplexMagnitude(cRef);
                sink += simdMag[0];
            }, Math.Max(20, iters / 4));
            double delta = 0.0;
            for (int i = 0; i < n; ++i) delta = Math.Max(delta, Math.Abs(linqMag[i] - simdMag[i]));
            rows.Add(new("ComplexMagnitude (vs LINQ)", n, tScalar, tSimd, tScalar / tSimd, delta));
        }

        // 9. MagnitudeToDb (20*log10)
        {
            double tScalar = MeasureMedianUs(() =>
            {
                for (int i = 0; i < n; ++i) outScalar[i] = 20.0 * Math.Log10(Math.Max(mag[i], 1e-30));
                sink += outScalar[0];
            }, Math.Max(20, iters / 2));
            double tSimd = MeasureMedianUs(() =>
            {
                SimdWaveformOps.MagnitudeToDb(mag, outSimd, 1e-30);
                sink += outSimd[0];
            }, Math.Max(20, iters / 2));
            double delta = 0.0;
            for (int i = 0; i < n; ++i) delta = Math.Max(delta, Math.Abs(outScalar[i] - outSimd[i]));
            rows.Add(new("MagnitudeToDb (FastDb256)", n, tScalar, tSimd, tScalar / tSimd, delta));
        }

        // 10. CompareRealSeries
        {
            double sAbs = 0, vAbs = 0;
            double tScalar = MeasureMedianUs(() =>
            {
                double ma = 0, mr = 0;
                bool ok = true;
                for (int i = 0; i < n; ++i)
                {
                    double diff = Math.Abs(a[i] - b[i]);
                    double denom = Math.Max(Math.Abs(a[i]), Math.Abs(b[i]));
                    double rel = denom > 0.0 ? diff / denom : 0.0;
                    if (diff > ma) ma = diff;
                    if (rel > mr) mr = rel;
                    if (diff > 1e-4 + 1e-3 * denom) ok = false;
                }
                sAbs = ma; sink += ma + mr + (ok ? 1.0 : 0.0);
            }, iters);
            double tSimd = MeasureMedianUs(() =>
            {
                var r = SimdWaveformOps.CompareRealSeries(a, b, 1e-4, 1e-3);
                vAbs = r.MaxAbsError; sink += r.MaxAbsError + r.MaxRelError + (r.Passed ? 1.0 : 0.0);
            }, iters);
            rows.Add(new("CompareRealSeries", n, tScalar, tSimd, tScalar / tSimd, Math.Abs(sAbs - vAbs)));
        }

        // 11. CompareComplexSeries
        {
            double sAbs = 0, vAbs = 0;
            double tScalar = MeasureMedianUs(() =>
            {
                double ma = 0, mr = 0;
                bool ok = true;
                for (int i = 0; i < n; ++i)
                {
                    double dr = cRef[i].Real - cCand[i].Real;
                    double di = cRef[i].Imaginary - cCand[i].Imaginary;
                    double diff = Math.Sqrt(dr * dr + di * di);
                    double rm = Math.Sqrt(cRef[i].Real * cRef[i].Real + cRef[i].Imaginary * cRef[i].Imaginary);
                    double cm = Math.Sqrt(cCand[i].Real * cCand[i].Real + cCand[i].Imaginary * cCand[i].Imaginary);
                    double denom = Math.Max(rm, cm);
                    double rel = denom > 0.0 ? diff / denom : 0.0;
                    if (diff > ma) ma = diff;
                    if (rel > mr) mr = rel;
                    if (diff > 1e-4 + 1e-3 * denom) ok = false;
                }
                sAbs = ma; sink += ma + mr + (ok ? 1.0 : 0.0);
            }, Math.Max(20, iters / 2));
            double tSimd = MeasureMedianUs(() =>
            {
                var r = SimdWaveformOps.CompareComplexSeries(cRef, cCand, 1e-4, 1e-3);
                vAbs = r.MaxAbsError; sink += r.MaxAbsError + r.MaxRelError + (r.Passed ? 1.0 : 0.0);
            }, Math.Max(20, iters / 2));
            rows.Add(new("CompareComplexSeries", n, tScalar, tSimd, tScalar / tSimd, Math.Abs(sAbs - vAbs)));
        }

        // 12. MinMaxDecimate
        {
            int buckets = Math.Max(1, Math.Min(1024, n / 8));
            double[] sDec = [];
            double[] vDec = [];
            double tScalar = MeasureMedianUs(() =>
            {
                var ov = new double[buckets * 2];
                for (int bk = 0; bk < buckets; ++bk)
                {
                    int start = (int)((long)bk * n / buckets);
                    int end = (int)((long)(bk + 1) * n / buckets);
                    double lo = a[start], hi = a[start];
                    for (int j = start + 1; j < end; ++j)
                    {
                        double v = a[j];
                        if (v < lo) lo = v;
                        if (v > hi) hi = v;
                    }
                    ov[bk * 2] = lo;
                    ov[bk * 2 + 1] = hi;
                }
                sDec = ov; sink += ov[0];
            }, iters);
            double tSimd = MeasureMedianUs(() =>
            {
                var (_, vals) = SimdWaveformOps.MinMaxDecimate(axis, a, buckets);
                vDec = vals; sink += vals[0];
            }, iters);
            double delta = 0.0;
            for (int i = 0; i < sDec.Length; ++i) delta = Math.Max(delta, Math.Abs(sDec[i] - vDec[i]));
            rows.Add(new($"MinMaxDecimate ({buckets} bkt)", n, tScalar, tSimd, tScalar / tSimd, delta));
        }

        if (jsonOut)
        {
            Console.WriteLine(JsonSerializer.Serialize(new
            {
                dotnet_runtime = Environment.Version.ToString(),
                dotnet_simd_isa = SimdWaveformOps.RuntimeIsaName,
                dotnet_simd_double_lanes = SimdWaveformOps.DoubleLaneCount,
                samples = n,
                iters,
                sink_checksum = sink,
                benchmarks = rows
            }, JsonOpts));
        }
        else
        {
            Console.WriteLine($"Spice V2 .NET {Environment.Version} SIMD Benchmarks | ISA={SimdWaveformOps.RuntimeIsaName} ({SimdWaveformOps.DoubleLaneCount}x double lanes) | N={n} | iters={iters}");
            Console.WriteLine($"{"Kernel",-28} {"Scalar (us)",12} {"SIMD (us)",12} {"Speedup",10} {"MaxAbsDelta",14}");
            Console.WriteLine(new string('-', 80));
            foreach (var r in rows)
            {
                Console.WriteLine($"{r.Kernel,-28} {r.ScalarUs,12:F2} {r.SimdUs,12:F2} {r.Speedup,9:F2}x {r.MaxAbsDelta,14:E2}");
            }
            if (double.IsNaN(sink)) Console.Error.WriteLine("warning: NaN sink");
        }
        return 0;
    }

    private static async Task<int> RunDeckAsync(string[] args)
    {
        if (args.Length == 0)
        {
            Console.Error.WriteLine("error: missing <deck.cir> path");
            return 2;
        }
        var deckPath = args[0];
        var analysis = AnalysisKind.OperatingPoint;
        string? sweepSrc = null;
        string? outP = null;
        var numeric = new Dictionary<string, double>();
        string? outHdf5 = null;
        string? outArrow = null;
        string? outCsv = null;

        for (int i = 1; i < args.Length; ++i)
        {
            switch (args[i])
            {
                case "--analysis" when i + 1 < args.Length:
                    analysis = ParseAnalysisKind(args[++i]);
                    break;
                case "--source" when i + 1 < args.Length:
                    sweepSrc = args[++i];
                    break;
                case "--out-p" when i + 1 < args.Length:
                    outP = args[++i];
                    break;
                case "--start" when i + 1 < args.Length:
                    numeric["start"] = ParseDouble(args[++i]);
                    break;
                case "--stop" when i + 1 < args.Length:
                    numeric["stop"] = ParseDouble(args[++i]);
                    break;
                case "--step" when i + 1 < args.Length:
                    numeric["step"] = ParseDouble(args[++i]);
                    break;
                case "--f0" when i + 1 < args.Length:
                    numeric["fundamental_hz"] = ParseDouble(args[++i]);
                    break;
                case "--harmonics" when i + 1 < args.Length:
                    numeric["harmonics"] = ParseDouble(args[++i]);
                    break;
                case "--stop-s" when i + 1 < args.Length:
                    numeric["stop_s"] = ParseDouble(args[++i]);
                    break;
                case "--step-s" when i + 1 < args.Length:
                    numeric["step_s"] = ParseDouble(args[++i]);
                    break;
                case "--hdf5" when i + 1 < args.Length:
                    outHdf5 = args[++i];
                    break;
                case "--arrow" when i + 1 < args.Length:
                    outArrow = args[++i];
                    break;
                case "--csv" when i + 1 < args.Length:
                    outCsv = args[++i];
                    break;
            }
        }

        var text = await File.ReadAllTextAsync(deckPath);
        var baseDir = Path.GetDirectoryName(Path.GetFullPath(deckPath));
        using var backend = new NativeCppBackend(enableAudits: true);
        var res = await backend.RunSpiceDeckAsync(
            Path.GetFileNameWithoutExtension(deckPath),
            text,
            analysis,
            new SpiceDeckExecutionOptions(
                BaseDirectory: baseDir,
                SweepSourceId: sweepSrc,
                NoiseOutPositive: outP,
                NoiseInputSourceId: sweepSrc,
                NumericOptions: numeric));

        if (res.Status == RunTerminalStatus.Succeeded &&
            (!string.IsNullOrWhiteSpace(outHdf5) || !string.IsNullOrWhiteSpace(outArrow) || !string.IsNullOrWhiteSpace(outCsv)))
        {
            var ds = WaveformDataset.FromManifest(res);
            if (!string.IsNullOrWhiteSpace(outHdf5))
            {
                ScientificWaveformFormats.WriteHdf5File(ds, outHdf5);
            }
            if (!string.IsNullOrWhiteSpace(outArrow))
            {
                ScientificWaveformFormats.WriteArrowIpcFile(ds, outArrow);
            }
            if (!string.IsNullOrWhiteSpace(outCsv))
            {
                File.WriteAllText(outCsv, WaveformSessionEngine.ExportCsv(ds));
            }
        }

        PrintManifestSummary(res);
        return res.Status == RunTerminalStatus.Succeeded ? 0 : 4;
    }

    private static int RunLibrary(string[] args)
    {
        var lib = new ComponentLibraryStore(ComponentLibraryStore.GetDefaultLibraryPath());
        var items = lib.ListAll().Select(p => new
        {
            id = p.Id,
            name = p.Name,
            category = p.Category,
            kind = p.BaseDeviceKindId,
            built_in = p.IsBuiltIn,
            model = p.AttachedModel?.ModelName,
            model_kind = p.AttachedModel?.Kind.ToString(),
            pins = p.Pins.Select(x => x.Name).ToArray()
        });
        Console.WriteLine(JsonSerializer.Serialize(new
        {
            storage_path = lib.StoragePath,
            count = lib.ListAll().Count,
            components = items
        }, JsonOpts));
        return 0;
    }

    private static async Task<int> RunCameoAsync(string[] args)
    {
        if (args.Length == 0)
        {
            Console.Error.WriteLine("error: missing <script.cameo> path");
            return 2;
        }
        var scriptPath = args[0];
        long maxSteps = 2_000_000;
        string? spicenetOut = null;
        string? polyglotSvgOut = null;
        string? velosimOut = null;
        string? circuitJsonOut = null;
        string? spiceOut = null;

        for (int i = 1; i < args.Length; ++i)
        {
            if (args[i] == "--max-steps" && i + 1 < args.Length && long.TryParse(args[++i], NumberStyles.Integer, CultureInfo.InvariantCulture, out var ms)) maxSteps = ms;
            else if (args[i] == "--spicenet" && i + 1 < args.Length) spicenetOut = args[++i];
            else if (args[i] == "--polyglot-svg" && i + 1 < args.Length) polyglotSvgOut = args[++i];
            else if (args[i] == "--velosim" && i + 1 < args.Length) velosimOut = args[++i];
            else if (args[i] == "--circuit-json" && i + 1 < args.Length) circuitJsonOut = args[++i];
            else if (args[i] == "--spice" && i + 1 < args.Length) spiceOut = args[++i];
        }

        var lib = new ComponentLibraryStore(ComponentLibraryStore.GetDefaultLibraryPath());
        var source = await File.ReadAllTextAsync(scriptPath);
        using var backend = new NativeCppBackend(enableAudits: true);
        var res = CameoSimulationHost.RunScript(
            source,
            backend,
            lib,
            new CameoNetlistScriptOptions(MaxSteps: maxSteps, FileName: Path.GetFileName(scriptPath)));

        if (res.Document is not null)
        {
            if (!string.IsNullOrWhiteSpace(spicenetOut))
                await File.WriteAllTextAsync(spicenetOut, FlagshipNetlist.Format(res.Document));
            if (!string.IsNullOrWhiteSpace(polyglotSvgOut))
                await File.WriteAllTextAsync(polyglotSvgOut, CameoNetlistBridge.ExportPolyglotSvg(res.Document, library: lib));
            if (!string.IsNullOrWhiteSpace(velosimOut))
                await File.WriteAllTextAsync(velosimOut, CameoNetlistBridge.ExportVeloSimNetlistJson(res.Document, lib));
            if (!string.IsNullOrWhiteSpace(circuitJsonOut))
                await File.WriteAllTextAsync(circuitJsonOut, CameoNetlistBridge.ExportCircuitJson(res.Document, lib));
            if (!string.IsNullOrWhiteSpace(spiceOut))
            {
                var schem = CameoNetlistBridge.ToSchematicDocument(res.Document, lib);
                await File.WriteAllTextAsync(spiceOut, SchematicExporter.ExportNetlist(schem, library: lib));
            }
        }

        Console.WriteLine(JsonSerializer.Serialize(new
        {
            succeeded = res.Succeeded,
            design = res.Document?.Name,
            electrical_sha256 = res.Document?.ElectricalSha256,
            layout_sha256 = res.Document?.LayoutSha256,
            runs = res.Runs.Select(r => new { case_id = r.CaseId, status = r.Status.ToString(), signals = r.Signals.Select(s => s.Id).ToArray() }),
            assertions = res.Assertions,
            diagnostics = res.Diagnostics,
            stdout = res.Stdout
        }, JsonOpts));
        return res.Succeeded ? 0 : 3;
    }

    private static async Task<int> RunSchematicAsync(string[] args)
    {
        if (args.Length == 0)
        {
            Console.Error.WriteLine("error: missing schematic/netlist path");
            return 2;
        }
        var inputPath = args[0];
        var analysis = AnalysisKind.OperatingPoint;
        var dialect = NetlistDialect.CanonicalSpice3f5;
        string? svgOut = null;
        string? polyglotSvgOut = null;
        string? spicenetOut = null;
        string? velosimOut = null;
        string? circuitJsonOut = null;
        string? spiceOut = null;
        string? bomOut = null;
        string? cameoOut = null;
        string? bundleOut = null;

        for (int i = 1; i < args.Length; ++i)
        {
            if (args[i] == "--analysis" && i + 1 < args.Length) analysis = ParseAnalysisKind(args[++i]);
            else if (args[i] == "--dialect" && i + 1 < args.Length) dialect = ParseDialect(args[++i]);
            else if (args[i] == "--svg" && i + 1 < args.Length) svgOut = args[++i];
            else if (args[i] == "--polyglot-svg" && i + 1 < args.Length) polyglotSvgOut = args[++i];
            else if (args[i] == "--spicenet" && i + 1 < args.Length) spicenetOut = args[++i];
            else if (args[i] == "--velosim" && i + 1 < args.Length) velosimOut = args[++i];
            else if (args[i] == "--circuit-json" && i + 1 < args.Length) circuitJsonOut = args[++i];
            else if (args[i] == "--spice" && i + 1 < args.Length) spiceOut = args[++i];
            else if (args[i] == "--bom" && i + 1 < args.Length) bomOut = args[++i];
            else if ((args[i] == "--cameo" || args[i] == "--starlark") && i + 1 < args.Length) cameoOut = args[++i];
            else if (args[i] == "--bundle" && i + 1 < args.Length) bundleOut = args[++i];
        }

        var lib = new ComponentLibraryStore(ComponentLibraryStore.GetDefaultLibraryPath());
        var rawText = await File.ReadAllTextAsync(inputPath);
        var trimmed = rawText.TrimStart();
        SchematicDocument doc;
        FlagshipNetlistDocument? flagshipSource = null;

        if (inputPath.EndsWith(".cameo", StringComparison.OrdinalIgnoreCase) ||
            CameoNetlistScriptHost.LooksLikeCameoNetlistScript(rawText))
        {
            var eval = CameoNetlistScriptHost.Evaluate(
                rawText,
                new CameoNetlistScriptOptions(
                    FileName: Path.GetFileName(inputPath),
                    LibraryResolver: CameoNetlistBridge.CreateLibraryResolver(lib)));
            if (!eval.Succeeded || eval.Document is null)
            {
                Console.Error.WriteLine("Cameo netlist script evaluation failed:");
                foreach (var d in eval.Diagnostics) Console.Error.WriteLine($"  [{d.Code}] {d.Message}");
                return 3;
            }
            flagshipSource = eval.Document;
            doc = CameoNetlistBridge.ToSchematicDocument(eval.Document, lib);
        }
        else if (inputPath.EndsWith(".spicenet", StringComparison.OrdinalIgnoreCase) ||
            trimmed.StartsWith("netlist ", StringComparison.OrdinalIgnoreCase) ||
            trimmed.StartsWith("//", StringComparison.Ordinal))
        {
            var parsed = CameoNetlistBridge.Parse(rawText, lib);
            if (!parsed.Succeeded || parsed.Document is null)
            {
                Console.Error.WriteLine("Flagship netlist parse failed:");
                foreach (var d in parsed.Diagnostics) Console.Error.WriteLine($"  [{d.Code}] {d.Message}");
                return 3;
            }
            flagshipSource = parsed.Document;
            doc = CameoNetlistBridge.ToSchematicDocument(parsed.Document, lib);
        }
        else if (trimmed.StartsWith("<svg", StringComparison.OrdinalIgnoreCase) || trimmed.StartsWith("<?xml", StringComparison.OrdinalIgnoreCase))
        {
            var parsed = CameoNetlistBridge.ExtractFromPolyglotSvg(rawText, lib);
            if (!parsed.Succeeded || parsed.Document is null)
            {
                Console.Error.WriteLine("Polyglot SVG netlist extraction failed:");
                foreach (var d in parsed.Diagnostics) Console.Error.WriteLine($"  [{d.Code}] {d.Message}");
                return 3;
            }
            flagshipSource = parsed.Document;
            doc = CameoNetlistBridge.ToSchematicDocument(parsed.Document, lib);
        }
        else if (trimmed.Contains("\"velosim.netlist.v1\"", StringComparison.Ordinal))
        {
            var parsed = CameoNetlistBridge.ImportVeloSimNetlistJson(rawText, lib);
            if (!parsed.Succeeded || parsed.Document is null)
            {
                Console.Error.WriteLine("VeloSim netlist ingestion failed:");
                foreach (var d in parsed.Diagnostics) Console.Error.WriteLine($"  [{d.Code}] {d.Message}");
                return 3;
            }
            flagshipSource = parsed.Document;
            doc = CameoNetlistBridge.ToSchematicDocument(parsed.Document, lib);
        }
        else
        {
            doc = SchematicCompiler.DeserializeJson(rawText);
        }

        var compiled = SchematicCompiler.CompileToIr(doc, library: lib);
        if (!compiled.Succeeded || compiled.Circuit is null)
        {
            Console.Error.WriteLine("ERC failed:");
            foreach (var d in compiled.Diagnostics) Console.Error.WriteLine($"  [{d.Code}] {d.Message}");
            return 3;
        }

        using var backend = new NativeCppBackend(enableAudits: true);
        var exportOpts = new SchematicExportOptions(dialect, analysis);
        var canonicalDeck = SchematicExporter.ExportNetlist(doc, new SchematicExportOptions(NetlistDialect.CanonicalSpice3f5, analysis), library: lib);
        var usesFullDeck = (compiled.Circuit.Models is { Count: > 0 }) ||
                           compiled.Circuit.Devices.Any(d => d.KindId is "spice.mosfet" or "spice.vdmos" or "spice.bjt" or "spice.jfet" or "spice.mesfet" or "spice.igbt" or "spice.scr" or "spice.triac" or "spice.switch" or "spice.cswitch" or "spice.core" or "spice.subckt" or "spice.osdi");
        var res = usesFullDeck
            ? await backend.RunSpiceDeckAsync(doc.Name, canonicalDeck, analysis)
            : await backend.RunAsync(new SimulationRequestIr(doc.Name, compiled.Circuit, analysis));
        var opRes = analysis == AnalysisKind.OperatingPoint
            ? res
            : (usesFullDeck
                ? await backend.RunSpiceDeckAsync(doc.Name + "_op", canonicalDeck, AnalysisKind.OperatingPoint)
                : await backend.RunAsync(new SimulationRequestIr(doc.Name + "_op", compiled.Circuit, AnalysisKind.OperatingPoint)));

        var overlay = opRes.Status == RunTerminalStatus.Succeeded
            ? SchematicCompiler.BuildOperatingPointOverlay(doc, opRes)
            : null;
        var flagshipOutDoc = flagshipSource ?? CameoNetlistBridge.FromSchematic(doc, lib);

        if (!string.IsNullOrWhiteSpace(svgOut))
        {
            await File.WriteAllTextAsync(svgOut, SchematicCompiler.ExportSvg(doc, overlay, lib));
        }
        if (!string.IsNullOrWhiteSpace(polyglotSvgOut))
        {
            await File.WriteAllTextAsync(polyglotSvgOut, CameoNetlistBridge.ExportPolyglotSvg(flagshipOutDoc, overlay, lib));
        }
        if (!string.IsNullOrWhiteSpace(spicenetOut))
        {
            await File.WriteAllTextAsync(spicenetOut, FlagshipNetlist.Format(flagshipOutDoc));
        }
        if (!string.IsNullOrWhiteSpace(velosimOut))
        {
            await File.WriteAllTextAsync(velosimOut, CameoNetlistBridge.ExportVeloSimNetlistJson(flagshipOutDoc, lib));
        }
        if (!string.IsNullOrWhiteSpace(circuitJsonOut))
        {
            await File.WriteAllTextAsync(circuitJsonOut, CameoNetlistBridge.ExportCircuitJson(flagshipOutDoc, lib));
        }
        if (!string.IsNullOrWhiteSpace(spiceOut))
        {
            await File.WriteAllTextAsync(spiceOut, SchematicExporter.ExportNetlist(doc, exportOpts, library: lib));
        }
        if (!string.IsNullOrWhiteSpace(bomOut))
        {
            await File.WriteAllTextAsync(bomOut, SchematicExporter.ExportBomCsv(doc, lib));
        }
        if (!string.IsNullOrWhiteSpace(cameoOut))
        {
            await File.WriteAllTextAsync(cameoOut, SchematicExporter.ExportCameoScript(doc, library: lib));
        }
        if (!string.IsNullOrWhiteSpace(bundleOut))
        {
            await File.WriteAllTextAsync(bundleOut, SchematicExporter.ExportBundleJson(doc, exportOpts, library: lib));
        }

        PrintManifestSummary(res);
        return res.Status == RunTerminalStatus.Succeeded ? 0 : 4;
    }

    private static NetlistDialect ParseDialect(string s) => s.ToLowerInvariant() switch
    {
        "ngspice" => NetlistDialect.Ngspice,
        "xyce" => NetlistDialect.Xyce,
        "ltspice" => NetlistDialect.Ltspice,
        "spectre" => NetlistDialect.Spectre,
        _ => NetlistDialect.CanonicalSpice3f5
    };

    private static async Task<int> RunCampaignAsync(string[] args)
    {
        using var backend = new NativeCppBackend(enableAudits: true);
        double[] rValues = [1_000.0, 2_000.0, 4_000.0, 9_000.0];
        var results = await CampaignRunner.RunParallelMapAsync(
            rValues,
            (r2, idx) =>
            {
                var c = new CircuitBuilder($"divider_corner_{idx}")
                    .AddVoltageSource("V1", "in", "0", SiUnits.Volts(10.0))
                    .AddResistor("R1", "in", "out", SiUnits.KiloOhms(1.0))
                    .AddResistor("R2", "out", "0", r2)
                    .Build();
                return new SimulationRequestIr($"corner_{idx}", c, AnalysisKind.OperatingPoint);
            },
            backend,
            maxDegreeOfParallelism: 4);

        var summary = results.Select((r, i) => new
        {
            case_id = r.CaseId,
            r2_ohms = rValues[i],
            status = r.Status.ToString(),
            v_out = r.RealData?.SignalValues.TryGetValue("v(out)", out var vals) == true ? vals[0] : double.NaN
        });
        Console.WriteLine(JsonSerializer.Serialize(new { campaign = "rc-sweep", runs = summary }, JsonOpts));
        return results.All(r => r.Status == RunTerminalStatus.Succeeded) ? 0 : 4;
    }

    private static void PrintManifestSummary(ResultManifestIr res)
    {
        var payload = new
        {
            case_id = res.CaseId,
            backend = res.BackendId,
            status = res.Status.ToString(),
            error_code = res.ErrorCode,
            error_message = res.ErrorMessage,
            signals = res.Signals.Select(s => s.Id).ToArray(),
            samples = res.RealData?.AxisValues.Count ?? res.ComplexData?.AxisValues.Count ?? 0
        };
        Console.WriteLine(JsonSerializer.Serialize(payload, JsonOpts));
    }

    private static AnalysisKind ParseAnalysisKind(string s) => s.ToLowerInvariant() switch
    {
        "op" => AnalysisKind.OperatingPoint,
        "dc" => AnalysisKind.DcSweep,
        "ac" => AnalysisKind.Ac,
        "tran" => AnalysisKind.Transient,
        "noise" => AnalysisKind.Noise,
        "hb" => AnalysisKind.HarmonicBalance,
        "pss" => AnalysisKind.PeriodicSteadyState,
        "sp" => AnalysisKind.SParameters,
        _ => throw new ArgumentException($"Unsupported analysis '{s}'.")
    };

    private static double ParseDouble(string s) =>
        double.Parse(s, NumberStyles.Float, CultureInfo.InvariantCulture);
}
