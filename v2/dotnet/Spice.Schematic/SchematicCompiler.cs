using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using Spice.Ir;

namespace Spice.Schematic;

public enum ErcSeverity
{
    Warning,
    Error
}

public sealed record ErcDiagnostic(
    ErcSeverity Severity,
    string Code,
    string Message,
    string? SheetId = null,
    string? SubjectId = null,
    double? X = null,
    double? Y = null);

public sealed record SchematicCompileResult(
    bool Succeeded,
    CircuitIr? Circuit,
    IReadOnlyList<ErcDiagnostic> Diagnostics);

/// <summary>
/// Optional DC operating-point overlay, live voltage wire coloring, power dissipation,
/// SOA overstress state, and snap-grid settings rendered directly onto exported schematic SVGs.
/// </summary>
public sealed record OperatingPointOverlay(
    IReadOnlyDictionary<string, double> NodeVoltages,
    IReadOnlyDictionary<string, double> BranchCurrents,
    double GridSize = 20.0,
    bool ShowGrid = true,
    bool ShowOperatingPoint = true,
    bool ColorWiresByVoltage = true,
    IReadOnlyDictionary<string, double>? ComponentPowersW = null,
    IReadOnlySet<string>? OverstressedComponents = null);

/// <summary>
/// Electrical Rules Check (ERC), deterministic Canonical IR emission, versioned JSON
/// persistence (with SHA-256 integrity &amp; 2.0-&gt;2.1 migration), custom library component
/// resolution, SPICE export, and vector SVG export for Spice.Schematic
/// (ARCH-SCHEM-001 .. ARCH-SCHEM-005).
/// </summary>
public static class SchematicCompiler
{
    public const string CurrentFormatId = "spice.schematic.v2";
    public const string CurrentSchemaVersion = "2.1";

    /// <summary>
    /// Maps a node voltage to a perceptually smooth, polarity-aware hex color string
    /// (cool slate near 0V, gold->emerald->cyan->azure for positive, orange->crimson->violet for negative).
    /// </summary>
    public static string VoltageToColorHex(double voltage, double? maxAbsV = null, bool logScale = true)
    {
        if (!double.IsFinite(voltage) || Math.Abs(voltage) < 1e-3)
        {
            return "#64748b";
        }

        double av = Math.Abs(voltage);
        double t = logScale
            ? Math.Clamp((Math.Log10(av) + 3.0) / 6.0, 0.0, 1.0) // 1 mV .. 1 kV
            : Math.Clamp(av / Math.Max(1e-3, maxAbsV ?? 12.0), 0.0, 1.0);

        (int R, int G, int B) rgb;
        if (voltage > 0.0)
        {
            // Positive ramp: #facc15 (gold) -> #22c55e (emerald) -> #06b6d4 (cyan) -> #3b82f6 (azure)
            rgb = t < 0.35
                ? LerpRgb((250, 204, 21), (34, 197, 94), t / 0.35)
                : (t < 0.72
                    ? LerpRgb((34, 197, 94), (6, 182, 212), (t - 0.35) / 0.37)
                    : LerpRgb((6, 182, 212), (59, 130, 246), (t - 0.72) / 0.28));
        }
        else
        {
            // Negative ramp: #fb923c (coral) -> #ef4444 (crimson) -> #c084fc (violet)
            rgb = t < 0.5
                ? LerpRgb((251, 146, 60), (239, 68, 68), t / 0.5)
                : LerpRgb((239, 68, 68), (192, 132, 252), (t - 0.5) / 0.5);
        }

        return $"#{rgb.R:x2}{rgb.G:x2}{rgb.B:x2}";
    }

    /// <summary>
    /// Returns matching (fill, stroke, text) hex colors for a schematic voltage pill badge.
    /// </summary>
    public static (string Fill, string Stroke, string Text) VoltageToPillStyle(double voltage)
    {
        if (!double.IsFinite(voltage) || Math.Abs(voltage) < 1e-3)
        {
            return ("#1e293b", "#64748b", "#cbd5e1");
        }
        return voltage > 0.0
            ? ("#064e3b", VoltageToColorHex(voltage), "#dcfce7")
            : ("#450a0a", VoltageToColorHex(voltage), "#fecaca");
    }

