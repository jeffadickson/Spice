using System.Globalization;
using System.Text;
using Spice.Ir;

namespace Spice.Sdk;

/// <summary>
/// Automated SPICE .MEAS-grade edge, transient timing, and settling metrics for a waveform signal.
/// </summary>
public sealed record WaveformTimingMetrics(
    string DatasetId,
    string Expression,
    double LowLevel,
    double HighLevel,
    double? RiseTime10To90S,
    double? FallTime90To10S,
    double? SlewRateRiseVPerS,
    double? SlewRateFallVPerS,
    double OvershootPercent,
    double UndershootPercent,
    double? SettlingTimeS,
    double SettlingBandPercent,
    double? PeriodS,
    double? FrequencyHz,
    double? PulseWidthS,
    double? DutyCyclePercent,
    string? ReferenceExpression,
    double? PropagationDelayS);

/// <summary>
/// SIMD-verified comparison between a pinned Golden Reference waveform and a current simulation run,
/// including tolerance masks and point-wise difference series.
/// </summary>
public sealed record WaveformDiffResult(
    string ReferenceDatasetId,
    string CurrentDatasetId,
    string Expression,
    double AbsTolerance,
    double RelTolerance,
    bool Passed,
    double MaxAbsError,
    double MaxRelError,
    double RmsError,
    int FailingPointCount,
    double[] Axis,
    double[] ReferenceValues,
    double[] CurrentValues,
    double[] DeltaValues,
    double[] UpperMask,
    double[] LowerMask);

/// <summary>
/// Serializable waveform viewer workspace layout (.spicewave.json) preserving panes, active traces,
/// math expressions, cursors, zoom viewport, and Phase 1-4 display modes.
/// </summary>
public sealed record WaveformWorkspaceSession(
    string SchemaVersion,
    string Name,
    string[] ActiveSignals,
    string[] MathExpressions,
    string[][] ExtraPanes,
    double? ViewMinX,
    double? ViewMaxX,
    double? CursorAX,
    double? CursorBX,
    bool DbMode,
    bool LogX,
    bool ShowPhase,
    bool SmithMode,
    bool FftMode,
    bool EyeMode,
    bool DigitalMode,
    bool GpuEnabled,
    bool PersistenceMode);

public static partial class WaveformSessionEngine
{
    /// <summary>
    /// Computes automated SPICE timing telemetry (10%-90% rise/fall, slew rates, overshoot/undershoot,
    /// settling time to <paramref name="settlingBandPercent"/>, period/frequency/pulse width/duty cycle,
    /// and optional 50%-50% propagation delay against <paramref name="referenceExpression"/>).
    /// </summary>
    public static WaveformTimingMetrics ComputeTimingMetrics(
        WaveformDataset dataset,
        string expression,
        string? referenceExpression = null,
        double settlingBandPercent = 2.0)
    {
        ArgumentNullException.ThrowIfNull(dataset);
        if (string.IsNullOrWhiteSpace(expression))
            throw new ArgumentException("Expression must not be empty.", nameof(expression));

        string expr = expression.Trim();
        double[] x = dataset.Axis;
        double[] y = EvaluateExpression(dataset, expr);
        int n = Math.Min(x.Length, y.Length);
        if (n < 2)
        {
            return new WaveformTimingMetrics(
                dataset.DatasetId, expr, double.NaN, double.NaN,
                null, null, null, null, 0.0, 0.0, null, settlingBandPercent,
                null, null, null, null, referenceExpression, null);
        }

        var (minVal, maxVal) = SimdWaveformOps.MinMax(y.AsSpan(0, n));
        double totalSpan = maxVal - minVal;

        // Estimate steady low and high levels robustly using sorted 5th/95th percentiles for oscillating
        // waveforms or initial/final plateau for step responses.
        var sorted = new double[n];
        Array.Copy(y, sorted, n);
        Array.Sort(sorted);
        double p05 = sorted[(int)Math.Clamp(Math.Floor(0.05 * (n - 1)), 0, n - 1)];
        double p95 = sorted[(int)Math.Clamp(Math.Ceiling(0.95 * (n - 1)), 0, n - 1)];

        double vStart = y[0];
        double vEnd = y[n - 1];
        double lowLevel = Math.Min(p05, Math.Min(vStart, vEnd));
        double highLevel = Math.Max(p95, Math.Max(vStart, vEnd));

        // If signal settles monotonically to a clear step plateau (e.g. damped RLC step with overshoot),
        // refine steady high/low rail from the tail 10% mean vs initial value.
        int tailStart = Math.Max(1, (int)(n * 0.9));
        double tailMean = SimdWaveformOps.Mean(y.AsSpan(tailStart, n - tailStart));
        double tailSpread = SimdWaveformOps.PeakToPeak(y.AsSpan(tailStart, n - tailStart));
        bool hasSteadyTail = totalSpan > 1e-12 && tailSpread < 0.08 * totalSpan && Math.Abs(tailMean - vStart) > 0.25 * totalSpan;
        if (hasSteadyTail)
        {
            lowLevel = Math.Min(vStart, tailMean);
            highLevel = Math.Max(vStart, tailMean);
        }

        double railSpan = highLevel - lowLevel;
        double overshootPct = 0.0;
        double undershootPct = 0.0;
        if (railSpan > 1e-12)
        {
            overshootPct = Math.Max(0.0, (maxVal - highLevel) / railSpan * 100.0);
            undershootPct = Math.Max(0.0, (lowLevel - minVal) / railSpan * 100.0);
        }

        double v10 = lowLevel + 0.10 * railSpan;
        double v50 = lowLevel + 0.50 * railSpan;
        double v90 = lowLevel + 0.90 * railSpan;

        double? riseTime = null;
        double? fallTime = null;
        double? slewRise = null;
        double? slewFall = null;

        if (railSpan > 1e-12)
        {
            double? t10Rise = FindCrossing(x, y, n, v10, rising: true, afterX: x[0]);
            if (t10Rise.HasValue)
            {
                double? t90Rise = FindCrossing(x, y, n, v90, rising: true, afterX: t10Rise.Value);
                if (t90Rise.HasValue && t90Rise.Value > t10Rise.Value)
                {
                    riseTime = t90Rise.Value - t10Rise.Value;
                    slewRise = (v90 - v10) / riseTime.Value;
                }
            }

            double? t90Fall = FindCrossing(x, y, n, v90, rising: false, afterX: x[0]);
            if (t90Fall.HasValue)
            {
                double? t10Fall = FindCrossing(x, y, n, v10, rising: false, afterX: t90Fall.Value);
                if (t10Fall.HasValue && t10Fall.Value > t90Fall.Value)
                {
                    fallTime = t10Fall.Value - t90Fall.Value;
                    slewFall = (v90 - v10) / fallTime.Value;
                }
            }
        }

        // Settling time: last time the signal exits +/- settlingBandPercent% of railSpan around tailMean.
        double? settlingTime = null;
        if (railSpan > 1e-12 && settlingBandPercent > 0.0)
        {
            double band = (settlingBandPercent / 100.0) * railSpan;
            if (Math.Abs(y[n - 1] - tailMean) <= band)
            {
                int lastOutside = -1;
                for (int i = n - 1; i >= 0; --i)
                {
                    if (Math.Abs(y[i] - tailMean) > band)
                    {
                        lastOutside = i;
                        break;
                    }
                }
                if (lastOutside >= 0 && lastOutside + 1 < n)
                {
                    settlingTime = x[lastOutside + 1] - x[0];
                }
                else if (lastOutside < 0)
                {
                    settlingTime = 0.0;
                }
            }
        }

        // Period, frequency, pulse width, and duty cycle from 50% crossings.
        var riseCrossings = FindAllCrossings(x, y, n, v50, rising: true);
        var fallCrossings = FindAllCrossings(x, y, n, v50, rising: false);

        double? period = null;
        double? freq = null;
        if (riseCrossings.Count >= 2)
        {
            double sumP = 0.0;
            for (int i = 1; i < riseCrossings.Count; ++i) sumP += riseCrossings[i] - riseCrossings[i - 1];
            period = sumP / (riseCrossings.Count - 1);
            if (period.Value > 1e-30) freq = 1.0 / period.Value;
        }
        else if (fallCrossings.Count >= 2)
        {
            double sumP = 0.0;
            for (int i = 1; i < fallCrossings.Count; ++i) sumP += fallCrossings[i] - fallCrossings[i - 1];
            period = sumP / (fallCrossings.Count - 1);
            if (period.Value > 1e-30) freq = 1.0 / period.Value;
        }

        double? pulseWidth = null;
        double? dutyPct = null;
        if (riseCrossings.Count >= 1 && fallCrossings.Count >= 1)
        {
            double tR = riseCrossings[0];
            foreach (double tF in fallCrossings)
            {
                if (tF > tR)
                {
                    pulseWidth = tF - tR;
                    break;
                }
            }
            if (pulseWidth.HasValue && period.HasValue && period.Value > 1e-30)
            {
                dutyPct = Math.Clamp((pulseWidth.Value / period.Value) * 100.0, 0.0, 100.0);
            }
        }

        // Optional 50%-50% propagation delay against referenceExpression.
        double? propDelay = null;
        if (!string.IsNullOrWhiteSpace(referenceExpression))
        {
            double[] refY = EvaluateExpression(dataset, referenceExpression.Trim());
            int rn = Math.Min(x.Length, refY.Length);
            if (rn >= 2)
            {
                var (rMin, rMax) = SimdWaveformOps.MinMax(refY.AsSpan(0, rn));
                double rMid = 0.5 * (rMin + rMax);
                double? tRef = FindCrossing(x, refY, rn, rMid, rising: true, afterX: x[0])
                    ?? FindCrossing(x, refY, rn, rMid, rising: false, afterX: x[0]);
                double? tOut = riseCrossings.Count > 0 ? riseCrossings[0]
                    : (fallCrossings.Count > 0 ? fallCrossings[0] : null);
                if (tRef.HasValue && tOut.HasValue)
                {
                    propDelay = tOut.Value - tRef.Value;
                }
            }
        }

        return new WaveformTimingMetrics(
            dataset.DatasetId,
            expr,
            lowLevel,
            highLevel,
            riseTime,
            fallTime,
            slewRise,
            slewFall,
            overshootPct,
            undershootPct,
            settlingTime,
            settlingBandPercent,
            period,
            freq,
            pulseWidth,
            dutyPct,
            string.IsNullOrWhiteSpace(referenceExpression) ? null : referenceExpression.Trim(),
            propDelay);
    }