    private static (int R, int G, int B) LerpRgb((int R, int G, int B) a, (int R, int G, int B) b, double u)
    {
        double f = Math.Clamp(u, 0.0, 1.0);
        return (
            (int)Math.Round(a.R + (b.R - a.R) * f),
            (int)Math.Round(a.G + (b.G - a.G) * f),
            (int)Math.Round(a.B + (b.B - a.B) * f));
    }

    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        WriteIndented = true,
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        PropertyNameCaseInsensitive = true,
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
        Converters = { new JsonStringEnumConverter(JsonNamingPolicy.CamelCase) }
    };

    public static IReadOnlyList<ErcDiagnostic> RunErc(
        SchematicDocument document,
        DeviceRegistry? registry = null,
        ComponentLibraryStore? library = null)
    {
        var reg = registry ?? DeviceRegistry.Default;
        var diagnostics = new List<ErcDiagnostic>();

        if (string.IsNullOrWhiteSpace(document.SchemaVersion))
        {
            diagnostics.Add(new ErcDiagnostic(ErcSeverity.Error, "missing_schema_version", "Schematic SchemaVersion is required."));
        }
        else if (document.SchemaVersion is not ("2.0" or "2.1"))
        {
            diagnostics.Add(new ErcDiagnostic(
                ErcSeverity.Error,
                "unsupported_schema_version",
                $"Unsupported schematic SchemaVersion '{document.SchemaVersion}'. Supported versions: 2.0, 2.1."));
        }

        ValidateSheet(document, document.RootSheet, reg, library, diagnostics, requireGround: true);
        if (document.SubSheets is not null)
        {
            foreach (var sub in document.SubSheets)
            {
                ValidateSheet(document, sub, reg, library, diagnostics, requireGround: false);
            }
        }

        return diagnostics;
    }

    public static SchematicCompileResult CompileToIr(
        SchematicDocument document,
        DeviceRegistry? registry = null,
        ComponentLibraryStore? library = null)
    {
        var reg = registry ?? DeviceRegistry.Default;
        var diagnostics = RunErc(document, reg, library);
        if (diagnostics.Any(d => d.Severity == ErcSeverity.Error))
        {
            return new SchematicCompileResult(false, null, diagnostics);
        }

        var nodes = new HashSet<string>(StringComparer.Ordinal) { "0" };
        var devices = new List<DeviceInstanceIr>();
        var models = new Dictionary<string, ModelDefinitionIr>(StringComparer.OrdinalIgnoreCase);
        var directives = new List<string>();

        if (document.EmbeddedModels is not null)
        {
            foreach (var em in document.EmbeddedModels)
            {
                AddAttachedModel(models, em);
            }
        }

        EmitSheetInto(document, document.RootSheet, prefix: "", nodes, devices, models, directives, library);
        if (document.SubSheets is not null)
        {
            foreach (var sub in document.SubSheets)
            {
                EmitSheetInto(document, sub, prefix: $"{sub.SheetId}.", nodes, devices, models, directives, library);
            }
        }

        var orderedNodes = nodes
            .OrderBy(n => n == "0" ? "" : n, StringComparer.Ordinal)
            .ToList();

        var provenance = new Dictionary<string, string>(StringComparer.Ordinal)
        {
            ["source"] = "Spice.Schematic",
            ["format_id"] = string.IsNullOrWhiteSpace(document.FormatId) ? CurrentFormatId : document.FormatId,
            ["schema_version"] = document.SchemaVersion,
            ["schematic_name"] = document.Name
        };

        var circuit = new CircuitIr(
            document.Name,
            orderedNodes,
            devices,
            provenance,
            models.Count > 0 ? models.Values.OrderBy(m => m.Name, StringComparer.OrdinalIgnoreCase).ToList() : null,
            directives.Count > 0 ? directives : null);

        var irErrors = reg.ValidateCircuit(circuit);
        if (irErrors.Count > 0)
        {
            var merged = diagnostics.ToList();
            foreach (var err in irErrors)
            {
                merged.Add(new ErcDiagnostic(ErcSeverity.Error, err.Code, err.Message, SubjectId: err.SubjectId));
            }
            return new SchematicCompileResult(false, null, merged);
        }

        return new SchematicCompileResult(true, circuit, diagnostics);
    }

    /// <summary>
    /// Attaches referenced library parts and models directly into the document so saved
    /// .spice.json files are self-contained and Git-portable across machines.
    /// </summary>
    public static SchematicDocument EmbedReferencedLibraryAssets(
        SchematicDocument document,
        ComponentLibraryStore? library)
    {
        if (library is null) return document;

        var parts = new Dictionary<string, CustomComponentDefinition>(StringComparer.OrdinalIgnoreCase);
        if (document.EmbeddedParts is not null)
        {
            foreach (var p in document.EmbeddedParts) parts[p.Id] = p;
        }
        var models = new Dictionary<string, AttachedModelDefinition>(StringComparer.OrdinalIgnoreCase);
        if (document.EmbeddedModels is not null)
        {
            foreach (var m in document.EmbeddedModels) models[m.ModelName] = m;
        }

        var allSheets = new List<SchematicSheet> { document.RootSheet };
        if (document.SubSheets is not null) allSheets.AddRange(document.SubSheets);

        foreach (var sheet in allSheets)
        {
            foreach (var comp in sheet.Components)
            {
                if (!string.IsNullOrWhiteSpace(comp.LibraryPartId) &&
                    library.TryGet(comp.LibraryPartId, out var part) && part is not null)
                {
                    parts[part.Id] = part;
                    if (part.AttachedModel is not null)
                    {
                        models[part.AttachedModel.ModelName] = part.AttachedModel;
                    }
                }
                else if (!string.IsNullOrWhiteSpace(comp.ModelName) &&
                         !models.ContainsKey(comp.ModelName) &&
                         library.TryFindByModelName(comp.ModelName, out var byModel) &&
                         byModel?.AttachedModel is not null)
                {
                    models[byModel.AttachedModel.ModelName] = byModel.AttachedModel;
                }
            }
        }

        return document with
        {
            EmbeddedParts = parts.Count > 0 ? parts.Values.OrderBy(p => p.Id, StringComparer.OrdinalIgnoreCase).ToList() : null,
            EmbeddedModels = models.Count > 0 ? models.Values.OrderBy(m => m.ModelName, StringComparer.OrdinalIgnoreCase).ToList() : null
        };
    }

    public static SchematicSheet ResolveSheet(SchematicDocument document, string? activeSheetId)
    {
        if (!string.IsNullOrWhiteSpace(activeSheetId) && document.SubSheets is not null)
        {
            var match = document.SubSheets.FirstOrDefault(s =>
                string.Equals(s.SheetId, activeSheetId, StringComparison.OrdinalIgnoreCase));
            if (match is not null) return match;
        }
        return document.RootSheet;
    }

    private static bool IsRootSheet(SchematicDocument document, SchematicSheet sheet) =>
        ReferenceEquals(sheet, document.RootSheet) ||
        string.Equals(sheet.SheetId, document.RootSheet.SheetId, StringComparison.OrdinalIgnoreCase);

    /// <summary>
    /// Resolves the canonical circuit net name for a sheet net. Global ground maps to "0";
    /// nets on subsheets that match a sheet port or an off-sheet net name on the root sheet
    /// bridge cleanly across sheets, while private subsheet nets are scoped as "{sheetId}_{net}".
    /// </summary>
    public static string ResolveNetName(SchematicDocument document, SchematicSheet sheet, WireNet net)
    {
        if (net.IsGlobalGround || string.Equals(net.NetName, "0", StringComparison.Ordinal))
        {
            return "0";
        }
        if (IsRootSheet(document, sheet))
        {
            return net.NetName;
        }
        bool isSharedPort =
            (sheet.Ports?.Any(p => string.Equals(p.Name, net.NetName, StringComparison.OrdinalIgnoreCase)) == true) ||
            (document.RootSheet.Ports?.Any(p => string.Equals(p.Name, net.NetName, StringComparison.OrdinalIgnoreCase)) == true) ||
            document.RootSheet.Nets.Any(n => !n.IsGlobalGround && string.Equals(n.NetName, net.NetName, StringComparison.OrdinalIgnoreCase));
        return isSharedPort ? net.NetName : $"{sheet.SheetId}_{net.NetName}";
    }

    /// <summary>
    /// Resolves the canonical SPICE instance ID for a component while preserving its leading
    /// SPICE element prefix letter (e.g., R1 on sheet2 -> R1_sheet2).
    /// </summary>
    public static string ResolveInstanceId(SchematicDocument document, SchematicSheet sheet, PlacedComponent comp) =>
        IsRootSheet(document, sheet) ? comp.InstanceId : $"{comp.InstanceId}_{sheet.SheetId}";

    /// <summary>
    /// Deterministic, versioned, Git-diffable JSON persistence (.spice.json) with SHA-256
    /// integrity checksum computed over canonical payload (ARCH-SCHEM-005).
    /// </summary>
    public static string SerializeJson(SchematicDocument document, ComponentLibraryStore? library = null)
    {
        var enriched = EmbedReferencedLibraryAssets(document, library);
        var baseMeta = enriched.Metadata ?? new SchematicMetadata();
        var canonicalDoc = enriched with
        {
            FormatId = CurrentFormatId,
            SchemaVersion = string.IsNullOrWhiteSpace(enriched.SchemaVersion) ? CurrentSchemaVersion : enriched.SchemaVersion,
            Metadata = baseMeta with { ContentSha256 = null }
        };
        var payloadForHash = JsonSerializer.Serialize(canonicalDoc, JsonOptions);
        var sha = Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes(payloadForHash)));
        var stamped = canonicalDoc with
        {
            Metadata = baseMeta with { ContentSha256 = sha }
        };
        return JsonSerializer.Serialize(stamped, JsonOptions);
    }

    /// <summary>
    /// Fail-closed deserialization of versioned .spice.json schematics with automatic
    /// 2.0 -&gt; 2.1 schema migration and optional SHA-256 integrity verification.
    /// </summary>
    public static SchematicDocument DeserializeJson(string json, bool verifyChecksum = false)
    {
        if (string.IsNullOrWhiteSpace(json))
        {
            throw new InvalidDataException("Schematic JSON is empty.");
        }

        var doc = JsonSerializer.Deserialize<SchematicDocument>(json, JsonOptions)
            ?? throw new InvalidDataException("Failed to deserialize SchematicDocument JSON.");

        if (doc.RootSheet is null)
        {
            throw new InvalidDataException("SchematicDocument is missing rootSheet.");
        }

        if (string.IsNullOrWhiteSpace(doc.SchemaVersion) || doc.SchemaVersion is not ("2.0" or "2.1"))
        {
            throw new InvalidDataException(
                $"Unsupported schematic SchemaVersion '{doc.SchemaVersion}'. Supported versions: 2.0, 2.1.");
        }

        if (verifyChecksum && !string.IsNullOrWhiteSpace(doc.Metadata?.ContentSha256))
        {
            var expected = doc.Metadata.ContentSha256;
            var stripped = doc with { Metadata = doc.Metadata with { ContentSha256 = null } };
            var canonical = JsonSerializer.Serialize(stripped, JsonOptions);
            var actual = Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes(canonical)));
            if (!string.Equals(expected, actual, StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidDataException(
                    $"Schematic SHA-256 checksum mismatch: expected '{expected}', computed '{actual}'.");
            }
        }

        // Normalize 2.0 -> 2.1 transparently on load while preserving user metadata.
        return doc with
        {
            FormatId = string.IsNullOrWhiteSpace(doc.FormatId) ? CurrentFormatId : doc.FormatId,
            SchemaVersion = CurrentSchemaVersion
        };
    }

    public static string ExportSpiceNetlist(
        SchematicDocument document,
        AnalysisKind analysis = AnalysisKind.OperatingPoint,
        IReadOnlyDictionary<string, double>? analysisOptions = null,
        DeviceRegistry? registry = null,
        ComponentLibraryStore? library = null)
    {
        return SchematicExporter.ExportNetlist(
            document,
            new SchematicExportOptions(
                Dialect: NetlistDialect.CanonicalSpice3f5,
                Analysis: analysis,
                AnalysisOptions: analysisOptions),
            registry,
            library);
    }

    /// <summary>
    /// Formats a physical quantity with compact SI engineering suffixes (V, A, Ohm, F, H).
    /// </summary>
    public static string FormatEngineering(double value, string unit)
    {
        if (!double.IsFinite(value)) return $"NaN {unit}";
        var abs = Math.Abs(value);
        if (abs < 1e-15) return FormattableString.Invariant($"0.00 {unit}");
        if (abs >= 1e9) return FormattableString.Invariant($"{value / 1e9:F2} G{unit}");
        if (abs >= 1e6) return FormattableString.Invariant($"{value / 1e6:F2} M{unit}");
        if (abs >= 1e3) return FormattableString.Invariant($"{value / 1e3:F2} k{unit}");
        if (abs >= 1.0) return FormattableString.Invariant($"{value:F2} {unit}");
        if (abs >= 1e-3) return FormattableString.Invariant($"{value * 1e3:F2} m{unit}");
        if (abs >= 1e-6) return FormattableString.Invariant($"{value * 1e6:F2} u{unit}");
        if (abs >= 1e-9) return FormattableString.Invariant($"{value * 1e9:F2} n{unit}");
        if (abs >= 1e-12) return FormattableString.Invariant($"{value * 1e12:F2} p{unit}");
        return FormattableString.Invariant($"{value * 1e15:F2} f{unit}");
    }

    /// <summary>
    /// Computes complete DC node voltages and per-component branch currents (passive sign
    /// convention p -&gt; n) across all sheets (and local aliases for the active sheet)
    /// from a solved OperatingPoint ResultManifestIr.
    /// </summary>
    public static OperatingPointOverlay BuildOperatingPointOverlay(
        SchematicDocument document,
        ResultManifestIr opResult,
        double gridSize = 20.0,
        bool showGrid = true,
        bool showOperatingPoint = true,
        string? activeSheetId = null)
    {
        var voltages = new Dictionary<string, double>(StringComparer.OrdinalIgnoreCase) { ["0"] = 0.0 };
        var currents = new Dictionary<string, double>(StringComparer.OrdinalIgnoreCase);

        if (opResult.RealData is not null)
        {
            foreach (var (sig, vals) in opResult.RealData.SignalValues)
            {
                if (vals.Count == 0) continue;
                var val = vals[0];
                if (sig.StartsWith("v(", StringComparison.OrdinalIgnoreCase) && sig.EndsWith(')'))
                {
                    var net = sig[2..^1];
                    voltages[net] = val;
                }
                else if (sig.StartsWith("i(", StringComparison.OrdinalIgnoreCase) && sig.EndsWith(')'))
                {
                    var inst = sig[2..^1];
                    currents[inst] = val;
                }
            }
        }

        var activeSheet = ResolveSheet(document, activeSheetId);
        var allSheets = new List<SchematicSheet> { document.RootSheet };
        if (document.SubSheets is not null) allSheets.AddRange(document.SubSheets);

        foreach (var sheet in allSheets)
        {
            var pinToNet = new Dictionary<(string Inst, string Pin), string>();
            foreach (var net in sheet.Nets)
            {
                var eff = ResolveNetName(document, sheet, net).ToLowerInvariant();
                foreach (var pr in net.ConnectedPins)
                {
                    pinToNet[(pr.InstanceId, pr.PinName)] = eff;
                }
            }

            double GetNodeV(string inst, string pin)
            {
                if (pinToNet.TryGetValue((inst, pin), out var net) && voltages.TryGetValue(net, out var v))
                {
                    return v;
                }
                return 0.0;
            }

            foreach (var comp in sheet.Components)
            {
                var canonId = ResolveInstanceId(document, sheet, comp);
                if (!currents.TryGetValue(canonId, out var idc))
                {
                    switch (comp.DeviceKindId)
                    {
                        case "spice.resistor":
                            if (comp.Parameters.TryGetValue("ohms", out var r) && r > 0.0)
                            {
                                idc = (GetNodeV(comp.InstanceId, "p") - GetNodeV(comp.InstanceId, "n")) / r;
                                currents[canonId] = idc;
                            }
                            break;
                        case "spice.capacitor":
                            idc = 0.0;
                            currents[canonId] = idc;
                            break;
                        case "spice.isrc":
                            idc = comp.Parameters.TryGetValue("dc_amps", out var dcI) ? dcI : 0.0;
                            currents[canonId] = idc;
                            break;
                        case "spice.diode":
                        {
                            var vd = GetNodeV(comp.InstanceId, "p") - GetNodeV(comp.InstanceId, "n");
                            var isA = comp.Parameters.TryGetValue("is_amps", out var iv) ? iv : 1e-14;
                            var nEm = comp.Parameters.TryGetValue("n_emission", out var nv) ? nv : 1.0;
                            var vt = 0.025851991;
                            var arg = Math.Clamp(vd / (nEm * vt), -80.0, 40.0);
                            idc = isA * (Math.Exp(arg) - 1.0);
                            currents[canonId] = idc;
                            break;
                        }
                    }
                }
                if (ReferenceEquals(sheet, activeSheet) &&
                    !string.Equals(canonId, comp.InstanceId, StringComparison.OrdinalIgnoreCase) &&
                    currents.TryGetValue(canonId, out var activeVal))
                {
                    currents[comp.InstanceId] = activeVal;
                }
            }
        }

        return new OperatingPointOverlay(voltages, currents, gridSize, showGrid, showOperatingPoint);
    }

    /// <summary>
    /// Deterministic vector SVG export of the selected schematic sheet (RootSheet by default,
    /// or any SubSheet via activeSheetId) with configurable snap grid, alignment snap guides,
    /// orthogonal pin-to-pin wiring, IEEE &amp; custom vector symbols, annotations, ports,
    /// cross-probing metadata, dark/light themes, and live DC operating-point overlays.
    /// </summary>
    public static string ExportSvg(
        SchematicDocument document,
        OperatingPointOverlay? opOverlay = null,
        ComponentLibraryStore? library = null,
        bool lightTheme = false,
        string? gridStyle = null,
        string? activeSheetId = null)
    {
        var sheet = ResolveSheet(document, activeSheetId);
        var grid = opOverlay is { GridSize: > 2.0 } ? opOverlay.GridSize : (sheet.GridPitch > 2.0 ? sheet.GridPitch : 20.0);
        var effectiveGridStyle = (gridStyle ?? sheet.GridStyle ?? "lines").ToLowerInvariant();
        if (opOverlay is { ShowGrid: false }) effectiveGridStyle = "off";
        var showOp = opOverlay is not null && opOverlay.ShowOperatingPoint;

        // Palette tokens (dark CAD studio vs clean light print theme)
        var bg = lightTheme ? "#ffffff" : "#0b1120";
        var minorCol = lightTheme ? "#e2e8f0" : "#1e293b";
        var majorCol = lightTheme ? "#cbd5e1" : "#263449";
        var dotCol = lightTheme ? "#94a3b8" : "#334155";
        var wireCol = lightTheme ? "#0284c7" : "#38bdf8";
        var gndCol = lightTheme ? "#15803d" : "#22c55e";
        var symStroke = lightTheme ? "#0f172a" : "#e2e8f0";
        var symFill = lightTheme ? "#f8fafc" : "#111827";
        var symBorder = lightTheme ? "#cbd5e1" : "#334155";
        var textPrimary = lightTheme ? "#0f172a" : "#f8fafc";
        var textMuted = lightTheme ? "#475569" : "#94a3b8";
        var netText = lightTheme ? "#0369a1" : "#7dd3fc";
        var pinFill = lightTheme ? "#ffffff" : "#0f172a";

        double minX = 0.0, minY = 0.0, maxX = 520.0, maxY = 320.0;
        foreach (var comp in sheet.Components)
        {
            minX = Math.Min(minX, comp.X - 90.0);
            minY = Math.Min(minY, comp.Y - 70.0);
            maxX = Math.Max(maxX, comp.X + 140.0);
            maxY = Math.Max(maxY, comp.Y + 100.0);
        }
        if (sheet.Annotations is not null)
        {
            foreach (var ann in sheet.Annotations)
            {
                minX = Math.Min(minX, ann.X - 20.0);
                minY = Math.Min(minY, ann.Y - 20.0);
                maxX = Math.Max(maxX, ann.X + 200.0);
                maxY = Math.Max(maxY, ann.Y + 40.0);
            }
        }
        if (sheet.Ports is not null)
        {
            foreach (var port in sheet.Ports)
            {
                minX = Math.Min(minX, port.X - 40.0);
                minY = Math.Min(minY, port.Y - 30.0);
                maxX = Math.Max(maxX, port.X + 80.0);
                maxY = Math.Max(maxY, port.Y + 30.0);
            }
        }

        minX = Math.Floor(minX / grid) * grid;
        minY = Math.Floor(minY / grid) * grid;
        maxX = Math.Ceiling(maxX / grid) * grid;
        maxY = Math.Ceiling(maxY / grid) * grid;

        var w = maxX - minX;
        var h = maxY - minY;
        var sb = new StringBuilder();
        sb.AppendLine(FormattableString.Invariant(
            $"<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"{minX:F1} {minY:F1} {w:F1} {h:F1}\" data-grid=\"{grid:F1}\" data-grid-style=\"{EscapeXml(effectiveGridStyle)}\">"));
        sb.AppendLine($"  <title>{EscapeXml(document.Name)} - {EscapeXml(sheet.Title)}</title>");

        // Background + snap grid pattern (lines or dots)
        sb.AppendLine("  <defs>");
        var major = grid * 5.0;
        sb.AppendLine(FormattableString.Invariant(
            $"    <pattern id=\"spice-minor-grid\" width=\"{grid:F1}\" height=\"{grid:F1}\" patternUnits=\"userSpaceOnUse\">"));
        if (effectiveGridStyle == "dots")
        {
            sb.AppendLine($"      <circle cx=\"0\" cy=\"0\" r=\"1.2\" fill=\"{dotCol}\" />");
        }
        else
        {
            sb.AppendLine(FormattableString.Invariant(
                $"      <path d=\"M {grid:F1} 0 L 0 0 0 {grid:F1}\" fill=\"none\" stroke=\"{minorCol}\" stroke-width=\"0.7\" />"));
            sb.AppendLine($"      <circle cx=\"0\" cy=\"0\" r=\"0.9\" fill=\"{dotCol}\" />");
        }
        sb.AppendLine("    </pattern>");
        sb.AppendLine(FormattableString.Invariant(
            $"    <pattern id=\"spice-major-grid\" width=\"{major:F1}\" height=\"{major:F1}\" patternUnits=\"userSpaceOnUse\">"));
        sb.AppendLine(FormattableString.Invariant(
            $"      <rect width=\"{major:F1}\" height=\"{major:F1}\" fill=\"url(#spice-minor-grid)\" />"));
        if (effectiveGridStyle != "dots")
        {
            sb.AppendLine(FormattableString.Invariant(
                $"      <path d=\"M {major:F1} 0 L 0 0 0 {major:F1}\" fill=\"none\" stroke=\"{majorCol}\" stroke-width=\"1.1\" />"));
        }
        else
        {
            sb.AppendLine($"      <circle cx=\"0\" cy=\"0\" r=\"1.8\" fill=\"{majorCol}\" />");
        }
        sb.AppendLine("    </pattern>");
        sb.AppendLine("  </defs>");
        sb.AppendLine(FormattableString.Invariant(
            $"  <rect x=\"{minX:F1}\" y=\"{minY:F1}\" width=\"{w:F1}\" height=\"{h:F1}\" fill=\"{bg}\" />"));
        if (effectiveGridStyle != "off")
        {
            sb.AppendLine(FormattableString.Invariant(
                $"  <rect class=\"spice-snap-grid\" x=\"{minX:F1}\" y=\"{minY:F1}\" width=\"{w:F1}\" height=\"{h:F1}\" fill=\"url(#spice-major-grid)\" />"));
        }

        // Dynamic in-situ snap alignment guide lines & rubber-band wire preview layer
        sb.AppendLine(FormattableString.Invariant(
            $"  <line id=\"snap-v\" class=\"spice-snap-guide\" x1=\"0\" y1=\"{minY:F1}\" x2=\"0\" y2=\"{maxY:F1}\" stroke=\"#22d3ee\" stroke-width=\"1.2\" stroke-dasharray=\"4 4\" visibility=\"hidden\" />"));
        sb.AppendLine(FormattableString.Invariant(
            $"  <line id=\"snap-h\" class=\"spice-snap-guide\" x1=\"{minX:F1}\" y1=\"0\" x2=\"{maxX:F1}\" y2=\"0\" stroke=\"#22d3ee\" stroke-width=\"1.2\" stroke-dasharray=\"4 4\" visibility=\"hidden\" />"));
        sb.AppendLine("  <polyline id=\"wire-preview\" fill=\"none\" stroke=\"#f59e0b\" stroke-width=\"2.2\" stroke-dasharray=\"5 3\" visibility=\"hidden\" points=\"\" />");
        sb.AppendLine("  <circle id=\"autoconnect-halo\" cx=\"0\" cy=\"0\" r=\"11\" fill=\"rgba(16,185,129,0.22)\" stroke=\"#10b981\" stroke-width=\"2\" stroke-dasharray=\"3 2\" visibility=\"hidden\" />");

        var compMap = sheet.Components.ToDictionary(c => c.InstanceId, StringComparer.Ordinal);
        var routingPlan = SchematicWiringEngine.RouteAndGlossSheet(document, sheet, library);
        var routedByNet = routingPlan.Nets.ToDictionary(n => n.NetName, StringComparer.OrdinalIgnoreCase);

        // Build pin -> (displayNetName, effectiveNetLower) lookup so pins receive live voltage & hover metadata
        var pinNetMap = new Dictionary<(string Inst, string Pin), (string DisplayNet, string EffectiveNet, bool IsGnd)>();
        foreach (var net in sheet.Nets)
        {
            var eff = ResolveNetName(document, sheet, net).ToLowerInvariant();
            foreach (var pr in net.ConnectedPins)
            {
                pinNetMap[(pr.InstanceId, pr.PinName)] = (net.NetName, eff, net.IsGlobalGround);
            }
        }

        bool colorByV = showOp && opOverlay!.ColorWiresByVoltage;

        // Draw nets using obstacle-aware MST+A* orthogonal routing + multi-pass gloss + crossing bridge hops
        foreach (var net in sheet.Nets)
        {
            var pinPts = new List<(double X, double Y)>();
            foreach (var pr in net.ConnectedPins)
            {
                if (compMap.TryGetValue(pr.InstanceId, out var c))
                {
                    var part = ResolveCustomPart(document, c, library);
                    pinPts.Add(GetPinWorldPosition(c, pr.PinName, part));
                }
            }

            var effectiveNet = ResolveNetName(document, sheet, net).ToLowerInvariant();
            var signalAttr = effectiveNet == "0" ? "" : $"v({effectiveNet})";
            double vdcVal = 0.0;
            bool hasVdc = showOp && opOverlay!.NodeVoltages.TryGetValue(effectiveNet, out vdcVal);
            double vdc = hasVdc ? vdcVal : (net.IsGlobalGround ? 0.0 : double.NaN);
            var stroke = net.IsGlobalGround
                ? gndCol
                : (colorByV && hasVdc ? VoltageToColorHex(vdc) : wireCol);
            var vAttr = double.IsFinite(vdc) ? FormattableString.Invariant($" data-voltage=\"{vdc:G9}\"") : "";

            sb.AppendLine($"  <g class=\"spice-net\" data-net=\"{EscapeXml(net.NetName)}\" data-effective-net=\"{EscapeXml(effectiveNet)}\" data-signal=\"{EscapeXml(signalAttr)}\"{vAttr}>");
            if (routedByNet.TryGetValue(net.NetName, out var routed) && routed.Segments.Count > 0)
            {
                foreach (var seg in routed.Segments)
                {
                    // Check for perpendicular crossings where this horizontal segment hops over a vertical segment of another net
                    bool isHoriz = Math.Abs(seg.Y1 - seg.Y2) <= 1e-3;
                    var segCrossings = isHoriz
                        ? routingPlan.Crossings
                            .Where(cr => string.Equals(cr.HorizontalNetName, net.NetName, StringComparison.OrdinalIgnoreCase) &&
                                         Math.Abs(cr.Y - seg.Y1) <= 0.5 &&
                                         cr.X > Math.Min(seg.X1, seg.X2) + 5.0 &&
                                         cr.X < Math.Max(seg.X1, seg.X2) - 5.0)
                            .OrderBy(cr => cr.X)
                            .ToList()
                        : [];

                    if (segCrossings.Count > 0)
                    {
                        double xStart = Math.Min(seg.X1, seg.X2);
                        double xEnd = Math.Max(seg.X1, seg.X2);
                        double y = seg.Y1;
                        const double hopR = 4.5;
                        var pathSb = new StringBuilder();
                        pathSb.Append(FormattableString.Invariant($"M {xStart:F1},{y:F1}"));
                        double curX = xStart;
                        foreach (var cr in segCrossings)
                        {
                            double left = Math.Max(curX, cr.X - hopR);
                            double right = Math.Min(xEnd, cr.X + hopR);
                            if (right - left >= 2.0)
                            {
                                pathSb.Append(FormattableString.Invariant($" L {left:F1},{y:F1} A {hopR:F1},{hopR:F1} 0 0 1 {right:F1},{y:F1}"));
                                curX = right;
                            }
                        }
                        pathSb.Append(FormattableString.Invariant($" L {xEnd:F1},{y:F1}"));
                        var pathD = pathSb.ToString();
                        sb.AppendLine($"    <path d=\"{pathD}\" fill=\"none\" stroke=\"transparent\" stroke-width=\"12\" />");
                        sb.AppendLine($"    <path class=\"spice-wire-path spice-wire-hop\" d=\"{pathD}\" fill=\"none\" stroke=\"{stroke}\" stroke-width=\"2.4\" stroke-linejoin=\"round\" stroke-linecap=\"round\" />");
                        sb.AppendLine($"    <path class=\"spice-wire-flow\" d=\"{pathD}\" fill=\"none\" stroke=\"#ffffff\" stroke-width=\"2.2\" stroke-dasharray=\"2.5 13.5\" stroke-linecap=\"round\" opacity=\"0\" pointer-events=\"none\" />");
                    }
                    else
                    {
                        var ptsStr = FormattableString.Invariant($"{seg.X1:F1},{seg.Y1:F1} {seg.X2:F1},{seg.Y2:F1}");
                        sb.AppendLine($"    <polyline points=\"{ptsStr}\" fill=\"none\" stroke=\"transparent\" stroke-width=\"12\" />");
                        sb.AppendLine($"    <polyline class=\"spice-wire-path\" points=\"{ptsStr}\" fill=\"none\" stroke=\"{stroke}\" stroke-width=\"2.4\" stroke-linejoin=\"round\" stroke-linecap=\"round\" />");
                        sb.AppendLine($"    <polyline class=\"spice-wire-flow\" points=\"{ptsStr}\" fill=\"none\" stroke=\"#ffffff\" stroke-width=\"2.2\" stroke-dasharray=\"2.5 13.5\" stroke-linecap=\"round\" opacity=\"0\" pointer-events=\"none\" />");
                    }
                }

                foreach (var (jx, jy) in routed.Junctions)
                {
                    sb.AppendLine(FormattableString.Invariant(
                        $"    <circle class=\"spice-junction\" cx=\"{jx:F1}\" cy=\"{jy:F1}\" r=\"3.8\" fill=\"{stroke}\" />"));
                }
            }

            if (pinPts.Count >= 1)
            {
                var lx = routed is not null ? routed.LabelX : (pinPts.Count >= 2 ? 0.5 * (pinPts[0].X + pinPts[1].X) : pinPts[0].X);
                var ly = routed is not null ? routed.LabelY : (pinPts.Count >= 2 ? Math.Min(pinPts[0].Y, pinPts[1].Y) - 10.0 : pinPts[0].Y - 12.0);

                if (net.IsGlobalGround)
                {
                    var gx = pinPts[0].X;
                    var gy = pinPts.Max(p => p.Y) + 12.0;
                    sb.AppendLine(FormattableString.Invariant(
                        $"    <line x1=\"{gx:F1}\" y1=\"{pinPts[0].Y:F1}\" x2=\"{gx:F1}\" y2=\"{gy:F1}\" stroke=\"{gndCol}\" stroke-width=\"2\" />"));
                    sb.AppendLine(FormattableString.Invariant(
                        $"    <line x1=\"{gx - 10:F1}\" y1=\"{gy:F1}\" x2=\"{gx + 10:F1}\" y2=\"{gy:F1}\" stroke=\"{gndCol}\" stroke-width=\"2\" />"));
                    sb.AppendLine(FormattableString.Invariant(
                        $"    <line x1=\"{gx - 6:F1}\" y1=\"{gy + 4:F1}\" x2=\"{gx + 6:F1}\" y2=\"{gy + 4:F1}\" stroke=\"{gndCol}\" stroke-width=\"2\" />"));
                    sb.AppendLine(FormattableString.Invariant(
                        $"    <line x1=\"{gx - 2.5:F1}\" y1=\"{gy + 8:F1}\" x2=\"{gx + 2.5:F1}\" y2=\"{gy + 8:F1}\" stroke=\"{gndCol}\" stroke-width=\"2\" />"));
                }
                else
                {
                    sb.AppendLine(FormattableString.Invariant(
                        $"    <text x=\"{lx:F1}\" y=\"{ly:F1}\" text-anchor=\"middle\" fill=\"{netText}\" font-family=\"monospace\" font-size=\"10\" font-weight=\"bold\">{EscapeXml(net.NetName)}</text>"));
                    if (hasVdc)
                    {
                        var vLabel = FormatEngineering(vdc, "V");
                        var pillW = Math.Max(52.0, vLabel.Length * 6.4 + 12.0);
                        var (pFill, pStroke, pText) = VoltageToPillStyle(vdc);
                        sb.AppendLine($"    <g class=\"spice-op-v\" data-net=\"{EscapeXml(net.NetName)}\" data-effective-net=\"{EscapeXml(effectiveNet)}\" data-op-signal=\"{EscapeXml(signalAttr)}\">");
                        sb.AppendLine(FormattableString.Invariant(
                            $"      <rect x=\"{lx - pillW * 0.5:F1}\" y=\"{ly - 25.5:F1}\" width=\"{pillW:F1}\" height=\"15.5\" rx=\"4\" fill=\"{pFill}\" stroke=\"{pStroke}\" stroke-width=\"1.2\" />"));
                        sb.AppendLine(FormattableString.Invariant(
                            $"      <text x=\"{lx:F1}\" y=\"{ly - 14.5:F1}\" text-anchor=\"middle\" fill=\"{pText}\" font-family=\"monospace\" font-size=\"9.5\" font-weight=\"bold\">{EscapeXml(vLabel)}</text>"));
                        sb.AppendLine("    </g>");
                    }
                }
            }
            sb.AppendLine("  </g>");
        }

        // Draw hierarchical sheet ports
        if (sheet.Ports is not null)
        {
            foreach (var port in sheet.Ports)
            {
                sb.AppendLine(FormattableString.Invariant(
                    $"  <g class=\"spice-port\" data-port=\"{EscapeXml(port.Name)}\" transform=\"translate({port.X:F1},{port.Y:F1})\">"));
                sb.AppendLine("    <polygon points=\"-28,-8 12,-8 22,0 12,8 -28,8\" fill=\"#1e1b4b\" stroke=\"#818cf8\" stroke-width=\"1.5\" />");
                sb.AppendLine($"    <text x=\"-6\" y=\"3.5\" text-anchor=\"middle\" fill=\"#c7d2fe\" font-family=\"monospace\" font-size=\"9.5\" font-weight=\"bold\">{EscapeXml(port.Name)}</text>");
                sb.AppendLine("  </g>");
            }
        }

        // Draw text annotations and SPICE directives
        if (sheet.Annotations is not null)
        {
            foreach (var ann in sheet.Annotations)
            {
                var fill = ann.IsSpiceDirective ? "#451a03" : symFill;
                var border = ann.IsSpiceDirective ? "#f59e0b" : symBorder;
                var txtCol = ann.IsSpiceDirective ? "#fde68a" : textMuted;
                var boxW = Math.Max(80.0, ann.Text.Length * 6.5 + 16.0);
                sb.AppendLine(FormattableString.Invariant(
                    $"  <g class=\"spice-annotation\" data-annotation=\"{EscapeXml(ann.Id)}\" data-directive=\"{(ann.IsSpiceDirective ? "true" : "false")}\" transform=\"translate({ann.X:F1},{ann.Y:F1})\">"));
                sb.AppendLine(FormattableString.Invariant(
                    $"    <rect x=\"0\" y=\"-12\" width=\"{boxW:F1}\" height=\"20\" rx=\"4\" fill=\"{fill}\" stroke=\"{border}\" stroke-width=\"1\" />"));
                sb.AppendLine($"    <text x=\"8\" y=\"1.5\" fill=\"{txtCol}\" font-family=\"monospace\" font-size=\"10\">{EscapeXml(ann.Text)}</text>");
                sb.AppendLine("  </g>");
            }
        }

        // Draw placed components with IEEE/custom symbols, interactive pins, thermal halos, bypass overlays, and DC branch current overlays
        foreach (var comp in sheet.Components)
        {
            var customPart = ResolveCustomPart(document, comp, library);
            var localPins = GetLocalPins(comp, customPart);
            var currentSig = comp.DeviceKindId is "spice.vsrc" or "spice.inductor"
                ? $"i({comp.InstanceId})"
                : "";
            var sx = comp.MirrorX ? -1 : 1;
            var sy = comp.MirrorY ? -1 : 1;
            var symTransform = (comp.MirrorX || comp.MirrorY)
                ? FormattableString.Invariant($"scale({sx},{sy}) rotate({comp.RotationDegrees})")
                : FormattableString.Invariant($"rotate({comp.RotationDegrees})");

            double idcVal = 0.0;
            bool hasIdc = showOp && opOverlay!.BranchCurrents.TryGetValue(comp.InstanceId, out idcVal);
            double powerVal = 0.0;
            bool hasPower = showOp && opOverlay!.ComponentPowersW is not null &&
                            opOverlay.ComponentPowersW.TryGetValue(comp.InstanceId, out powerVal);
            bool isOverstressed = showOp && opOverlay!.OverstressedComponents is not null &&
                                  opOverlay.OverstressedComponents.Contains(comp.InstanceId);
            string bypassMode = (comp.BypassMode ?? "").Trim().ToLowerInvariant();
            var (isLed, ledColor) = DetectLedStyle(comp, customPart);
            string reactiveKind = comp.DeviceKindId switch
            {
                "spice.capacitor" => "cap",
                "spice.inductor" => "ind",
                _ => ""
            };
            double reactiveVal = reactiveKind switch
            {
                "cap" => comp.Parameters.GetValueOrDefault("farads", 0.0),
                "ind" => comp.Parameters.GetValueOrDefault("henries", 0.0),
                _ => 0.0
            };

            var extraAttrs = new StringBuilder();
            if (hasIdc) extraAttrs.Append(FormattableString.Invariant($" data-current=\"{idcVal:G9}\""));
            if (hasPower) extraAttrs.Append(FormattableString.Invariant($" data-power=\"{powerVal:G9}\""));
            if (!string.IsNullOrEmpty(bypassMode)) extraAttrs.Append($" data-bypass=\"{EscapeXml(bypassMode)}\"");
            if (isOverstressed) extraAttrs.Append(" data-overstressed=\"true\"");
            if (isLed) extraAttrs.Append($" data-is-led=\"true\" data-led-color=\"{EscapeXml(ledColor)}\"");
            if (comp.DeviceKindId == "spice.toggle")
            {
                bool closed = comp.Parameters.GetValueOrDefault("closed", 1.0) >= 0.5;
                extraAttrs.Append($" data-toggle-closed=\"{(closed ? "true" : "false")}\"");
            }
            if (comp.DeviceKindId == "spice.button")
            {
                bool pressed = comp.Parameters.GetValueOrDefault("pressed", 0.0) >= 0.5;
                extraAttrs.Append($" data-btn-pressed=\"{(pressed ? "true" : "false")}\"");
            }
            if (comp.DeviceKindId == "spice.spdt")
            {
                bool throwB = comp.Parameters.GetValueOrDefault("throw", 0.0) >= 0.5;
                extraAttrs.Append($" data-spdt-throw=\"{(throwB ? "b" : "a")}\"");
            }
            if (comp.DeviceKindId == "spice.relay")
            {
                double vPull = comp.Parameters.GetValueOrDefault("v_pull", 3.5);
                extraAttrs.Append(FormattableString.Invariant($" data-relay-vpull=\"{vPull:G4}\""));
            }
            if (comp.DeviceKindId == "spice.sevenseg")
            {
                extraAttrs.Append(" data-sevenseg=\"true\"");
            }
            if (comp.DeviceKindId == "spice.fuse")
            {
                bool blown = comp.Parameters.GetValueOrDefault("blown", 0.0) >= 0.5;
                double iRat = comp.Parameters.GetValueOrDefault("i_rating_amps", 0.05);
                extraAttrs.Append(FormattableString.Invariant($" data-fuse-blown=\"{(blown ? "true" : "false")}\" data-fuse-rating=\"{iRat:G4}\""));
            }
            if (comp.DeviceKindId == "spice.logic_in")
            {
                bool hi = comp.Parameters.GetValueOrDefault("state", 0.0) >= 0.5;
                extraAttrs.Append($" data-logic-state=\"{(hi ? "1" : "0")}\"");
            }
            if (comp.DeviceKindId == "spice.logic_probe")
            {
                extraAttrs.Append(" data-logic-probe=\"true\"");
            }
            if (comp.DeviceKindId == "spice.gate")
            {
                int gt = (int)Math.Round(comp.Parameters.GetValueOrDefault("gate_type", 0.0));
                extraAttrs.Append(FormattableString.Invariant($" data-gate-type=\"{gt}\""));
            }
            if (comp.DeviceKindId == "spice.pot")
            {
                double wiper = Math.Clamp(comp.Parameters.GetValueOrDefault("wiper", 0.5), 0.01, 0.99);
                extraAttrs.Append(FormattableString.Invariant($" data-pot-wiper=\"{wiper:F4}\""));
            }
            if (!string.IsNullOrEmpty(reactiveKind))
            {
                extraAttrs.Append(FormattableString.Invariant(
                    $" data-reactive-kind=\"{reactiveKind}\" data-reactive-val=\"{reactiveVal:G9}\""));
            }

            sb.AppendLine(FormattableString.Invariant(
                $"  <g class=\"spice-component\" data-instance=\"{EscapeXml(comp.InstanceId)}\" data-kind=\"{EscapeXml(comp.DeviceKindId)}\" data-model=\"{EscapeXml(comp.ModelName ?? "")}\" data-signal=\"{EscapeXml(currentSig)}\" data-x=\"{comp.X:F1}\" data-y=\"{comp.Y:F1}\" data-rot=\"{comp.RotationDegrees}\"{extraAttrs} transform=\"translate({comp.X:F1},{comp.Y:F1})\">"));

            // Thermal dissipation / SOA overstress halo behind component symbol
            double absP = hasPower && double.IsFinite(powerVal) ? Math.Abs(powerVal) : 0.0;
            if (isOverstressed || absP > 1e-3)
            {
                double heat = isOverstressed ? 1.0 : Math.Clamp((Math.Log10(Math.Max(1e-4, absP)) + 3.0) / 4.0, 0.15, 0.95);
                string haloStroke = isOverstressed ? "#ef4444" : (heat > 0.65 ? "#f97316" : "#f59e0b");
                string haloFill = isOverstressed ? "rgba(239,68,68,0.20)" : FormattableString.Invariant($"rgba(249,115,22,{0.06 + heat * 0.18:F2})");
                string dash = isOverstressed ? " stroke-dasharray=\"4 3\"" : "";
                sb.AppendLine(FormattableString.Invariant(
                    $"    <circle class=\"spice-thermal-halo\" cx=\"0\" cy=\"0\" r=\"{22.0 + heat * 9.0:F1}\" fill=\"{haloFill}\" stroke=\"{haloStroke}\" stroke-width=\"{(isOverstressed ? 2.0 : 1.2):F1}\"{dash} pointer-events=\"none\" />"));
            }

            // Photonic LED emission halo behind LED symbol
            if (isLed)
            {
                double lum = (hasIdc && idcVal > 1e-4)
                    ? Math.Clamp(Math.Pow(idcVal / 0.02, 0.55), 0.08, 1.0)
                    : 0.0;
                double glowR = 18.0 + 16.0 * lum;
                double glowOp = 0.55 * lum;
                sb.AppendLine(FormattableString.Invariant(
                    $"    <circle class=\"spice-led-glow\" cx=\"0\" cy=\"0\" r=\"{glowR:F1}\" fill=\"{EscapeXml(ledColor)}\" opacity=\"{glowOp:F2}\" pointer-events=\"none\" />"));
            }

            string symOpacity = bypassMode == "open" ? " opacity=\"0.38\"" : "";
            sb.AppendLine($"    <g transform=\"{symTransform}\"{symOpacity}>");
            AppendComponentSymbol(sb, comp, customPart, localPins, symStroke, symFill, symBorder, textMuted);
            if (bypassMode == "short" && localPins.Count >= 2)
            {
                sb.AppendLine(FormattableString.Invariant(
                    $"      <line class=\"spice-bypass-jumper\" x1=\"{localPins[0].X:F1}\" y1=\"{localPins[0].Y:F1}\" x2=\"{localPins[1].X:F1}\" y2=\"{localPins[1].Y:F1}\" stroke=\"#fbbf24\" stroke-width=\"3.2\" stroke-dasharray=\"5 3\" />"));
            }
            foreach (var (pinName, px, py) in localPins)
            {
                var (wx, wy) = GetPinWorldPosition(comp, pinName, customPart);
                string pinStroke = symStroke;
                string pinNetAttrs = "";
                if (pinNetMap.TryGetValue((comp.InstanceId, pinName), out var pn))
                {
                    double pv = 0.0;
                    bool pinHasV = showOp && opOverlay!.NodeVoltages.TryGetValue(pn.EffectiveNet, out pv);
                    double pVolt = pinHasV ? pv : (pn.IsGnd ? 0.0 : double.NaN);
                    if (colorByV && double.IsFinite(pVolt))
                    {
                        pinStroke = pn.IsGnd ? gndCol : VoltageToColorHex(pVolt);
                    }
                    pinNetAttrs = $" data-net=\"{EscapeXml(pn.DisplayNet)}\" data-effective-net=\"{EscapeXml(pn.EffectiveNet)}\"" +
                                  (double.IsFinite(pVolt) ? FormattableString.Invariant($" data-voltage=\"{pVolt:G9}\"") : "");
                }
                sb.AppendLine(FormattableString.Invariant(
                    $"      <circle class=\"spice-pin\" data-instance=\"{EscapeXml(comp.InstanceId)}\" data-pin=\"{EscapeXml(pinName)}\" data-wx=\"{wx:F1}\" data-wy=\"{wy:F1}\"{pinNetAttrs} cx=\"{px:F1}\" cy=\"{py:F1}\" r=\"4.2\" fill=\"{pinFill}\" stroke=\"{pinStroke}\" stroke-width=\"1.8\"><title>{EscapeXml(comp.InstanceId)}.{EscapeXml(pinName)}</title></circle>"));
            }
            sb.AppendLine("    </g>");

            // Unrotated crisp text labels (reference designator + value/model)
            sb.AppendLine($"    <text x=\"0\" y=\"-26\" text-anchor=\"middle\" fill=\"{textPrimary}\" font-family=\"monospace\" font-size=\"11\" font-weight=\"bold\">{EscapeXml(comp.InstanceId)}</text>");
            var valText = !string.IsNullOrWhiteSpace(comp.DisplayValue)
                ? comp.DisplayValue
                : (!string.IsNullOrWhiteSpace(comp.ModelName) ? comp.ModelName : FormatPrimaryParameter(comp));
            if (!string.IsNullOrEmpty(valText))
            {
                sb.AppendLine($"    <text x=\"0\" y=\"33\" text-anchor=\"middle\" fill=\"{textMuted}\" font-family=\"monospace\" font-size=\"9.5\">{EscapeXml(valText)}</text>");
            }

            // Reactive energy gauge (1/2 C*V^2 or 1/2 L*I^2), revealed during Live Run / FLIR mode
            if (!string.IsNullOrEmpty(reactiveKind))
            {
                string barColor = reactiveKind == "cap" ? "#22d3ee" : "#f59e0b";
                sb.AppendLine("    <g class=\"spice-energy-gauge\" pointer-events=\"none\">");
                sb.AppendLine("      <rect class=\"spice-energy-bg\" x=\"-22\" y=\"21\" width=\"44\" height=\"4.5\" rx=\"2\" fill=\"#0f172a\" stroke=\"#334155\" stroke-width=\"0.7\" opacity=\"0\" />");
                sb.AppendLine($"      <rect class=\"spice-energy-fill\" x=\"-22\" y=\"21\" width=\"0\" height=\"4.5\" rx=\"2\" fill=\"{barColor}\" opacity=\"0\" />");
                sb.AppendLine("    </g>");
            }

            // Compact FLIR thermal badge updated in-place without DOM rebuild
            sb.AppendLine("    <g class=\"spice-thermal-badge\" pointer-events=\"none\" opacity=\"0\">");
            sb.AppendLine("      <rect x=\"14\" y=\"-33\" width=\"38\" height=\"13\" rx=\"3\" fill=\"#431407\" stroke=\"#f97316\" stroke-width=\"1\" />");
            sb.AppendLine("      <text x=\"33\" y=\"-23.8\" text-anchor=\"middle\" fill=\"#fed7aa\" font-family=\"monospace\" font-size=\"8.5\" font-weight=\"bold\">25°C</text>");
            sb.AppendLine("    </g>");

            // Animated SOA thermal overstress ("magic smoke") wisps shown when component exceeds SOA
            sb.AppendLine($"    <g class=\"spice-smoke-group\" pointer-events=\"none\" opacity=\"{(isOverstressed ? "0.92" : "0")}\">");
            sb.AppendLine("      <circle class=\"spice-smoke-puff p1\" cx=\"-6\" cy=\"-24\" r=\"5\" fill=\"#94a3b8\" />");
            sb.AppendLine("      <circle class=\"spice-smoke-puff p2\" cx=\"5\" cy=\"-30\" r=\"6.5\" fill=\"#cbd5e1\" />");
            sb.AppendLine("      <circle class=\"spice-smoke-puff p3\" cx=\"-1\" cy=\"-37\" r=\"8\" fill=\"#64748b\" />");
            sb.AppendLine("      <text x=\"0\" y=\"-42\" text-anchor=\"middle\" fill=\"#fca5a5\" font-family=\"monospace\" font-size=\"8.5\" font-weight=\"bold\">SOA!</text>");
            sb.AppendLine("    </g>");

            // Visual Bypass pill badge (OPEN / SHORT)
            if (bypassMode is "open" or "short")
            {
                string bFill = bypassMode == "open" ? "#7f1d1d" : "#78350f";
                string bStroke = bypassMode == "open" ? "#f87171" : "#fbbf24";
                string bTxt = bypassMode == "open" ? "OPEN" : "SHORT";
                sb.AppendLine($"    <g class=\"spice-bypass-badge\" pointer-events=\"none\">");
                sb.AppendLine($"      <rect x=\"-22\" y=\"-9\" width=\"44\" height=\"15\" rx=\"4\" fill=\"{bFill}\" stroke=\"{bStroke}\" stroke-width=\"1.2\" />");
                sb.AppendLine($"      <text x=\"0\" y=\"1.5\" text-anchor=\"middle\" fill=\"#fef3c7\" font-family=\"monospace\" font-size=\"9\" font-weight=\"bold\">{bTxt}</text>");
                sb.AppendLine("    </g>");
            }

            // DC branch current badge + directional flow arrow
            if (hasIdc)
            {
                var arrow = Math.Abs(idcVal) < 1e-12 ? "•" : (idcVal >= 0.0 ? "→" : "←");
                var iLabel = $"{arrow} {FormatEngineering(Math.Abs(idcVal), "A")}";
                var pillW = Math.Max(56.0, iLabel.Length * 6.2 + 10.0);
                sb.AppendLine($"    <g class=\"spice-op-i\" data-instance=\"{EscapeXml(comp.InstanceId)}\" data-op-signal=\"i({EscapeXml(comp.InstanceId)})\">");
                sb.AppendLine(FormattableString.Invariant(
                    $"      <rect x=\"{-pillW * 0.5:F1}\" y=\"38\" width=\"{pillW:F1}\" height=\"15\" rx=\"4\" fill=\"#451a03\" stroke=\"#f59e0b\" stroke-width=\"1\" />"));
                sb.AppendLine($"      <text x=\"0\" y=\"48.5\" text-anchor=\"middle\" fill=\"#fde68a\" font-family=\"monospace\" font-size=\"9.5\" font-weight=\"bold\">{EscapeXml(iLabel)}</text>");
                sb.AppendLine("    </g>");
            }

            sb.AppendLine("  </g>");
        }

        sb.AppendLine("</svg>");
        return sb.ToString();
    }

    /// <summary>
    /// Detects whether a schematic component represents an LED and infers its emission color.
    /// </summary>
    public static (bool IsLed, string HexColor) DetectLedStyle(PlacedComponent comp, CustomComponentDefinition? customPart = null)
    {
        bool styleIsLed = string.Equals(customPart?.SymbolStyle, "led", StringComparison.OrdinalIgnoreCase);
        string combined = $"{comp.ModelName} {comp.LibraryPartId} {comp.DisplayValue} {comp.InstanceId}";
        bool isLed = styleIsLed ||
                     (string.Equals(comp.DeviceKindId, "spice.diode", StringComparison.OrdinalIgnoreCase) &&
                      combined.Contains("led", StringComparison.OrdinalIgnoreCase));
        if (!isLed)
        {
            return (false, "#ff3b30");
        }
        if (combined.Contains("green", StringComparison.OrdinalIgnoreCase) || combined.Contains("grn", StringComparison.OrdinalIgnoreCase))
            return (true, "#22c55e");
        if (combined.Contains("blue", StringComparison.OrdinalIgnoreCase) || combined.Contains("blu", StringComparison.OrdinalIgnoreCase))
            return (true, "#3b82f6");
        if (combined.Contains("amber", StringComparison.OrdinalIgnoreCase) || combined.Contains("yel", StringComparison.OrdinalIgnoreCase))
            return (true, "#f59e0b");
        if (combined.Contains("white", StringComparison.OrdinalIgnoreCase) || combined.Contains("wht", StringComparison.OrdinalIgnoreCase))
            return (true, "#f8fafc");
        return (true, "#ff3b30");
    }

    /// <summary>
    /// Renders a standalone mini SVG preview of any built-in or custom component symbol for the
    /// Component Shelf and Library Studio.
    /// </summary>
    public static string ExportSymbolPreviewSvg(CustomComponentDefinition part)
    {
        var comp = new PlacedComponent(
            part.SpicePrefix + "1",
            part.BaseDeviceKindId,
            0, 0, 0,
            part.DefaultParameters,
            ModelName: part.AttachedModel?.ModelName,
            LibraryPartId: part.Id);
        var localPins = part.Pins.Select(p => (p.Name, p.LocalX, p.LocalY)).ToList();
        var sb = new StringBuilder();
        sb.AppendLine("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"-52 -36 104 72\">");
        AppendComponentSymbol(sb, comp, part, localPins, "#e2e8f0", "#111827", "#334155", "#94a3b8");
        foreach (var (_, px, py) in localPins)
        {
            sb.AppendLine(FormattableString.Invariant(
                $"  <circle cx=\"{px:F1}\" cy=\"{py:F1}\" r=\"3\" fill=\"#0f172a\" stroke=\"#38bdf8\" stroke-width=\"1.4\" />"));
        }
        sb.AppendLine("</svg>");
        return sb.ToString();
    }

    internal static CustomComponentDefinition? ResolveCustomPart(
        SchematicDocument doc,
        PlacedComponent comp,
        ComponentLibraryStore? library)
    {
        if (!string.IsNullOrWhiteSpace(comp.LibraryPartId))
        {
            var embedded = doc.EmbeddedParts?.FirstOrDefault(p =>
                string.Equals(p.Id, comp.LibraryPartId, StringComparison.OrdinalIgnoreCase));
            if (embedded is not null) return embedded;
            if (library is not null && library.TryGet(comp.LibraryPartId, out var fromLib))
            {
                return fromLib;
            }
        }
        if (!string.IsNullOrWhiteSpace(comp.ModelName) && library is not null &&
            library.TryFindByModelName(comp.ModelName, out var byModel))
        {
            return byModel;
        }
        return null;
    }

    internal static IReadOnlyList<(string Pin, double X, double Y)> GetLocalPins(
        PlacedComponent comp,
        CustomComponentDefinition? customPart)
    {
        if (customPart is { Pins.Count: > 0 })
        {
            return customPart.Pins.Select(p => (p.Name, p.LocalX, p.LocalY)).ToList();
        }
        return comp.DeviceKindId switch
        {
            "spice.mosfet" => [("d", 20, -20), ("g", -40, 0), ("s", 20, 20), ("b", 40, 0)],
            "spice.bjt" => [("c", 20, -20), ("b", -40, 0), ("e", 20, 20)],
            "spice.igbt" => [("c", 20, -20), ("g", -40, 0), ("e", 20, 20)],
            "spice.scr" => [("a", 20, -20), ("g", -40, 0), ("k", 20, 20)],
            "spice.triac" => [("mt2", 20, -20), ("g", -40, 0), ("mt1", 20, 20)],
            "spice.jfet" or "spice.vdmos" or "spice.mesfet" => [("d", 20, -20), ("g", -40, 0), ("s", 20, 20)],
            "spice.vcvs" or "spice.vccs" or "spice.switch" => [("p", 40, -20), ("n", 40, 20), ("cp", -40, -20), ("cn", -40, 20)],
            "spice.tline" => [("p1", -40, -20), ("n1", -40, 20), ("p2", 40, -20), ("n2", 40, 20)],
            "spice.rf_port" => [("p", 36, 0), ("n", -36, 0)],
            "spice.pot" => [("p", -36, 0), ("n", 36, 0), ("w", 0, -24)],
            "spice.spdt" => [("c", -40, 0), ("a", 40, -20), ("b", 40, 20)],
            "spice.relay" => [("cp", -40, -20), ("cn", -40, 20), ("c", 40, 0), ("no", 40, -20), ("nc", 40, 20)],
            "spice.sevenseg" => [("a", -40, -30), ("b", -40, -20), ("c", -40, -10), ("d", -40, 0), ("e", -40, 10), ("f", -40, 20), ("g", -40, 30), ("com", 40, 0)],
            "spice.fuse" => [("p", -30, 0), ("n", 30, 0)],
            "spice.logic_in" => [("out", 30, 0)],
            "spice.logic_probe" => [("in", -30, 0)],
            "spice.gate" => [("a", -40, -15), ("b", -40, 15), ("y", 40, 0)],
            _ => [("p", -36, 0), ("n", 36, 0)]
        };
    }

    internal static (double X, double Y) GetPinWorldPosition(
        PlacedComponent comp,
        string pinName,
        CustomComponentDefinition? customPart)
    {
        var pins = GetLocalPins(comp, customPart);
        var match = pins.FirstOrDefault(p => string.Equals(p.Pin, pinName, StringComparison.OrdinalIgnoreCase));
        var lx = match.Pin is null ? 0.0 : match.X;
        var ly = match.Pin is null ? 0.0 : match.Y;
        var rad = comp.RotationDegrees * (Math.PI / 180.0);
        var cos = Math.Cos(rad);
        var sin = Math.Sin(rad);
        // Apply rotate then scale(sx, sy) to match SVG transform="scale(sx,sy) rotate(deg)"
        var rx = lx * cos - ly * sin;
        var ry = lx * sin + ly * cos;
        if (comp.MirrorX) rx = -rx;
        if (comp.MirrorY) ry = -ry;
        return (comp.X + rx, comp.Y + ry);
    }

    private static string FormatPrimaryParameter(PlacedComponent comp)
    {
        if (comp.DeviceKindId == "spice.tline")
        {
            double z0 = comp.Parameters.GetValueOrDefault("z0_ohms", 50.0);
            double td = comp.Parameters.GetValueOrDefault("td_s", 250e-12);
            return $"{FormatEngineering(z0, "Ω")} / {FormatEngineering(td, "s")}";
        }
        if (comp.DeviceKindId == "spice.rf_port")
        {
            int pn = (int)Math.Round(comp.Parameters.GetValueOrDefault("port_num", 1.0));
            double z0 = comp.Parameters.GetValueOrDefault("z0_ohms", 50.0);
            return $"Port {pn} · {FormatEngineering(z0, "Ω")}";
        }
        if (comp.DeviceKindId == "spice.toggle")
        {
            return comp.Parameters.GetValueOrDefault("closed", 1.0) >= 0.5 ? "ON (Closed)" : "OFF (Open)";
        }
        if (comp.DeviceKindId == "spice.button")
        {
            return comp.Parameters.GetValueOrDefault("pressed", 0.0) >= 0.5 ? "PUSHED (ON)" : "HOLD (Open)";
        }
        if (comp.DeviceKindId == "spice.spdt")
        {
            return comp.Parameters.GetValueOrDefault("throw", 0.0) >= 0.5 ? "Throw B" : "Throw A";
        }
        if (comp.DeviceKindId == "spice.relay")
        {
            double vPull = comp.Parameters.GetValueOrDefault("v_pull", 3.5);
            double coilOhms = comp.Parameters.GetValueOrDefault("coil_ohms", 250.0);
            return FormattableString.Invariant($"Relay {vPull:G3}V / {FormatEngineering(coilOhms, "Ω")}");
        }
        if (comp.DeviceKindId == "spice.sevenseg")
        {
            return "7-Seg LED";
        }
        if (comp.DeviceKindId == "spice.fuse")
        {
            bool blown = comp.Parameters.GetValueOrDefault("blown", 0.0) >= 0.5;
            double ir = comp.Parameters.GetValueOrDefault("i_rating_amps", 0.05);
            return $"Fuse {FormatEngineering(ir, "A")} · {(blown ? "BLOWN" : "OK")}";
        }
        if (comp.DeviceKindId == "spice.logic_in")
        {
            bool hi = comp.Parameters.GetValueOrDefault("state", 0.0) >= 0.5;
            double vh = comp.Parameters.GetValueOrDefault("v_high", 5.0);
            return hi ? $"Logic 1 ({FormatEngineering(vh, "V")})" : "Logic 0 (0V)";
        }
        if (comp.DeviceKindId == "spice.logic_probe")
        {
            return "Logic Probe";
        }
        if (comp.DeviceKindId == "spice.gate")
        {
            int gt = (int)Math.Round(comp.Parameters.GetValueOrDefault("gate_type", 0.0));
            return gt switch { 1 => "OR", 2 => "NAND", 3 => "NOR", 4 => "XOR", 5 => "XNOR", 6 => "NOT", _ => "AND" };
        }
        if (comp.DeviceKindId == "spice.pot")
        {
            double ohms = comp.Parameters.GetValueOrDefault("ohms", 10_000.0);
            double wiperPct = Math.Clamp(comp.Parameters.GetValueOrDefault("wiper", 0.5), 0.01, 0.99) * 100.0;
            return $"{FormatEngineering(ohms, "Ω")} · {wiperPct:F0}%";
        }
        if (comp.Parameters.TryGetValue("ohms", out var r)) return FormatEngineering(r, "Ω");
        if (comp.Parameters.TryGetValue("farads", out var c)) return FormatEngineering(c, "F");
        if (comp.Parameters.TryGetValue("henries", out var l)) return FormatEngineering(l, "H");
        if (comp.Parameters.TryGetValue("dc_volts", out var v)) return FormatEngineering(v, "V");
        if (comp.Parameters.TryGetValue("dc_amps", out var a)) return FormatEngineering(a, "A");
        if (comp.Parameters.TryGetValue("gain", out var g)) return FormattableString.Invariant($"A={g:G4}");
        if (comp.Parameters.TryGetValue("siemens", out var gm)) return FormatEngineering(gm, "S");
        if (comp.Parameters.Count > 0)
        {
            var first = comp.Parameters.OrderBy(kv => kv.Key, StringComparer.Ordinal).First();
            return FormattableString.Invariant($"{first.Key}={first.Value:G4}");
        }
        return "";
    }

    private static void AppendComponentSymbol(
        StringBuilder sb,
        PlacedComponent comp,
        CustomComponentDefinition? customPart,
        IReadOnlyList<(string Pin, double X, double Y)> localPins,
        string symStroke,
        string symFill,
        string symBorder,
        string textMuted)
    {
        var (isLedDetected, detectedLedColor) = DetectLedStyle(comp, customPart);
        var style = customPart?.SymbolStyle?.ToLowerInvariant() ?? (isLedDetected ? "led" : comp.DeviceKindId switch
        {
            "spice.resistor" => "resistor",
            "spice.capacitor" => "capacitor",
            "spice.inductor" => "inductor",
            "spice.vsrc" => "vsrc",
            "spice.isrc" => "isrc",
            "spice.diode" => "diode",
            "spice.mosfet" => comp.Parameters.GetValueOrDefault("vth0_volts", 0.4) < 0 ? "pmos" : "nmos",
            "spice.vdmos" => comp.Parameters.GetValueOrDefault("vto_volts", 3.0) < 0 ? "pvdmos" : "vdmos",
            "spice.bjt" => "npn",
            "spice.jfet" => "jfet",
            "spice.mesfet" => "mesfet",
            "spice.igbt" => "igbt",
            "spice.scr" => "scr",
            "spice.triac" => "triac",
            "spice.switch" => "switch",
            "spice.toggle" => "toggle",
            "spice.button" => "button",
            "spice.pot" => "pot",
            "spice.spdt" => "spdt",
            "spice.relay" => "relay",
            "spice.sevenseg" => "sevenseg",
            "spice.fuse" => "fuse",
            "spice.logic_in" => "logic_in",
            "spice.logic_probe" => "logic_probe",
            "spice.gate" => "gate",
            "spice.cswitch" => "cswitch",
            "spice.core" => "core",
            "spice.vcvs" => "vcvs",
            "spice.vccs" => "vccs",
            "spice.tline" => "tline",
            "spice.rf_port" => "rf_port",
            "spice.subckt" => "ic_box",
            _ => "ic_box"
        });

        if (customPart?.SymbolPrimitives is { Count: > 0 } primitives)
        {
            double bx0 = -36.0, by0 = -22.0, bx1 = 36.0, by1 = 22.0;
            foreach (var (_, px, py) in localPins)
            {
                bx0 = Math.Min(bx0, px - 4.0);
                by0 = Math.Min(by0, py - 4.0);
                bx1 = Math.Max(bx1, px + 4.0);
                by1 = Math.Max(by1, py + 4.0);
            }
            sb.AppendLine(FormattableString.Invariant(
                $"      <rect x=\"{bx0:F1}\" y=\"{by0:F1}\" width=\"{bx1 - bx0:F1}\" height=\"{by1 - by0:F1}\" rx=\"6\" fill=\"{symFill}\" fill-opacity=\"0.65\" stroke=\"{symBorder}\" stroke-width=\"1\" />"));
            sb.AppendLine("      <g class=\"spice-custom-symbol\">");
            foreach (var prim in primitives)
            {
                var stroke = string.IsNullOrWhiteSpace(prim.Stroke) ? symStroke : EscapeXml(prim.Stroke);
                var fill = string.IsNullOrWhiteSpace(prim.Fill) ? "none" : EscapeXml(prim.Fill);
                var sw = prim.StrokeWidth > 0.0 ? prim.StrokeWidth : 2.0;
                switch (prim.Kind.ToLowerInvariant())
                {
                    case "line":
                        sb.AppendLine(FormattableString.Invariant(
                            $"        <line x1=\"{prim.X1:F1}\" y1=\"{prim.Y1:F1}\" x2=\"{prim.X2:F1}\" y2=\"{prim.Y2:F1}\" stroke=\"{stroke}\" stroke-width=\"{sw:F1}\" stroke-linecap=\"round\" />"));
                        break;
                    case "rect":
                    {
                        var rx = Math.Min(prim.X1, prim.X2);
                        var ry = Math.Min(prim.Y1, prim.Y2);
                        var rw = Math.Abs(prim.X2 - prim.X1);
                        var rh = Math.Abs(prim.Y2 - prim.Y1);
                        sb.AppendLine(FormattableString.Invariant(
                            $"        <rect x=\"{rx:F1}\" y=\"{ry:F1}\" width=\"{rw:F1}\" height=\"{rh:F1}\" rx=\"2\" fill=\"{fill}\" stroke=\"{stroke}\" stroke-width=\"{sw:F1}\" />"));
                        break;
                    }
                    case "circle":
                        sb.AppendLine(FormattableString.Invariant(
                            $"        <circle cx=\"{prim.X1:F1}\" cy=\"{prim.Y1:F1}\" r=\"{prim.Radius:F1}\" fill=\"{fill}\" stroke=\"{stroke}\" stroke-width=\"{sw:F1}\" />"));
                        break;
                    case "polyline":
                        if (!string.IsNullOrWhiteSpace(prim.Points))
                        {
                            sb.AppendLine(FormattableString.Invariant(
                                $"        <polyline points=\"{EscapeXml(prim.Points)}\" fill=\"none\" stroke=\"{stroke}\" stroke-width=\"{sw:F1}\" stroke-linejoin=\"round\" stroke-linecap=\"round\" />"));
                        }
                        break;
                    case "polygon":
                        if (!string.IsNullOrWhiteSpace(prim.Points))
                        {
                            sb.AppendLine(FormattableString.Invariant(
                                $"        <polygon points=\"{EscapeXml(prim.Points)}\" fill=\"{fill}\" stroke=\"{stroke}\" stroke-width=\"{sw:F1}\" stroke-linejoin=\"round\" />"));
                        }
                        break;
                    case "text":
                        if (!string.IsNullOrWhiteSpace(prim.Text))
                        {
                            sb.AppendLine(FormattableString.Invariant(
                                $"        <text x=\"{prim.X1:F1}\" y=\"{prim.Y1:F1}\" text-anchor=\"middle\" fill=\"{stroke}\" font-family=\"monospace\" font-size=\"10\" font-weight=\"bold\">{EscapeXml(prim.Text)}</text>"));
                        }
                        break;
                }
            }
            sb.AppendLine("      </g>");
            return;
        }

        // Hit box for smooth dragging & selection highlight
        sb.AppendLine($"      <rect x=\"-36\" y=\"-22\" width=\"72\" height=\"44\" rx=\"6\" fill=\"{symFill}\" fill-opacity=\"0.82\" stroke=\"{symBorder}\" stroke-width=\"1\" />");

        switch (style)
        {
            case "resistor":
                sb.AppendLine($"      <polyline points=\"-36,0 -22,0 -18,-9 -10,9 -2,-9 6,9 14,-9 20,0 36,0\" fill=\"none\" stroke=\"{symStroke}\" stroke-width=\"2\" stroke-linejoin=\"round\" />");
                break;
            case "capacitor":
                sb.AppendLine($"      <line x1=\"-36\" y1=\"0\" x2=\"-5\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"-5\" y1=\"-13\" x2=\"-5\" y2=\"13\" stroke=\"{symStroke}\" stroke-width=\"2.4\" />");
                sb.AppendLine($"      <line x1=\"5\" y1=\"-13\" x2=\"5\" y2=\"13\" stroke=\"{symStroke}\" stroke-width=\"2.4\" />");
                sb.AppendLine($"      <line x1=\"5\" y1=\"0\" x2=\"36\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                break;
            case "inductor":
                sb.AppendLine($"      <path d=\"M -36 0 L -20 0 A 5 5 0 0 1 -10 0 A 5 5 0 0 1 0 0 A 5 5 0 0 1 10 0 A 5 5 0 0 1 20 0 L 36 0\" fill=\"none\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                break;
            case "core":
                sb.AppendLine($"      <path d=\"M -36 0 L -20 0 A 5 5 0 0 1 -10 0 A 5 5 0 0 1 0 0 A 5 5 0 0 1 10 0 A 5 5 0 0 1 20 0 L 36 0\" fill=\"none\" stroke=\"#10b981\" stroke-width=\"2\" />");
                sb.AppendLine("      <line x1=\"-20\" y1=\"-11\" x2=\"20\" y2=\"-11\" stroke=\"#f59e0b\" stroke-width=\"2\" />");
                sb.AppendLine("      <line x1=\"-20\" y1=\"-15\" x2=\"20\" y2=\"-15\" stroke=\"#f59e0b\" stroke-width=\"2\" />");
                break;
            case "vsrc":
                sb.AppendLine($"      <line x1=\"-36\" y1=\"0\" x2=\"-16\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"16\" y1=\"0\" x2=\"36\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <circle cx=\"0\" cy=\"0\" r=\"16\" fill=\"{symFill}\" stroke=\"#38bdf8\" stroke-width=\"2\" />");
                sb.AppendLine($"      <text x=\"-7\" y=\"4\" text-anchor=\"middle\" fill=\"{symStroke}\" font-family=\"monospace\" font-size=\"12\" font-weight=\"bold\">+</text>");
                sb.AppendLine($"      <text x=\"7\" y=\"4\" text-anchor=\"middle\" fill=\"{textMuted}\" font-family=\"monospace\" font-size=\"12\" font-weight=\"bold\">-</text>");
                break;
            case "isrc":
                sb.AppendLine($"      <line x1=\"-36\" y1=\"0\" x2=\"-16\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"16\" y1=\"0\" x2=\"36\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <circle cx=\"0\" cy=\"0\" r=\"16\" fill=\"{symFill}\" stroke=\"#a855f7\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"-8\" y1=\"0\" x2=\"8\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <polyline points=\"3,-5 9,0 3,5\" fill=\"none\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                break;
            case "diode":
                sb.AppendLine($"      <line x1=\"-36\" y1=\"0\" x2=\"-10\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine("      <polygon points=\"-10,-11 -10,11 10,0\" fill=\"#1e293b\" stroke=\"#f43f5e\" stroke-width=\"2\" />");
                sb.AppendLine("      <line x1=\"10\" y1=\"-11\" x2=\"10\" y2=\"11\" stroke=\"#f43f5e\" stroke-width=\"2.4\" />");
                sb.AppendLine($"      <line x1=\"10\" y1=\"0\" x2=\"36\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                break;
            case "zener":
                sb.AppendLine($"      <line x1=\"-36\" y1=\"0\" x2=\"-10\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine("      <polygon points=\"-10,-11 -10,11 10,0\" fill=\"#1e293b\" stroke=\"#ec4899\" stroke-width=\"2\" />");
                sb.AppendLine("      <polyline points=\"15,-13 10,-10 10,10 5,13\" fill=\"none\" stroke=\"#ec4899\" stroke-width=\"2.4\" />");
                sb.AppendLine($"      <line x1=\"10\" y1=\"0\" x2=\"36\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                break;
            case "led":
            {
                var lc = isLedDetected ? detectedLedColor : "#ef4444";
                sb.AppendLine($"      <line x1=\"-36\" y1=\"0\" x2=\"-10\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <polygon points=\"-10,-11 -10,11 10,0\" fill=\"#1e293b\" stroke=\"{lc}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"10\" y1=\"-11\" x2=\"10\" y2=\"11\" stroke=\"{lc}\" stroke-width=\"2.4\" />");
                sb.AppendLine($"      <line x1=\"0\" y1=\"-10\" x2=\"8\" y2=\"-19\" stroke=\"{lc}\" stroke-width=\"1.6\" />");
                sb.AppendLine($"      <line x1=\"7\" y1=\"-7\" x2=\"15\" y2=\"-16\" stroke=\"{lc}\" stroke-width=\"1.6\" />");
                sb.AppendLine($"      <line x1=\"10\" y1=\"0\" x2=\"36\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                break;
            }
            case "schottky":
                sb.AppendLine($"      <line x1=\"-36\" y1=\"0\" x2=\"-10\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine("      <polygon points=\"-10,-11 -10,11 10,0\" fill=\"#1e293b\" stroke=\"#fb923c\" stroke-width=\"2\" />");
                sb.AppendLine("      <polyline points=\"15,-12 10,-12 10,12 5,12\" fill=\"none\" stroke=\"#fb923c\" stroke-width=\"2.2\" />");
                sb.AppendLine($"      <line x1=\"10\" y1=\"0\" x2=\"36\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                break;
            case "nmos":
            case "pmos":
            case "vdmos":
            case "pvdmos":
            {
                var isP = style is "pmos" or "pvdmos";
                var isVdmos = style is "vdmos" or "pvdmos";
                var accent = isP ? "#c084fc" : (isVdmos ? "#22d3ee" : "#38bdf8");
                sb.AppendLine($"      <line x1=\"-40\" y1=\"0\" x2=\"-12\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"-12\" y1=\"-14\" x2=\"-12\" y2=\"14\" stroke=\"{accent}\" stroke-width=\"2.2\" />");
                sb.AppendLine($"      <line x1=\"-5\" y1=\"-14\" x2=\"-5\" y2=\"14\" stroke=\"{accent}\" stroke-width=\"2\" stroke-dasharray=\"6 3\" />");
                sb.AppendLine($"      <polyline points=\"-5,-11 20,-11 20,-20\" fill=\"none\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <polyline points=\"-5,11 20,11 20,20\" fill=\"none\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                if (!isVdmos)
                {
                    sb.AppendLine($"      <line x1=\"-5\" y1=\"0\" x2=\"40\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"1.6\" />");
                }
                else
                {
                    sb.AppendLine($"      <polyline points=\"-5,0 10,0 10,11\" fill=\"none\" stroke=\"{symStroke}\" stroke-width=\"1.4\" />");
                    sb.AppendLine($"      <polygon points=\"15,5 25,5 20,-4\" fill=\"none\" stroke=\"{accent}\" stroke-width=\"1.4\" />");
                    sb.AppendLine($"      <line x1=\"15\" y1=\"-4\" x2=\"25\" y2=\"-4\" stroke=\"{accent}\" stroke-width=\"1.6\" />");
                    sb.AppendLine($"      <line x1=\"20\" y1=\"-11\" x2=\"20\" y2=\"11\" stroke=\"{symStroke}\" stroke-width=\"1.2\" />");
                }
                if (isP)
                {
                    sb.AppendLine($"      <circle cx=\"-16\" cy=\"0\" r=\"3.2\" fill=\"{symFill}\" stroke=\"{accent}\" stroke-width=\"1.6\" />");
                    sb.AppendLine($"      <polygon points=\"3,-4 10,0 3,4\" fill=\"{accent}\" />");
                }
                else
                {
                    sb.AppendLine($"      <polygon points=\"6,-4 -2,0 6,4\" fill=\"{accent}\" />");
                }
                break;
            }
            case "npn":
            case "pnp":
            {
                var accent = style == "pnp" ? "#f472b6" : "#34d399";
                sb.AppendLine($"      <line x1=\"-40\" y1=\"0\" x2=\"-10\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"-10\" y1=\"-15\" x2=\"-10\" y2=\"15\" stroke=\"{accent}\" stroke-width=\"2.8\" />");
                sb.AppendLine($"      <polyline points=\"-10,-6 20,-20\" fill=\"none\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <polyline points=\"-10,6 20,20\" fill=\"none\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                if (style == "npn")
                {
                    sb.AppendLine($"      <polygon points=\"7,10 15,17 4,17\" fill=\"{accent}\" />");
                }
                else
                {
                    sb.AppendLine($"      <polygon points=\"2,15 -6,8 5,8\" fill=\"{accent}\" />");
                }
                break;
            }
            case "jfet":
            case "mesfet":
            {
                var accent = style == "mesfet" ? "#38bdf8" : "#fbbf24";
                sb.AppendLine($"      <line x1=\"-40\" y1=\"0\" x2=\"-10\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"-6\" y1=\"-14\" x2=\"-6\" y2=\"14\" stroke=\"{accent}\" stroke-width=\"2.5\" />");
                sb.AppendLine($"      <polyline points=\"-6,-11 20,-11 20,-20\" fill=\"none\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <polyline points=\"-6,11 20,11 20,20\" fill=\"none\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                if (style == "mesfet")
                {
                    sb.AppendLine($"      <polyline points=\"-13,-9 -10,-9 -10,9 -7,9\" fill=\"none\" stroke=\"{accent}\" stroke-width=\"2\" />");
                }
                else
                {
                    sb.AppendLine($"      <polygon points=\"-15,-4 -7,0 -15,4\" fill=\"{accent}\" />");
                }
                break;
            }
            case "switch":
                sb.AppendLine("      <rect x=\"-22\" y=\"-20\" width=\"44\" height=\"40\" rx=\"4\" fill=\"#1e293b\" stroke=\"#a78bfa\" stroke-width=\"1.8\" />");
                sb.AppendLine($"      <line x1=\"-40\" y1=\"-20\" x2=\"-22\" y2=\"-12\" stroke=\"{symStroke}\" stroke-width=\"1.8\" />");
                sb.AppendLine($"      <line x1=\"-40\" y1=\"20\" x2=\"-22\" y2=\"12\" stroke=\"{symStroke}\" stroke-width=\"1.8\" />");
                sb.AppendLine($"      <line x1=\"40\" y1=\"-20\" x2=\"12\" y2=\"-12\" stroke=\"{symStroke}\" stroke-width=\"1.8\" />");
                sb.AppendLine($"      <line x1=\"40\" y1=\"20\" x2=\"12\" y2=\"12\" stroke=\"{symStroke}\" stroke-width=\"1.8\" />");
                sb.AppendLine("      <line x1=\"12\" y1=\"12\" x2=\"2\" y2=\"-10\" stroke=\"#a78bfa\" stroke-width=\"2.2\" />");
                sb.AppendLine($"      <text x=\"-12\" y=\"4\" text-anchor=\"middle\" fill=\"#c4b5fd\" font-family=\"monospace\" font-size=\"9\">SW</text>");
                break;
            case "toggle":
            {
                bool isClosed = comp.Parameters.GetValueOrDefault("closed", 1.0) >= 0.5;
                string swCol = isClosed ? "#22c55e" : "#f59e0b";
                double bladeY = isClosed ? 0.0 : -13.0;
                sb.AppendLine($"      <line x1=\"-36\" y1=\"0\" x2=\"-14\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"14\" y1=\"0\" x2=\"36\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <circle cx=\"-14\" cy=\"0\" r=\"3.2\" fill=\"{swCol}\" stroke=\"#0f172a\" stroke-width=\"1\" />");
                sb.AppendLine($"      <circle cx=\"14\" cy=\"0\" r=\"3.2\" fill=\"{(isClosed ? swCol : "#475569")}\" stroke=\"#0f172a\" stroke-width=\"1\" />");
                sb.AppendLine(FormattableString.Invariant(
                    $"      <line class=\"spice-toggle-blade\" x1=\"-14\" y1=\"0\" x2=\"13\" y2=\"{bladeY:F1}\" stroke=\"{swCol}\" stroke-width=\"3\" stroke-linecap=\"round\" />"));
                sb.AppendLine($"      <rect x=\"-12\" y=\"6\" width=\"24\" height=\"11\" rx=\"3\" fill=\"{(isClosed ? "#052e16" : "#451a03")}\" stroke=\"{swCol}\" stroke-width=\"0.9\" />");
                sb.AppendLine($"      <text class=\"spice-toggle-label\" x=\"0\" y=\"14\" text-anchor=\"middle\" fill=\"{swCol}\" font-family=\"monospace\" font-size=\"7.5\" font-weight=\"bold\">{(isClosed ? "ON" : "OFF")}</text>");
                break;
            }
            case "button":
            {
                bool isPressed = comp.Parameters.GetValueOrDefault("pressed", 0.0) >= 0.5;
                string btnCol = isPressed ? "#22c55e" : "#38bdf8";
                double barY = isPressed ? -3.0 : -11.0;
                double capY = isPressed ? -11.0 : -19.0;
                sb.AppendLine($"      <line x1=\"-36\" y1=\"0\" x2=\"-14\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"14\" y1=\"0\" x2=\"36\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <circle cx=\"-14\" cy=\"0\" r=\"3.2\" fill=\"{btnCol}\" stroke=\"#0f172a\" stroke-width=\"1\" />");
                sb.AppendLine($"      <circle cx=\"14\" cy=\"0\" r=\"3.2\" fill=\"{btnCol}\" stroke=\"#0f172a\" stroke-width=\"1\" />");
                sb.AppendLine(FormattableString.Invariant(
                    $"      <line class=\"spice-btn-bar\" x1=\"-15\" y1=\"{barY:F1}\" x2=\"15\" y2=\"{barY:F1}\" stroke=\"{btnCol}\" stroke-width=\"3\" stroke-linecap=\"round\" />"));
                sb.AppendLine(FormattableString.Invariant(
                    $"      <line class=\"spice-btn-stem\" x1=\"0\" y1=\"{barY:F1}\" x2=\"0\" y2=\"{capY:F1}\" stroke=\"{btnCol}\" stroke-width=\"2.2\" />"));
                sb.AppendLine(FormattableString.Invariant(
                    $"      <rect class=\"spice-btn-cap\" x=\"-10\" y=\"{capY - 5.0:F1}\" width=\"20\" height=\"6\" rx=\"2.5\" fill=\"{btnCol}\" stroke=\"#0f172a\" stroke-width=\"0.9\" />"));
                sb.AppendLine($"      <rect x=\"-16\" y=\"6\" width=\"32\" height=\"11\" rx=\"3\" fill=\"{(isPressed ? "#052e16" : "#0c4a6e")}\" stroke=\"{btnCol}\" stroke-width=\"0.9\" />");
                sb.AppendLine($"      <text class=\"spice-btn-label\" x=\"0\" y=\"14\" text-anchor=\"middle\" fill=\"{btnCol}\" font-family=\"monospace\" font-size=\"7.0\" font-weight=\"bold\">{(isPressed ? "PUSH" : "HOLD")}</text>");
                break;
            }
            case "pot":
            {
                double wiper = Math.Clamp(comp.Parameters.GetValueOrDefault("wiper", 0.5), 0.01, 0.99);
                double wx = -18.0 + 36.0 * (1.0 - wiper);
                sb.AppendLine($"      <polyline points=\"-36,0 -22,0 -18,-8 -10,8 -2,-8 6,8 14,-8 20,0 36,0\" fill=\"none\" stroke=\"{symStroke}\" stroke-width=\"2\" stroke-linejoin=\"round\" />");
                sb.AppendLine(FormattableString.Invariant(
                    $"      <line class=\"spice-pot-stem\" x1=\"0\" y1=\"-24\" x2=\"{wx:F1}\" y2=\"-13\" stroke=\"#38bdf8\" stroke-width=\"1.8\" />"));
                sb.AppendLine(FormattableString.Invariant(
                    $"      <polygon class=\"spice-pot-arrow\" points=\"{wx:F1},-7 {wx - 4.5:F1},-14 {wx + 4.5:F1},-14\" fill=\"#38bdf8\" />"));
                sb.AppendLine(FormattableString.Invariant(
                    $"      <circle class=\"spice-pot-knob\" cx=\"{wx:F1}\" cy=\"-15\" r=\"3.2\" fill=\"#e0f2fe\" stroke=\"#0284c7\" stroke-width=\"1.1\" />"));
                break;
            }
            case "spdt":
            {
                bool throwB = comp.Parameters.GetValueOrDefault("throw", 0.0) >= 0.5;
                double bladeY = throwB ? 18.0 : -18.0;
                string actCol = throwB ? "#f59e0b" : "#38bdf8";
                sb.AppendLine($"      <line x1=\"-40\" y1=\"0\" x2=\"-14\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"14\" y1=\"-20\" x2=\"40\" y2=\"-20\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"14\" y1=\"20\" x2=\"40\" y2=\"20\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine(FormattableString.Invariant(
                    $"      <circle cx=\"14\" cy=\"{(throwB ? 20.0 : -20.0):F0}\" r=\"6.2\" fill=\"{actCol}\" fill-opacity=\"0.24\" stroke=\"none\" />"));
                sb.AppendLine($"      <circle cx=\"-14\" cy=\"0\" r=\"3.1\" fill=\"{actCol}\" stroke=\"#0f172a\" stroke-width=\"1\" />");
                sb.AppendLine($"      <circle cx=\"14\" cy=\"-20\" r=\"3.1\" fill=\"{(throwB ? "#334155" : "#38bdf8")}\" stroke=\"#0f172a\" stroke-width=\"1\" />");
                sb.AppendLine($"      <circle cx=\"14\" cy=\"20\" r=\"3.1\" fill=\"{(throwB ? "#f59e0b" : "#334155")}\" stroke=\"#0f172a\" stroke-width=\"1\" />");
                sb.AppendLine(FormattableString.Invariant(
                    $"      <line class=\"spice-spdt-blade\" x1=\"-14\" y1=\"0\" x2=\"14\" y2=\"{bladeY:F0}\" stroke=\"{actCol}\" stroke-width=\"3\" stroke-linecap=\"round\" />"));
                sb.AppendLine($"      <text x=\"25\" y=\"-12\" text-anchor=\"middle\" fill=\"{(throwB ? textMuted : "#38bdf8")}\" font-family=\"monospace\" font-size=\"7.5\" font-weight=\"bold\">A</text>");
                sb.AppendLine($"      <text x=\"25\" y=\"16\" text-anchor=\"middle\" fill=\"{(throwB ? "#f59e0b" : textMuted)}\" font-family=\"monospace\" font-size=\"7.5\" font-weight=\"bold\">B</text>");
                break;
            }
            case "relay":
            {
                // Left coil (-40,-20..-40,20) + magnetic dashed coupling + right SPDT armature (c=40,0 no=40,-20 nc=40,20)
                sb.AppendLine($"      <rect x=\"-26\" y=\"-26\" width=\"52\" height=\"52\" rx=\"5\" fill=\"{symFill}\" stroke=\"{symBorder}\" stroke-width=\"1.4\" />");
                sb.AppendLine("      <rect class=\"spice-relay-coil-glow\" x=\"-24\" y=\"-22\" width=\"18\" height=\"44\" rx=\"3\" fill=\"#f59e0b\" opacity=\"0\" />");
                sb.AppendLine($"      <polyline points=\"-40,-20 -16,-20 -16,-14\" fill=\"none\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <polyline points=\"-40,20 -16,20 -16,14\" fill=\"none\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <path d=\"M -16 -14 A 4.6 4.6 0 0 1 -16 -4.6 A 4.6 4.6 0 0 1 -16 4.6 A 4.6 4.6 0 0 1 -16 14\" fill=\"none\" stroke=\"#f59e0b\" stroke-width=\"2.2\" />");
                sb.AppendLine("      <line x1=\"-7\" y1=\"-12\" x2=\"7\" y2=\"-12\" stroke=\"#64748b\" stroke-width=\"1.2\" stroke-dasharray=\"2 2\" />");
                sb.AppendLine("      <line x1=\"-7\" y1=\"0\" x2=\"7\" y2=\"0\" stroke=\"#64748b\" stroke-width=\"1.2\" stroke-dasharray=\"2 2\" />");
                sb.AppendLine("      <line x1=\"-7\" y1=\"12\" x2=\"7\" y2=\"12\" stroke=\"#64748b\" stroke-width=\"1.2\" stroke-dasharray=\"2 2\" />");
                sb.AppendLine($"      <line x1=\"40\" y1=\"-20\" x2=\"12\" y2=\"-20\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"40\" y1=\"20\" x2=\"12\" y2=\"20\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"40\" y1=\"0\" x2=\"22\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine("      <circle cx=\"12\" cy=\"-20\" r=\"2.6\" fill=\"#22c55e\" />");
                sb.AppendLine("      <circle cx=\"12\" cy=\"20\" r=\"2.6\" fill=\"#f59e0b\" />");
                sb.AppendLine("      <circle cx=\"22\" cy=\"0\" r=\"2.6\" fill=\"#cbd5e1\" />");
                sb.AppendLine("      <line class=\"spice-relay-blade\" x1=\"22\" y1=\"0\" x2=\"10\" y2=\"18\" stroke=\"#f59e0b\" stroke-width=\"2.8\" stroke-linecap=\"round\" />");
                sb.AppendLine($"      <text x=\"2\" y=\"-13\" text-anchor=\"middle\" fill=\"#22c55e\" font-family=\"monospace\" font-size=\"6.2\" font-weight=\"bold\">NO</text>");
                sb.AppendLine($"      <text x=\"2\" y=\"19\" text-anchor=\"middle\" fill=\"#f59e0b\" font-family=\"monospace\" font-size=\"6.2\" font-weight=\"bold\">NC</text>");
                break;
            }
            case "sevenseg":
            {
                // Sleek dark 7-segment display housing with beveled LED polygon bars a..g
                sb.AppendLine("      <rect x=\"-26\" y=\"-34\" width=\"52\" height=\"68\" rx=\"5\" fill=\"#090d16\" stroke=\"#334155\" stroke-width=\"1.6\" />");
                string[] pins = ["a", "b", "c", "d", "e", "f", "g"];
                for (int pi = 0; pi < pins.Length; pi++)
                {
                    double py = -30.0 + pi * 10.0;
                    sb.AppendLine(FormattableString.Invariant(
                        $"      <line x1=\"-40\" y1=\"{py:F0}\" x2=\"-26\" y2=\"{py:F0}\" stroke=\"{symStroke}\" stroke-width=\"1.4\" />"));
                    sb.AppendLine(FormattableString.Invariant(
                        $"      <text x=\"-22\" y=\"{py + 2.5:F1}\" fill=\"#64748b\" font-family=\"monospace\" font-size=\"6\">{pins[pi]}</text>"));
                }
                sb.AppendLine($"      <line x1=\"26\" y1=\"0\" x2=\"40\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"1.8\" />");
                sb.AppendLine("      <polygon class=\"spice-7seg-seg\" data-seg=\"a\" points=\"-7,-24 9,-24 12,-21 9,-18 -7,-18 -10,-21\" fill=\"#1e293b\" />");
                sb.AppendLine("      <polygon class=\"spice-7seg-seg\" data-seg=\"b\" points=\"10,-19 14,-16 14,-3 10,0 7,-3 7,-16\" fill=\"#1e293b\" />");
                sb.AppendLine("      <polygon class=\"spice-7seg-seg\" data-seg=\"c\" points=\"10,3 14,6 14,19 10,22 7,19 7,6\" fill=\"#1e293b\" />");
                sb.AppendLine("      <polygon class=\"spice-7seg-seg\" data-seg=\"d\" points=\"-7,20 9,20 12,23 9,26 -7,26 -10,23\" fill=\"#1e293b\" />");
                sb.AppendLine("      <polygon class=\"spice-7seg-seg\" data-seg=\"e\" points=\"-9,3 -6,6 -6,19 -9,22 -13,19 -13,6\" fill=\"#1e293b\" />");
                sb.AppendLine("      <polygon class=\"spice-7seg-seg\" data-seg=\"f\" points=\"-9,-19 -6,-16 -6,-3 -9,0 -13,-3 -13,-16\" fill=\"#1e293b\" />");
                sb.AppendLine("      <polygon class=\"spice-7seg-seg\" data-seg=\"g\" points=\"-7,-1.5 9,-1.5 12,1.5 9,4.5 -7,4.5 -10,1.5\" fill=\"#1e293b\" />");
                break;
            }
            case "fuse":
            {
                bool blown = comp.Parameters.GetValueOrDefault("blown", 0.0) >= 0.5;
                sb.AppendLine($"      <line x1=\"-30\" y1=\"0\" x2=\"-16\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"16\" y1=\"0\" x2=\"30\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine("      <rect class=\"spice-fuse-body\" x=\"-16\" y=\"-9\" width=\"32\" height=\"18\" rx=\"3\" fill=\"#0f172a\" stroke=\"#94a3b8\" stroke-width=\"1.6\" />");
                sb.AppendLine($"      <path class=\"spice-fuse-filament\" d=\"M -14 0 C -8 -9, -2 -9, 0 0 C 2 9, 8 9, 14 0\" fill=\"none\" stroke=\"{(blown ? "#ef4444" : "#fbbf24")}\" stroke-width=\"2\" stroke-dasharray=\"{(blown ? "4 5" : "none")}\" />");
                sb.AppendLine($"      <text class=\"spice-fuse-badge\" x=\"0\" y=\"-13\" text-anchor=\"middle\" fill=\"{(blown ? "#ef4444" : "#fbbf24")}\" font-family=\"monospace\" font-size=\"7\" font-weight=\"bold\">{(blown ? "BLOWN" : "FUSE")}</text>");
                break;
            }
            case "logic_in":
            {
                bool hi = comp.Parameters.GetValueOrDefault("state", 0.0) >= 0.5;
                string col = hi ? "#22c55e" : "#475569";
                sb.AppendLine($"      <line x1=\"14\" y1=\"0\" x2=\"30\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <rect class=\"spice-logic-in-box\" x=\"-18\" y=\"-14\" width=\"32\" height=\"28\" rx=\"5\" fill=\"#0f172a\" stroke=\"{col}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <text class=\"spice-logic-in-badge\" x=\"-2\" y=\"5\" text-anchor=\"middle\" fill=\"{(hi ? "#4ade80" : "#94a3b8")}\" font-family=\"monospace\" font-size=\"15\" font-weight=\"bold\">{(hi ? "1" : "0")}</text>");
                break;
            }
            case "logic_probe":
            {
                sb.AppendLine($"      <line x1=\"-30\" y1=\"0\" x2=\"-14\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine("      <circle class=\"spice-logic-probe-halo\" cx=\"2\" cy=\"0\" r=\"16\" fill=\"#22c55e\" opacity=\"0\" />");
                sb.AppendLine("      <circle class=\"spice-logic-probe-led\" cx=\"2\" cy=\"0\" r=\"13\" fill=\"#1e293b\" stroke=\"#64748b\" stroke-width=\"2\" />");
                sb.AppendLine("      <text class=\"spice-logic-probe-txt\" x=\"2\" y=\"5\" text-anchor=\"middle\" fill=\"#cbd5e1\" font-family=\"monospace\" font-size=\"13\" font-weight=\"bold\">?</text>");
                break;
            }
            case "gate":
            {
                int gt = (int)Math.Round(comp.Parameters.GetValueOrDefault("gate_type", 0.0));
                string gName = gt switch { 1 => "OR", 2 => "NAND", 3 => "NOR", 4 => "XOR", 5 => "XNOR", 6 => "NOT", _ => "AND" };
                sb.AppendLine($"      <line x1=\"-40\" y1=\"-15\" x2=\"-22\" y2=\"-15\" stroke=\"{symStroke}\" stroke-width=\"1.8\" />");
                sb.AppendLine($"      <line x1=\"-40\" y1=\"15\" x2=\"-22\" y2=\"15\" stroke=\"{symStroke}\" stroke-width=\"1.8\" />");
                sb.AppendLine($"      <line x1=\"24\" y1=\"0\" x2=\"40\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"1.8\" />");
                sb.AppendLine("      <rect class=\"spice-gate-body\" x=\"-22\" y=\"-22\" width=\"46\" height=\"44\" rx=\"6\" fill=\"#0f172a\" stroke=\"#38bdf8\" stroke-width=\"2\" />");
                if (gt is 2 or 3 or 5 or 6)
                {
                    sb.AppendLine("      <circle cx=\"27\" cy=\"0\" r=\"3.2\" fill=\"#0f172a\" stroke=\"#38bdf8\" stroke-width=\"1.6\" />");
                }
                sb.AppendLine($"      <text class=\"spice-gate-label\" x=\"1\" y=\"4\" text-anchor=\"middle\" fill=\"#7dd3fc\" font-family=\"monospace\" font-size=\"11\" font-weight=\"bold\">{gName}</text>");
                break;
            }
            case "cswitch":
                sb.AppendLine($"      <line x1=\"-36\" y1=\"0\" x2=\"-12\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"12\" y1=\"0\" x2=\"36\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine("      <circle cx=\"-12\" cy=\"0\" r=\"2.8\" fill=\"#a78bfa\" />");
                sb.AppendLine("      <circle cx=\"12\" cy=\"0\" r=\"2.8\" fill=\"#a78bfa\" />");
                sb.AppendLine("      <line x1=\"-10\" y1=\"-1\" x2=\"10\" y2=\"-11\" stroke=\"#a78bfa\" stroke-width=\"2.2\" />");
                sb.AppendLine($"      <text x=\"0\" y=\"14\" text-anchor=\"middle\" fill=\"#c4b5fd\" font-family=\"monospace\" font-size=\"8\">CSW</text>");
                break;
            case "opamp":
                sb.AppendLine("      <polygon points=\"-26,-22 -26,22 28,0\" fill=\"#1e293b\" stroke=\"#38bdf8\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"-40\" y1=\"-20\" x2=\"-26\" y2=\"-20\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"-40\" y1=\"20\" x2=\"-26\" y2=\"20\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"28\" y1=\"0\" x2=\"40\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <text x=\"-18\" y=\"-8\" fill=\"{symStroke}\" font-family=\"monospace\" font-size=\"11\" font-weight=\"bold\">+</text>");
                sb.AppendLine($"      <text x=\"-18\" y=\"13\" fill=\"{symStroke}\" font-family=\"monospace\" font-size=\"11\" font-weight=\"bold\">-</text>");
                break;
            case "vcvs":
            case "vccs":
                sb.AppendLine("      <polygon points=\"0,-18 22,0 0,18 -22,0\" fill=\"#1e293b\" stroke=\"#38bdf8\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"-40\" y1=\"-20\" x2=\"-12\" y2=\"-10\" stroke=\"{symStroke}\" stroke-width=\"1.6\" />");
                sb.AppendLine($"      <line x1=\"-40\" y1=\"20\" x2=\"-12\" y2=\"10\" stroke=\"{symStroke}\" stroke-width=\"1.6\" />");
                sb.AppendLine($"      <line x1=\"40\" y1=\"-20\" x2=\"12\" y2=\"-10\" stroke=\"{symStroke}\" stroke-width=\"1.6\" />");
                sb.AppendLine($"      <line x1=\"40\" y1=\"20\" x2=\"12\" y2=\"10\" stroke=\"{symStroke}\" stroke-width=\"1.6\" />");
                sb.AppendLine($"      <text x=\"0\" y=\"4\" text-anchor=\"middle\" fill=\"{symStroke}\" font-family=\"monospace\" font-size=\"10\" font-weight=\"bold\">{(style == "vcvs" ? "E" : "G")}</text>");
                break;
            case "tline":
            {
                // Coaxial lossless transmission-line cylinder symbol (p1/n1 left, p2/n2 right)
                sb.AppendLine($"      <line x1=\"-40\" y1=\"-20\" x2=\"-24\" y2=\"-20\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"-40\" y1=\"20\" x2=\"-24\" y2=\"20\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"24\" y1=\"-20\" x2=\"40\" y2=\"-20\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"24\" y1=\"20\" x2=\"40\" y2=\"20\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <rect x=\"-24\" y=\"-16\" width=\"48\" height=\"32\" rx=\"8\" fill=\"#0f172a\" stroke=\"#38bdf8\" stroke-width=\"2\" />");
                sb.AppendLine("      <ellipse cx=\"-24\" cy=\"0\" rx=\"5\" ry=\"16\" fill=\"#1e293b\" stroke=\"#38bdf8\" stroke-width=\"1.8\" />");
                sb.AppendLine("      <ellipse cx=\"24\" cy=\"0\" rx=\"5\" ry=\"16\" fill=\"none\" stroke=\"#38bdf8\" stroke-width=\"1.8\" />");
                sb.AppendLine($"      <line x1=\"-24\" y1=\"-20\" x2=\"-24\" y2=\"-16\" stroke=\"{symStroke}\" stroke-width=\"1.8\" />");
                sb.AppendLine($"      <line x1=\"-24\" y1=\"16\" x2=\"-24\" y2=\"20\" stroke=\"{symStroke}\" stroke-width=\"1.8\" />");
                sb.AppendLine($"      <line x1=\"24\" y1=\"-20\" x2=\"24\" y2=\"-16\" stroke=\"{symStroke}\" stroke-width=\"1.8\" />");
                sb.AppendLine($"      <line x1=\"24\" y1=\"16\" x2=\"24\" y2=\"20\" stroke=\"{symStroke}\" stroke-width=\"1.8\" />");
                sb.AppendLine("      <line x1=\"-24\" y1=\"0\" x2=\"24\" y2=\"0\" stroke=\"#7dd3fc\" stroke-width=\"1.4\" stroke-dasharray=\"3 2\" />");
                sb.AppendLine("      <text x=\"0\" y=\"-4\" text-anchor=\"middle\" fill=\"#7dd3fc\" font-family=\"monospace\" font-size=\"8.5\" font-weight=\"bold\">TLINE</text>");
                break;
            }
            case "rf_port":
            {
                // RF 50-ohm matched BNC/port diamond symbol (n left, p right)
                int pnum = (int)Math.Round(comp.Parameters.GetValueOrDefault("port_num", 1.0));
                sb.AppendLine($"      <line x1=\"-36\" y1=\"0\" x2=\"-18\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine($"      <line x1=\"18\" y1=\"0\" x2=\"36\" y2=\"0\" stroke=\"{symStroke}\" stroke-width=\"2\" />");
                sb.AppendLine("      <polygon points=\"-18,0 0,-18 18,0 0,18\" fill=\"#0f172a\" stroke=\"#f59e0b\" stroke-width=\"2\" />");
                sb.AppendLine($"      <text x=\"0\" y=\"-1\" text-anchor=\"middle\" fill=\"#fbbf24\" font-family=\"monospace\" font-size=\"8\" font-weight=\"bold\">P{pnum}</text>");
                sb.AppendLine("      <text x=\"0\" y=\"9\" text-anchor=\"middle\" fill=\"#94a3b8\" font-family=\"monospace\" font-size=\"6.2\">50&#937;</text>");
                break;
            }
            default:
            {
                // Sleek custom IC / Subcircuit block with labeled pins
                sb.AppendLine("      <rect x=\"-28\" y=\"-20\" width=\"56\" height=\"40\" rx=\"5\" fill=\"#172554\" stroke=\"#60a5fa\" stroke-width=\"2\" />");
                foreach (var (pinName, px, py) in localPins)
                {
                    var edgeX = px < 0 ? -28.0 : 28.0;
                    sb.AppendLine(FormattableString.Invariant(
                        $"      <line x1=\"{px:F1}\" y1=\"{py:F1}\" x2=\"{edgeX:F1}\" y2=\"{py:F1}\" stroke=\"{symStroke}\" stroke-width=\"1.8\" />"));
                    var tx = px < 0 ? -22.0 : 22.0;
                    var anchor = px < 0 ? "start" : "end";
                    sb.AppendLine(FormattableString.Invariant(
                        $"      <text x=\"{tx:F1}\" y=\"{py + 3.0:F1}\" text-anchor=\"{anchor}\" fill=\"#bfdbfe\" font-family=\"monospace\" font-size=\"8\">{EscapeXml(pinName)}</text>"));
                }
                if (!string.IsNullOrWhiteSpace(customPart?.CustomSvgPath))
                {
                    sb.AppendLine($"      <path d=\"{EscapeXml(customPart.CustomSvgPath)}\" fill=\"none\" stroke=\"#93c5fd\" stroke-width=\"1.5\" />");
                }
                break;
            }
        }
    }

    private static void AddAttachedModel(
        Dictionary<string, ModelDefinitionIr> models,
        AttachedModelDefinition attached)
    {
        if (string.IsNullOrWhiteSpace(attached.ModelName)) return;
        var modelType = attached.Kind switch
        {
            AttachedModelKind.Subcircuit => "SUBCKT",
            AttachedModelKind.Osdi => "OSDI",
            _ => "SPICE"
        };
        models[attached.ModelName] = new ModelDefinitionIr(
            Name: attached.ModelName,
            ModelType: modelType,
            Parameters: new Dictionary<string, double>(),
            OsdiLibraryPath: attached.OsdiLibraryPath,
            RawSpiceDefinition: attached.SpiceText);
    }

    private static void ValidateSheet(
        SchematicDocument document,
        SchematicSheet sheet,
        DeviceRegistry reg,
        ComponentLibraryStore? library,
        List<ErcDiagnostic> diagnostics,
        bool requireGround)
    {
        var compMap = new Dictionary<string, PlacedComponent>(StringComparer.OrdinalIgnoreCase);
        foreach (var comp in sheet.Components)
        {
            if (string.IsNullOrWhiteSpace(comp.InstanceId))
            {
                diagnostics.Add(new ErcDiagnostic(ErcSeverity.Error, "empty_instance_id", "PlacedComponent has empty InstanceId.", sheet.SheetId, X: comp.X, Y: comp.Y));
                continue;
            }
            if (!compMap.TryAdd(comp.InstanceId, comp))
            {
                diagnostics.Add(new ErcDiagnostic(ErcSeverity.Error, "duplicate_instance", $"Duplicate component '{comp.InstanceId}'.", sheet.SheetId, comp.InstanceId, comp.X, comp.Y));
            }
            bool isInteractiveMacro = comp.DeviceKindId is "spice.toggle" or "spice.pot" or "spice.button" or "spice.spdt" or "spice.relay" or "spice.sevenseg" or "spice.fuse" or "spice.logic_in" or "spice.logic_probe" or "spice.gate";
            if (!isInteractiveMacro && !reg.TryGet(comp.DeviceKindId, out _))
            {
                diagnostics.Add(new ErcDiagnostic(ErcSeverity.Error, "unknown_device_kind", $"Component '{comp.InstanceId}' uses unknown device kind '{comp.DeviceKindId}'.", sheet.SheetId, comp.InstanceId, comp.X, comp.Y));
            }
        }

        bool hasGround = false;
        var pinConnectivity = new Dictionary<(string Inst, string Pin), string>();

        foreach (var net in sheet.Nets)
        {
            var effectiveNet = net.IsGlobalGround || string.Equals(net.NetName, "0", StringComparison.Ordinal)
                ? "0"
                : net.NetName;
            if (effectiveNet == "0")
            {
                hasGround = true;
            }
            bool isSheetPort = sheet.Ports?.Any(p => string.Equals(p.Name, net.NetName, StringComparison.OrdinalIgnoreCase)) == true;
            if (net.ConnectedPins.Count < 2 && effectiveNet != "0" && !isSheetPort)
            {
                diagnostics.Add(new ErcDiagnostic(
                    ErcSeverity.Warning,
                    "dangling_net",
                    $"Net '{net.NetName}' has fewer than 2 connected pins.",
                    sheet.SheetId,
                    net.NetName));
            }

            foreach (var pinRef in net.ConnectedPins)
            {
                if (!compMap.TryGetValue(pinRef.InstanceId, out var targetComp))
                {
                    diagnostics.Add(new ErcDiagnostic(
                        ErcSeverity.Error,
                        "unknown_pin_target",
                        $"Net '{net.NetName}' references missing component '{pinRef.InstanceId}'.",
                        sheet.SheetId,
                        pinRef.InstanceId));
                    continue;
                }
                var key = (pinRef.InstanceId, pinRef.PinName);
                if (!pinConnectivity.TryAdd(key, effectiveNet))
                {
                    diagnostics.Add(new ErcDiagnostic(
                        ErcSeverity.Error,
                        "conflicting_net_connection",
                        $"Pin '{pinRef.InstanceId}.{pinRef.PinName}' is connected to multiple nets.",
                        sheet.SheetId,
                        pinRef.InstanceId,
                        targetComp.X,
                        targetComp.Y));
                }
            }
        }

        if (requireGround && !hasGround)
        {
            diagnostics.Add(new ErcDiagnostic(
                ErcSeverity.Error,
                "missing_ground",
                "Root schematic sheet must contain a global ground net ('0').",
                sheet.SheetId));
        }

        // Verify every required pin on every placed component is connected and no voltage source is shorted.
        foreach (var comp in sheet.Components)
        {
            IReadOnlyList<string> expectedPinNames;
            if (comp.DeviceKindId is "spice.toggle" or "spice.button")
            {
                expectedPinNames = ["p", "n"];
            }
            else if (comp.DeviceKindId == "spice.pot")
            {
                expectedPinNames = ["p", "n", "w"];
            }
            else if (comp.DeviceKindId == "spice.spdt")
            {
                expectedPinNames = ["c", "a", "b"];
            }
            else if (comp.DeviceKindId == "spice.relay")
            {
                expectedPinNames = ["cp", "cn", "c", "no", "nc"];
            }
            else if (comp.DeviceKindId == "spice.sevenseg")
            {
                expectedPinNames = ["a", "b", "c", "d", "e", "f", "g", "com"];
            }
            else if (comp.DeviceKindId == "spice.fuse")
            {
                expectedPinNames = ["p", "n"];
            }
            else if (comp.DeviceKindId == "spice.logic_in")
            {
                expectedPinNames = ["out"];
            }
            else if (comp.DeviceKindId == "spice.logic_probe")
            {
                expectedPinNames = ["in"];
            }
            else if (comp.DeviceKindId == "spice.gate")
            {
                expectedPinNames = ["a", "b", "y"];
            }
            else
            {
                if (!reg.TryGet(comp.DeviceKindId, out var desc) || desc is null) continue;
                var customPart = ResolveCustomPart(document, comp, library);
                expectedPinNames = customPart is { Pins.Count: > 0 } &&
                                   comp.DeviceKindId is "spice.subckt" or "spice.osdi"
                    ? customPart.Pins.Select(p => p.Name).ToList()
                    : desc.Pins.Select(p => p.Name).ToList();
            }

            var pins = new Dictionary<string, string>(StringComparer.Ordinal);
            foreach (var pinName in expectedPinNames)
            {
                if (pinConnectivity.TryGetValue((comp.InstanceId, pinName), out var netName))
                {
                    pins[pinName] = netName;
                }
                else
                {
                    diagnostics.Add(new ErcDiagnostic(
                        ErcSeverity.Error,
                        "unconnected_pin",
                        $"Component '{comp.InstanceId}' pin '{pinName}' is unconnected.",
                        sheet.SheetId,
                        comp.InstanceId,
                        comp.X,
                        comp.Y));
                }
            }

            if (string.Equals(comp.DeviceKindId, "spice.vsrc", StringComparison.Ordinal) &&
                pins.TryGetValue("p", out var vp) &&
                pins.TryGetValue("n", out var vn) &&
                string.Equals(vp, vn, StringComparison.Ordinal))
            {
                diagnostics.Add(new ErcDiagnostic(
                    ErcSeverity.Error,
                    "shorted_voltage_source",
                    $"Voltage source '{comp.InstanceId}' has both terminals shorted to net '{vp}'.",
                    sheet.SheetId,
                    comp.InstanceId,
                    comp.X,
                    comp.Y));
            }
        }
    }

    private static void EmitSheetInto(
        SchematicDocument document,
        SchematicSheet sheet,
        string prefix,
        HashSet<string> nodes,
        List<DeviceInstanceIr> devices,
        Dictionary<string, ModelDefinitionIr> models,
        List<string> directives,
        ComponentLibraryStore? library)
    {
        _ = prefix;
        var pinMap = new Dictionary<(string Inst, string Pin), string>();
        foreach (var net in sheet.Nets)
        {
            var effectiveNet = ResolveNetName(document, sheet, net);
            nodes.Add(effectiveNet);
            foreach (var p in net.ConnectedPins)
            {
                pinMap[(p.InstanceId, p.PinName)] = effectiveNet;
            }
        }

        if (sheet.Annotations is not null)
        {
            foreach (var ann in sheet.Annotations)
            {
                if (ann.IsSpiceDirective && !string.IsNullOrWhiteSpace(ann.Text))
                {
                    directives.Add(ann.Text.Trim());
                }
            }
        }

        foreach (var comp in sheet.Components)
        {
            var customPart = ResolveCustomPart(document, comp, library);
            if (customPart?.AttachedModel is not null)
            {
                AddAttachedModel(models, customPart.AttachedModel);
            }

            var conns = new Dictionary<string, string>(StringComparer.Ordinal);
            foreach (var ((inst, pin), netName) in pinMap)
            {
                if (string.Equals(inst, comp.InstanceId, StringComparison.Ordinal))
                {
                    conns[pin] = netName;
                }
            }

            var effectiveModelName = !string.IsNullOrWhiteSpace(comp.ModelName)
                ? comp.ModelName
                : customPart?.AttachedModel?.ModelName;

            IReadOnlyList<string>? pinOrder = customPart is { Pins.Count: > 0 } &&
                                              comp.DeviceKindId is "spice.subckt" or "spice.osdi"
                ? customPart.Pins.Select(p => p.Name).ToList()
                : null;

            var resolvedId = ResolveInstanceId(document, sheet, comp);
            var bypass = comp.BypassMode?.Trim().ToLowerInvariant();
            if (bypass == "open")
            {
                // Replace bypassed-open part with a 1 TOhm gigaresistor between its first two distinct pins
                // so any otherwise-isolated node stays numerically nonsingular while conducting < 1 pA.
                var pair = ResolvePrimaryBypassPinPair(conns);
                if (pair is not null)
                {
                    devices.Add(new DeviceInstanceIr(
                        Id: $"R__open_{resolvedId}",
                        KindId: "spice.resistor",
                        PinConnections: new Dictionary<string, string>(StringComparer.Ordinal)
                        {
                            ["p"] = pair.Value.NetA,
                            ["n"] = pair.Value.NetB
                        },
                        Parameters: new Dictionary<string, double>(StringComparer.Ordinal) { ["ohms"] = 1e12 }));
                }
                continue;
            }
            if (bypass == "short")
            {
                var pair = ResolvePrimaryBypassPinPair(conns);
                if (pair is not null)
                {
                    devices.Add(new DeviceInstanceIr(
                        Id: $"R__short_{resolvedId}",
                        KindId: "spice.resistor",
                        PinConnections: new Dictionary<string, string>(StringComparer.Ordinal)
                        {
                            ["p"] = pair.Value.NetA,
                            ["n"] = pair.Value.NetB
                        },
                        Parameters: new Dictionary<string, double>(StringComparer.Ordinal) { ["ohms"] = 1e-6 }));
                }
                continue;
            }

            if (comp.DeviceKindId == "spice.toggle")
            {
                bool closed = comp.Parameters.GetValueOrDefault("closed", 1.0) >= 0.5;
                double rOn = comp.Parameters.GetValueOrDefault("ron_ohms", 1e-3);
                double rOff = comp.Parameters.GetValueOrDefault("roff_ohms", 1e12);
                double ohms = closed ? Math.Max(1e-6, rOn) : Math.Max(1e6, rOff);
                var pair = ResolvePrimaryBypassPinPair(conns);
                if (pair is not null)
                {
                    devices.Add(new DeviceInstanceIr(
                        Id: $"R__sw_{resolvedId}",
                        KindId: "spice.resistor",
                        PinConnections: new Dictionary<string, string>(StringComparer.Ordinal)
                        {
                            ["p"] = pair.Value.NetA,
                            ["n"] = pair.Value.NetB
                        },
                        Parameters: new Dictionary<string, double>(StringComparer.Ordinal) { ["ohms"] = ohms }));
                }
                continue;
            }
            if (comp.DeviceKindId == "spice.button")
            {
                bool pressed = comp.Parameters.GetValueOrDefault("pressed", 0.0) >= 0.5;
                double rOn = comp.Parameters.GetValueOrDefault("ron_ohms", 1e-3);
                double rOff = comp.Parameters.GetValueOrDefault("roff_ohms", 1e12);
                double ohms = pressed ? Math.Max(1e-6, rOn) : Math.Max(1e6, rOff);
                var pair = ResolvePrimaryBypassPinPair(conns);
                if (pair is not null)
                {
                    devices.Add(new DeviceInstanceIr(
                        Id: $"R__btn_{resolvedId}",
                        KindId: "spice.resistor",
                        PinConnections: new Dictionary<string, string>(StringComparer.Ordinal)
                        {
                            ["p"] = pair.Value.NetA,
                            ["n"] = pair.Value.NetB
                        },
                        Parameters: new Dictionary<string, double>(StringComparer.Ordinal) { ["ohms"] = ohms }));
                }
                continue;
            }
            if (comp.DeviceKindId == "spice.pot")
            {
                double totalOhms = Math.Max(1.0, comp.Parameters.GetValueOrDefault("ohms", 10_000.0));
                double wiper = Math.Clamp(comp.Parameters.GetValueOrDefault("wiper", 0.5), 0.005, 0.995);
                string netP = conns.GetValueOrDefault("p", "0");
                string netN = conns.GetValueOrDefault("n", "0");
                string netW = conns.GetValueOrDefault("w", $"__pot_w_{resolvedId}");
                nodes.Add(netW);
                devices.Add(new DeviceInstanceIr(
                    Id: $"R__pota_{resolvedId}",
                    KindId: "spice.resistor",
                    PinConnections: new Dictionary<string, string>(StringComparer.Ordinal) { ["p"] = netP, ["n"] = netW },
                    Parameters: new Dictionary<string, double>(StringComparer.Ordinal) { ["ohms"] = totalOhms * (1.0 - wiper) }));
                devices.Add(new DeviceInstanceIr(
                    Id: $"R__potb_{resolvedId}",
                    KindId: "spice.resistor",
                    PinConnections: new Dictionary<string, string>(StringComparer.Ordinal) { ["p"] = netW, ["n"] = netN },
                    Parameters: new Dictionary<string, double>(StringComparer.Ordinal) { ["ohms"] = totalOhms * wiper }));
                continue;
            }
            if (comp.DeviceKindId == "spice.spdt")
            {
                bool throwB = comp.Parameters.GetValueOrDefault("throw", 0.0) >= 0.5;
                double rOn = Math.Max(1e-6, comp.Parameters.GetValueOrDefault("ron_ohms", 1e-3));
                double rOff = Math.Max(1e3, comp.Parameters.GetValueOrDefault("roff_ohms", 1e12));
                string netC = conns.GetValueOrDefault("c", "0");
                string netA = conns.GetValueOrDefault("a", "0");
                string netB = conns.GetValueOrDefault("b", "0");
                devices.Add(new DeviceInstanceIr(
                    Id: $"R__spdt_a_{resolvedId}",
                    KindId: "spice.resistor",
                    PinConnections: new Dictionary<string, string>(StringComparer.Ordinal) { ["p"] = netC, ["n"] = netA },
                    Parameters: new Dictionary<string, double>(StringComparer.Ordinal) { ["ohms"] = throwB ? rOff : rOn }));
                devices.Add(new DeviceInstanceIr(
                    Id: $"R__spdt_b_{resolvedId}",
                    KindId: "spice.resistor",
                    PinConnections: new Dictionary<string, string>(StringComparer.Ordinal) { ["p"] = netC, ["n"] = netB },
                    Parameters: new Dictionary<string, double>(StringComparer.Ordinal) { ["ohms"] = throwB ? rOn : rOff }));
                continue;
            }
            if (comp.DeviceKindId == "spice.relay")
            {
                double coilOhms = Math.Max(1.0, comp.Parameters.GetValueOrDefault("coil_ohms", 250.0));
                double coilH = Math.Max(1e-6, comp.Parameters.GetValueOrDefault("coil_henries", 5e-3));
                double vPull = Math.Max(0.5, comp.Parameters.GetValueOrDefault("v_pull", 3.5));
                double vHyst = Math.Max(0.05, comp.Parameters.GetValueOrDefault("v_hyst", 0.25));
                double rOn = Math.Max(1e-4, comp.Parameters.GetValueOrDefault("ron_ohms", 0.05));
                double rOff = Math.Max(1e4, comp.Parameters.GetValueOrDefault("roff_ohms", 1e9));
                string netCp = conns.GetValueOrDefault("cp", "0");
                string netCn = conns.GetValueOrDefault("cn", "0");
                string netC = conns.GetValueOrDefault("c", "0");
                string netNo = conns.GetValueOrDefault("no", "0");
                string netNc = conns.GetValueOrDefault("nc", "0");
                string mid = $"__rly_mid_{resolvedId}";
                nodes.Add(mid);
                devices.Add(new DeviceInstanceIr(
                    Id: $"R__rly_coil_{resolvedId}",
                    KindId: "spice.resistor",
                    PinConnections: new Dictionary<string, string>(StringComparer.Ordinal) { ["p"] = netCp, ["n"] = mid },
                    Parameters: new Dictionary<string, double>(StringComparer.Ordinal) { ["ohms"] = coilOhms }));
                devices.Add(new DeviceInstanceIr(
                    Id: $"L__rly_coil_{resolvedId}",
                    KindId: "spice.inductor",
                    PinConnections: new Dictionary<string, string>(StringComparer.Ordinal) { ["p"] = mid, ["n"] = netCn },
                    Parameters: new Dictionary<string, double>(StringComparer.Ordinal) { ["henries"] = coilH }));
                devices.Add(new DeviceInstanceIr(
                    Id: $"S__rly_no_{resolvedId}",
                    KindId: "spice.switch",
                    PinConnections: new Dictionary<string, string>(StringComparer.Ordinal)
                    {
                        ["p"] = netC, ["n"] = netNo, ["cp"] = netCp, ["cn"] = netCn
                    },
                    Parameters: new Dictionary<string, double>(StringComparer.Ordinal)
                    {
                        ["vt_volts"] = vPull, ["vh_volts"] = vHyst, ["ron_ohms"] = rOn, ["roff_ohms"] = rOff, ["hysteresis"] = 0.0
                    }));
                devices.Add(new DeviceInstanceIr(
                    Id: $"S__rly_nc_{resolvedId}",
                    KindId: "spice.switch",
                    PinConnections: new Dictionary<string, string>(StringComparer.Ordinal)
                    {
                        ["p"] = netC, ["n"] = netNc, ["cp"] = netCp, ["cn"] = netCn
                    },
                    Parameters: new Dictionary<string, double>(StringComparer.Ordinal)
                    {
                        ["vt_volts"] = vPull, ["vh_volts"] = vHyst, ["ron_ohms"] = rOff, ["roff_ohms"] = rOn, ["hysteresis"] = 0.0
                    }));
                continue;
            }
            if (comp.DeviceKindId == "spice.sevenseg")
            {
                double rSeg = Math.Max(10.0, comp.Parameters.GetValueOrDefault("r_seg_ohms", 220.0));
                double isA = Math.Max(1e-24, comp.Parameters.GetValueOrDefault("is_amps", 1e-18));
                double nEm = Math.Clamp(comp.Parameters.GetValueOrDefault("n_emission", 2.0), 0.5, 5.0);
                string netCom = conns.GetValueOrDefault("com", "0");
                string ledModel = $"LED_7SEG_{resolvedId}";
                foreach (string seg in new[] { "a", "b", "c", "d", "e", "f", "g" })
                {
                    string netSeg = conns.GetValueOrDefault(seg, "0");
                    string mid = $"__7s_m_{seg}_{resolvedId}";
                    nodes.Add(mid);
                    devices.Add(new DeviceInstanceIr(
                        Id: $"R__7s_{seg}_{resolvedId}",
                        KindId: "spice.resistor",
                        PinConnections: new Dictionary<string, string>(StringComparer.Ordinal) { ["p"] = netSeg, ["n"] = mid },
                        Parameters: new Dictionary<string, double>(StringComparer.Ordinal) { ["ohms"] = rSeg }));
                    devices.Add(new DeviceInstanceIr(
                        Id: $"D__7s_{seg}_{resolvedId}",
                        KindId: "spice.diode",
                        PinConnections: new Dictionary<string, string>(StringComparer.Ordinal) { ["p"] = mid, ["n"] = netCom },
                        Parameters: new Dictionary<string, double>(StringComparer.Ordinal) { ["is_amps"] = isA, ["n_emission"] = nEm },
                        ModelName: ledModel));
                }
                continue;
            }
            if (comp.DeviceKindId == "spice.fuse")
            {
                bool blown = comp.Parameters.GetValueOrDefault("blown", 0.0) >= 0.5;
                double rCold = Math.Max(1e-3, comp.Parameters.GetValueOrDefault("r_cold_ohms", 0.2));
                string netP = conns.GetValueOrDefault("p", "0");
                string netN = conns.GetValueOrDefault("n", "0");
                devices.Add(new DeviceInstanceIr(
                    Id: $"R__fuse_{resolvedId}",
                    KindId: "spice.resistor",
                    PinConnections: new Dictionary<string, string>(StringComparer.Ordinal) { ["p"] = netP, ["n"] = netN },
                    Parameters: new Dictionary<string, double>(StringComparer.Ordinal) { ["ohms"] = blown ? 1e9 : rCold }));
                continue;
            }
            if (comp.DeviceKindId == "spice.logic_in")
            {
                bool stateHi = comp.Parameters.GetValueOrDefault("state", 0.0) >= 0.5;
                double vHigh = Math.Max(0.1, comp.Parameters.GetValueOrDefault("v_high", 5.0));
                string netOut = conns.GetValueOrDefault("out", "0");
                devices.Add(new DeviceInstanceIr(
                    Id: $"V__lin_{resolvedId}",
                    KindId: "spice.vsrc",
                    PinConnections: new Dictionary<string, string>(StringComparer.Ordinal) { ["p"] = netOut, ["n"] = "0" },
                    Parameters: new Dictionary<string, double>(StringComparer.Ordinal) { ["dc_volts"] = stateHi ? vHigh : 0.0 }));
                continue;
            }
            if (comp.DeviceKindId == "spice.logic_probe")
            {
                double rIn = Math.Max(1e3, comp.Parameters.GetValueOrDefault("r_in_ohms", 10e6));
                string netIn = conns.GetValueOrDefault("in", "0");
                devices.Add(new DeviceInstanceIr(
                    Id: $"R__lprb_{resolvedId}",
                    KindId: "spice.resistor",
                    PinConnections: new Dictionary<string, string>(StringComparer.Ordinal) { ["p"] = netIn, ["n"] = "0" },
                    Parameters: new Dictionary<string, double>(StringComparer.Ordinal) { ["ohms"] = rIn }));
                continue;
            }
            if (comp.DeviceKindId == "spice.gate")
            {
                int gType = (int)Math.Round(comp.Parameters.GetValueOrDefault("gate_type", 0.0));
                double vdd = Math.Max(0.5, comp.Parameters.GetValueOrDefault("vdd", 5.0));
                double vTh = comp.Parameters.GetValueOrDefault("v_th", 0.5 * vdd);
                string netA = conns.GetValueOrDefault("a", "0");
                string netB = conns.GetValueOrDefault("b", "0");
                string netY = conns.GetValueOrDefault("y", "0");
                static string VRef(string n) => string.Equals(n, "0", StringComparison.Ordinal) ? "0" : $"v({n})";
                string sa = FormattableString.Invariant($"(0.5*(1+tanh(20*({VRef(netA)}-{vTh:G9}))))");
                string sb = FormattableString.Invariant($"(0.5*(1+tanh(20*({VRef(netB)}-{vTh:G9}))))");
                string logicExpr = gType switch
                {
                    1 => $"({sa}+{sb}-{sa}*{sb})",
                    2 => $"(1-{sa}*{sb})",
                    3 => $"(1-({sa}+{sb}-{sa}*{sb}))",
                    4 => $"({sa}+{sb}-2*{sa}*{sb})",
                    5 => $"(1-({sa}+{sb}-2*{sa}*{sb}))",
                    6 => $"(1-{sa})",
                    _ => $"({sa}*{sb})"
                };
                string fullExpr = FormattableString.Invariant($"{vdd:G9}*{logicExpr}");
                if (!string.Equals(netA, "0", StringComparison.Ordinal))
                {
                    devices.Add(new DeviceInstanceIr(
                        Id: $"R__gate_a_{resolvedId}",
                        KindId: "spice.resistor",
                        PinConnections: new Dictionary<string, string>(StringComparer.Ordinal) { ["p"] = netA, ["n"] = "0" },
                        Parameters: new Dictionary<string, double>(StringComparer.Ordinal) { ["ohms"] = 1e7 }));
                }
                if (!string.Equals(netB, "0", StringComparison.Ordinal))
                {
                    devices.Add(new DeviceInstanceIr(
                        Id: $"R__gate_b_{resolvedId}",
                        KindId: "spice.resistor",
                        PinConnections: new Dictionary<string, string>(StringComparer.Ordinal) { ["p"] = netB, ["n"] = "0" },
                        Parameters: new Dictionary<string, double>(StringComparer.Ordinal) { ["ohms"] = 1e7 }));
                }
                devices.Add(new DeviceInstanceIr(
                    Id: $"B__gate_{resolvedId}",
                    KindId: "spice.behavioral",
                    PinConnections: new Dictionary<string, string>(StringComparer.Ordinal) { ["p"] = netY, ["n"] = "0" },
                    Parameters: new Dictionary<string, double>(StringComparer.Ordinal) { ["mode"] = 0.0 },
                    BehavioralExpression: fullExpr));
                continue;
            }

            devices.Add(new DeviceInstanceIr(
                Id: resolvedId,
                KindId: comp.DeviceKindId,
                PinConnections: conns,
                Parameters: new Dictionary<string, double>(comp.Parameters, StringComparer.Ordinal),
                ModelName: effectiveModelName,
                PinOrder: pinOrder,
                ControlSourceId: comp.ControlSourceId));
        }
    }

    private static (string NetA, string NetB)? ResolvePrimaryBypassPinPair(IReadOnlyDictionary<string, string> conns)
    {
        if (conns.TryGetValue("p", out var p) && conns.TryGetValue("n", out var n)) return (p, n);
        if (conns.TryGetValue("d", out var d) && conns.TryGetValue("s", out var s)) return (d, s);
        if (conns.TryGetValue("c", out var c) && conns.TryGetValue("e", out var e)) return (c, e);
        if (conns.TryGetValue("in", out var inp) && conns.TryGetValue("out", out var outp)) return (inp, outp);
        var vals = conns.Values.ToList();
        return vals.Count >= 2 ? (vals[0], vals[1]) : null;
    }

    private static string EscapeXml(string s) =>
        s.Replace("&", "&amp;", StringComparison.Ordinal)
         .Replace("<", "&lt;", StringComparison.Ordinal)
         .Replace(">", "&gt;", StringComparison.Ordinal)
         .Replace("\"", "&quot;", StringComparison.Ordinal);
}