    /// <summary>
    /// Compares <paramref name="currentDataset"/> against a pinned <paramref name="referenceDataset"/>
    /// over their overlapping X domain using SIMD <see cref="SimdWaveformOps.CompareRealSeries"/> and
    /// <see cref="SimdWaveformOps.Rms"/>, producing difference traces and pass/fail tolerance masks.
    /// </summary>
    public static WaveformDiffResult CompareDatasets(
        WaveformDataset referenceDataset,
        WaveformDataset currentDataset,
        string expression,
        double absTolerance = 1e-3,
        double relTolerance = 1e-2,
        int maxPoints = 1024)
    {
        ArgumentNullException.ThrowIfNull(referenceDataset);
        ArgumentNullException.ThrowIfNull(currentDataset);
        if (string.IsNullOrWhiteSpace(expression))
            throw new ArgumentException("Expression must not be empty.", nameof(expression));

        string expr = expression.Trim();
        double[] rx = referenceDataset.Axis;
        double[] ry = EvaluateExpression(referenceDataset, expr);
        double[] cx = currentDataset.Axis;
        double[] cy = EvaluateExpression(currentDataset, expr);

        int rn = Math.Min(rx.Length, ry.Length);
        int cn = Math.Min(cx.Length, cy.Length);
        if (rn < 2 || cn < 2)
            throw new InvalidOperationException("Both reference and current datasets require at least 2 samples.");

        double xMin = Math.Max(rx[0], cx[0]);
        double xMax = Math.Min(rx[rn - 1], cx[cn - 1]);
        if (!(xMax > xMin))
        {
            xMin = rx[0];
            xMax = rx[rn - 1];
        }

        int m = Math.Clamp(Math.Min(Math.Max(rn, cn), maxPoints), 16, 4096);
        var axis = new double[m];
        var refAligned = new double[m];
        var curAligned = new double[m];
        var delta = new double[m];
        var upper = new double[m];
        var lower = new double[m];

        int rc = 0, cc = 0;
        for (int i = 0; i < m; ++i)
        {
            double x = xMin + (xMax - xMin) * i / (m - 1);
            axis[i] = x;
            while (rc + 1 < rn - 1 && rx[rc + 1] < x) rc++;
            while (cc + 1 < cn - 1 && cx[cc + 1] < x) cc++;
            double rv = InterpolateAtCursor(rx, ry, rn, rc, x);
            double cv = InterpolateAtCursor(cx, cy, cn, cc, x);
            refAligned[i] = rv;
            curAligned[i] = cv;
            delta[i] = cv - rv;
            double tol = absTolerance + relTolerance * Math.Abs(rv);
            upper[i] = rv + tol;
            lower[i] = rv - tol;
        }

        var (maxAbs, maxRel, passed) = SimdWaveformOps.CompareRealSeries(refAligned, curAligned, absTolerance, relTolerance);
        double rmsErr = SimdWaveformOps.Rms(delta);
        int failCount = 0;
        for (int i = 0; i < m; ++i)
        {
            double tol = absTolerance + relTolerance * Math.Abs(refAligned[i]);
            if (Math.Abs(delta[i]) > tol) failCount++;
        }

        return new WaveformDiffResult(
            referenceDataset.DatasetId,
            currentDataset.DatasetId,
            expr,
            absTolerance,
            relTolerance,
            passed,
            maxAbs,
            maxRel,
            rmsErr,
            failCount,
            axis,
            refAligned,
            curAligned,
            delta,
            upper,
            lower);
    }

    /// <summary>
    /// Imports a CSV waveform text (first column = axis, remaining columns = signals) into a <see cref="WaveformDataset"/>.
    /// </summary>
    public static WaveformDataset ImportCsv(string csvText, string caseId = "imported_csv", string axisUnit = "s")
    {
        if (string.IsNullOrWhiteSpace(csvText))
            throw new FormatException("CSV content is empty.");

        var lines = csvText.Split(['\r', '\n'], StringSplitOptions.RemoveEmptyEntries);
        if (lines.Length < 2)
            throw new FormatException("CSV must contain a header row and at least one data row.");

        var headers = lines[0].Split(',').Select(h => h.Trim().Trim('"')).ToArray();
        if (headers.Length < 2)
            throw new FormatException("CSV must have at least 2 columns (axis + 1 signal).");

        string axisName = string.IsNullOrWhiteSpace(headers[0]) ? "time" : headers[0];
        var sigNames = headers[1..].Select((h, i) => string.IsNullOrWhiteSpace(h) ? $"sig_{i}" : h).ToArray();
        var axisList = new List<double>(lines.Length - 1);
        var cols = sigNames.Select(_ => new List<double>(lines.Length - 1)).ToArray();

        for (int r = 1; r < lines.Length; ++r)
        {
            var parts = lines[r].Split(',');
            if (parts.Length < 2) continue;
            if (!double.TryParse(parts[0].Trim(), NumberStyles.Float, CultureInfo.InvariantCulture, out double xv))
                continue;
            axisList.Add(xv);
            for (int c = 0; c < sigNames.Length; ++c)
            {
                double yv = (c + 1 < parts.Length &&
                    double.TryParse(parts[c + 1].Trim(), NumberStyles.Float, CultureInfo.InvariantCulture, out double parsed))
                    ? parsed : double.NaN;
                cols[c].Add(yv);
            }
        }

        if (axisList.Count == 0)
            throw new FormatException("CSV contained no numeric data rows.");

        var series = new Dictionary<string, IReadOnlyList<double>>(StringComparer.OrdinalIgnoreCase);
        var descriptors = new List<SignalDescriptor>();
        for (int c = 0; c < sigNames.Length; ++c)
        {
            series[sigNames[c]] = cols[c].ToArray();
            descriptors.Add(new SignalDescriptor(sigNames[c], "signal", "", false));
        }

        var manifest = new ResultManifestIr(
            caseId, "import_csv", RunTerminalStatus.Succeeded, true, descriptors,
            RealData: new RealSeriesIr(axisName, axisUnit, axisList.ToArray(), series));
        return WaveformDataset.FromManifest(manifest);
    }

    /// <summary>
    /// Imports an IEEE 1364 VCD waveform text (supporting both 64-bit <c>real</c> variables and
    /// 1-bit/multi-bit digital vectors) into a <see cref="WaveformDataset"/>.
    /// </summary>
    public static WaveformDataset ImportVcd(string vcdText, string caseId = "imported_vcd")
    {
        if (string.IsNullOrWhiteSpace(vcdText))
            throw new FormatException("VCD content is empty.");

        double timeScaleS = 1e-9;
        var scopeStack = new Stack<string>();
        var idToName = new Dictionary<string, string>(StringComparer.Ordinal);
        var idToIsReal = new Dictionary<string, bool>(StringComparer.Ordinal);

        var tokens = new List<string>();
        using (var sr = new StringReader(vcdText))
        {
            string? line;
            bool inDefs = true;
            while ((line = sr.ReadLine()) is not null)
            {
                string trimmed = line.Trim();
                if (trimmed.Length == 0) continue;
                if (inDefs)
                {
                    foreach (var t in trimmed.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries))
                    {
                        tokens.Add(t);
                    }
                    if (trimmed.Contains("$enddefinitions", StringComparison.Ordinal))
                    {
                        inDefs = false;
                        break;
                    }
                }
            }

            // Parse header definitions.
            for (int i = 0; i < tokens.Count; ++i)
            {
                string tok = tokens[i];
                if (tok == "$timescale" && i + 1 < tokens.Count)
                {
                    var tsParts = new StringBuilder();
                    int j = i + 1;
                    while (j < tokens.Count && tokens[j] != "$end") { tsParts.Append(tokens[j]); j++; }
                    timeScaleS = ParseVcdTimescale(tsParts.ToString());
                    i = j;
                }
                else if (tok == "$scope" && i + 2 < tokens.Count)
                {
                    scopeStack.Push(tokens[i + 2]);
                    i += 2;
                }
                else if (tok == "$upscope")
                {
                    if (scopeStack.Count > 0) scopeStack.Pop();
                }
                else if (tok == "$var" && i + 4 < tokens.Count)
                {
                    string vType = tokens[i + 1];
                    string idCode = tokens[i + 3];
                    string varName = tokens[i + 4];
                    string fullName = scopeStack.Count > 0
                        ? string.Join('.', scopeStack.Reverse()) + "." + varName
                        : varName;
                    idToName[idCode] = fullName;
                    idToIsReal[idCode] = vType.Equals("real", StringComparison.OrdinalIgnoreCase);
                    while (i < tokens.Count && tokens[i] != "$end") i++;
                }
            }

            if (idToName.Count == 0)
                throw new FormatException("VCD contains no $var declarations.");

            var currentValues = new Dictionary<string, double>(StringComparer.Ordinal);
            foreach (var id in idToName.Keys) currentValues[id] = 0.0;

            var times = new List<double>();
            var snapshots = new List<Dictionary<string, double>>();
            double curTime = 0.0;
            bool hasTimestamp = false;

            while ((line = sr.ReadLine()) is not null)
            {
                string t = line.Trim();
                if (t.Length == 0 || t.StartsWith("$", StringComparison.Ordinal)) continue;
                if (t[0] == '#')
                {
                    if (hasTimestamp)
                    {
                        times.Add(curTime);
                        snapshots.Add(new Dictionary<string, double>(currentValues, StringComparer.Ordinal));
                    }
                    if (ulong.TryParse(t.AsSpan(1), NumberStyles.Integer, CultureInfo.InvariantCulture, out ulong tick))
                    {
                        curTime = tick * timeScaleS;
                        hasTimestamp = true;
                    }
                }
                else if ((t[0] == 'r' || t[0] == 'R') && t.Length > 2)
                {
                    var parts = t[1..].Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
                    if (parts.Length >= 2 &&
                        idToName.ContainsKey(parts[1]) &&
                        double.TryParse(parts[0], NumberStyles.Float, CultureInfo.InvariantCulture, out double rv))
                    {
                        currentValues[parts[1]] = rv;
                    }
                }
                else if ((t[0] == 'b' || t[0] == 'B') && t.Length > 2)
                {
                    var parts = t[1..].Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
                    if (parts.Length >= 2 && idToName.ContainsKey(parts[1]))
                    {
                        currentValues[parts[1]] = ParseVcdBits(parts[0]);
                    }
                }
                else if (t[0] is '0' or '1' or 'x' or 'X' or 'z' or 'Z')
                {
                    string id = t[1..].Trim();
                    if (idToName.ContainsKey(id))
                    {
                        currentValues[id] = t[0] switch { '1' => 1.0, '0' => 0.0, _ => 0.5 };
                    }
                }
            }
            if (hasTimestamp)
            {
                times.Add(curTime);
                snapshots.Add(new Dictionary<string, double>(currentValues, StringComparer.Ordinal));
            }

            if (times.Count == 0)
                throw new FormatException("VCD contained no timestamped value changes.");

            var series = new Dictionary<string, IReadOnlyList<double>>(StringComparer.OrdinalIgnoreCase);
            var descriptors = new List<SignalDescriptor>();
            foreach (var (id, name) in idToName)
            {
                var arr = new double[times.Count];
                for (int i = 0; i < times.Count; ++i) arr[i] = snapshots[i][id];
                series[name] = arr;
                descriptors.Add(new SignalDescriptor(name, idToIsReal[id] ? "real" : "digital", "", false));
            }

            var manifest = new ResultManifestIr(
                caseId, "import_vcd", RunTerminalStatus.Succeeded, true, descriptors,
                RealData: new RealSeriesIr("time", "s", times.ToArray(), series));
            return WaveformDataset.FromManifest(manifest);
        }
    }

    /// <summary>
    /// Imports a SPICE3f5 / ngspice ASCII <c>.raw</c> file (real or complex) into a <see cref="WaveformDataset"/>.
    /// </summary>
    public static WaveformDataset ImportSpiceRawAscii(string rawText, string caseId = "imported_raw")
    {
        if (string.IsNullOrWhiteSpace(rawText))
            throw new FormatException("RAW content is empty.");

        var lines = rawText.Split(['\r', '\n'], StringSplitOptions.RemoveEmptyEntries);
        bool isComplex = false;
        int numVars = 0;
        int numPoints = 0;
        var varNames = new List<string>();
        var varTypes = new List<string>();
        int valuesStart = -1;
        bool inVars = false;

        for (int i = 0; i < lines.Length; ++i)
        {
            string l = lines[i].Trim();
            if (l.StartsWith("Flags:", StringComparison.OrdinalIgnoreCase))
            {
                isComplex = l.Contains("complex", StringComparison.OrdinalIgnoreCase);
            }
            else if (l.StartsWith("No. Variables:", StringComparison.OrdinalIgnoreCase))
            {
                int.TryParse(l["No. Variables:".Length..].Trim(), out numVars);
            }
            else if (l.StartsWith("No. Points:", StringComparison.OrdinalIgnoreCase))
            {
                int.TryParse(l["No. Points:".Length..].Trim(), out numPoints);
            }
            else if (l.StartsWith("Variables:", StringComparison.OrdinalIgnoreCase))
            {
                inVars = true;
            }
            else if (l.StartsWith("Values:", StringComparison.OrdinalIgnoreCase))
            {
                inVars = false;
                valuesStart = i + 1;
                break;
            }
            else if (inVars)
            {
                var parts = l.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
                if (parts.Length >= 3)
                {
                    varNames.Add(parts[1]);
                    varTypes.Add(parts[2]);
                }
            }
        }

        if (valuesStart < 0 || varNames.Count < 2)
            throw new FormatException("RAW file is missing Variables/Values ASCII sections.");

        int effVars = numVars > 0 ? Math.Min(numVars, varNames.Count) : varNames.Count;
        string axisName = varNames[0];
        string axisUnit = axisName.Contains("freq", StringComparison.OrdinalIgnoreCase) ? "Hz" : "s";

        var axis = new List<double>(Math.Max(16, numPoints));
        if (!isComplex)
        {
            var cols = Enumerable.Range(0, effVars - 1).Select(_ => new List<double>()).ToArray();
            int curVar = 0;
            for (int i = valuesStart; i < lines.Length; ++i)
            {
                var parts = lines[i].Trim().Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
                if (parts.Length == 0) continue;
                string valTok = (curVar == 0 && parts.Length >= 2) ? parts[1] : parts[0];
                if (!double.TryParse(valTok, NumberStyles.Float, CultureInfo.InvariantCulture, out double v))
                    continue;
                if (curVar == 0) axis.Add(v);
                else cols[curVar - 1].Add(v);
                curVar = (curVar + 1) % effVars;
            }

            var series = new Dictionary<string, IReadOnlyList<double>>(StringComparer.OrdinalIgnoreCase);
            var descriptors = new List<SignalDescriptor>();
            for (int c = 0; c < effVars - 1; ++c)
            {
                series[varNames[c + 1]] = cols[c].ToArray();
                descriptors.Add(new SignalDescriptor(varNames[c + 1], varTypes[c + 1], "", false));
            }
            var manifest = new ResultManifestIr(
                caseId, "import_raw", RunTerminalStatus.Succeeded, true, descriptors,
                RealData: new RealSeriesIr(axisName, axisUnit, axis.ToArray(), series));
            return WaveformDataset.FromManifest(manifest);
        }
        else
        {
            var cols = Enumerable.Range(0, effVars - 1).Select(_ => new List<ComplexSample>()).ToArray();
            int curVar = 0;
            for (int i = valuesStart; i < lines.Length; ++i)
            {
                var parts = lines[i].Trim().Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
                if (parts.Length == 0) continue;
                string valTok = (curVar == 0 && parts.Length >= 2) ? parts[1] : parts[0];
                var ri = valTok.Split(',');
                if (!double.TryParse(ri[0], NumberStyles.Float, CultureInfo.InvariantCulture, out double re))
                    continue;
                double im = (ri.Length >= 2 && double.TryParse(ri[1], NumberStyles.Float, CultureInfo.InvariantCulture, out double parsedIm))
                    ? parsedIm : 0.0;
                if (curVar == 0) axis.Add(re);
                else cols[curVar - 1].Add(new ComplexSample(re, im));
                curVar = (curVar + 1) % effVars;
            }

            var series = new Dictionary<string, IReadOnlyList<ComplexSample>>(StringComparer.OrdinalIgnoreCase);
            var descriptors = new List<SignalDescriptor>();
            for (int c = 0; c < effVars - 1; ++c)
            {
                series[varNames[c + 1]] = cols[c].ToArray();
                descriptors.Add(new SignalDescriptor(varNames[c + 1], varTypes[c + 1], "", true));
            }
            var manifest = new ResultManifestIr(
                caseId, "import_raw", RunTerminalStatus.Succeeded, true, descriptors,
                ComplexData: new ComplexSeriesIr(axisName, axisUnit, axis.ToArray(), series));
            return WaveformDataset.FromManifest(manifest);
        }
    }

    private static double? FindCrossing(double[] x, double[] y, int n, double level, bool rising, double afterX)
    {
        for (int i = 1; i < n; ++i)
        {
            if (x[i] < afterX) continue;
            double d0 = y[i - 1] - level;
            double d1 = y[i] - level;
            bool hit = rising ? (d0 <= 0.0 && d1 > 0.0) : (d0 >= 0.0 && d1 < 0.0);
            if (hit)
            {
                double frac = Math.Abs(d1 - d0) > 1e-30 ? (-d0 / (d1 - d0)) : 0.5;
                double tc = x[i - 1] + frac * (x[i] - x[i - 1]);
                if (tc >= afterX) return tc;
            }
        }
        return null;
    }

    private static List<double> FindAllCrossings(double[] x, double[] y, int n, double level, bool rising)
    {
        var list = new List<double>();
        for (int i = 1; i < n; ++i)
        {
            double d0 = y[i - 1] - level;
            double d1 = y[i] - level;
            bool hit = rising ? (d0 <= 0.0 && d1 > 0.0) : (d0 >= 0.0 && d1 < 0.0);
            if (hit)
            {
                double frac = Math.Abs(d1 - d0) > 1e-30 ? (-d0 / (d1 - d0)) : 0.5;
                list.Add(x[i - 1] + frac * (x[i] - x[i - 1]));
            }
        }
        return list;
    }

    private static double ParseVcdTimescale(string s)
    {
        string clean = s.Trim().ToLowerInvariant();
        double mult = 1.0;
        if (clean.EndsWith("fs", StringComparison.Ordinal)) { mult = 1e-15; clean = clean[..^2]; }
        else if (clean.EndsWith("ps", StringComparison.Ordinal)) { mult = 1e-12; clean = clean[..^2]; }
        else if (clean.EndsWith("ns", StringComparison.Ordinal)) { mult = 1e-9; clean = clean[..^2]; }
        else if (clean.EndsWith("us", StringComparison.Ordinal)) { mult = 1e-6; clean = clean[..^2]; }
        else if (clean.EndsWith("ms", StringComparison.Ordinal)) { mult = 1e-3; clean = clean[..^2]; }
        else if (clean.EndsWith("s", StringComparison.Ordinal)) { mult = 1.0; clean = clean[..^1]; }
        return double.TryParse(clean, NumberStyles.Float, CultureInfo.InvariantCulture, out double num) ? num * mult : mult;
    }

    private static double ParseVcdBits(string bits)
    {
        double acc = 0.0;
        foreach (char c in bits)
        {
            acc *= 2.0;
            if (c == '1') acc += 1.0;
        }
        return acc;
    }
}
