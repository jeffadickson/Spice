using System.Globalization;
using System.Text;
using System.Text.RegularExpressions;
using System.Xml.Linq;

namespace Spice.Schematic;

/// <summary>
/// Structured result returned by external schematic importers (LTspice .asc, KiCad .kicad_sch,
/// EasyEDA Pro .esch, Altium Designer ASCII .SchDoc, and NI Multisim XML .ms14/.xml).
/// </summary>
public sealed record ExternalSchematicImportResult(
    string SourceFormat,
    SchematicDocument Document,
    int MappedComponentCount,
    int NetCount,
    int DirectiveCount,
    IReadOnlyList<string> UnmappedSymbols,
    IReadOnlyList<string> Warnings);

/// <summary>
/// Clean-room importers converting LTspice (.asc), KiCad (.kicad_sch), EasyEDA Pro (.esch),
/// Altium Designer ASCII (.SchDoc), and NI Multisim XML (.ms14/.xml) schematic files
/// into native versioned <see cref="SchematicDocument"/> instances with connected nets,
/// directives, and structured import reports.
/// </summary>
public static partial class ExternalSchematicImporters
{
    public static ExternalSchematicImportResult ImportAuto(string fileName, string content)
    {
        if (string.IsNullOrWhiteSpace(content))
            throw new InvalidDataException("Schematic file content is empty.");

        string ext = Path.GetExtension(fileName ?? string.Empty).ToLowerInvariant();
        string trimmed = content.TrimStart();
        if (ext == ".asc" || trimmed.StartsWith("Version 4", StringComparison.OrdinalIgnoreCase))
        {
            return ImportLtspiceAsc(content, Path.GetFileNameWithoutExtension(fileName ?? "ltspice_import"));
        }
        if (ext == ".kicad_sch" || trimmed.StartsWith("(kicad_sch", StringComparison.Ordinal))
        {
            return ImportKicadSch(content, Path.GetFileNameWithoutExtension(fileName ?? "kicad_import"));
        }
        if (ext is ".esch" or ".epro" ||
            trimmed.StartsWith("[\"DOCTYPE\",\"SCH\"", StringComparison.OrdinalIgnoreCase) ||
            (trimmed.StartsWith('[') && content.Contains("\"COMPONENT\"", StringComparison.Ordinal)))
        {
            return ImportEasyEdaPro(content, Path.GetFileNameWithoutExtension(fileName ?? "easyeda_import"));
        }
        if (ext == ".schdoc" ||
            trimmed.Contains("|RECORD=", StringComparison.OrdinalIgnoreCase) ||
            trimmed.Contains("HEADER=Protel for Windows", StringComparison.OrdinalIgnoreCase))
        {
            return ImportAltiumSchDoc(content, Path.GetFileNameWithoutExtension(fileName ?? "altium_import"));
        }
        if (ext is ".ms14" or ".ms13" or ".ms12" or ".xml" || trimmed.StartsWith('<'))
        {
            return ImportMultisimXml(content, Path.GetFileNameWithoutExtension(fileName ?? "multisim_import"));
        }
        throw new NotSupportedException(
            $"Unsupported schematic format '{ext}'. Supported external schematic formats: .asc (LTspice), .kicad_sch (KiCad), .esch (EasyEDA Pro), .SchDoc (Altium ASCII), .ms14/.xml (NI Multisim).");
    }

    /// <summary>
    /// Clean-room parser for EasyEDA Pro line-delimited JSON schematic (.esch) documents.
    /// Reads WIRE, NETFLAG/NETLABEL, COMPONENT, ATTR (Designator/Value/Name), and PIN records.
    /// </summary>
    public static ExternalSchematicImportResult ImportEasyEdaPro(string eschText, string schematicName = "EasyEDA Pro Import")
    {
        ArgumentNullException.ThrowIfNull(eschText);

        var wires = new List<(int X1, int Y1, int X2, int Y2)>();
        var labels = new List<(int X, int Y, string Name)>();
        var compPos = new Dictionary<string, (double X, double Y, int Rot, string LibName)>(StringComparer.Ordinal);
        var compAttrs = new Dictionary<string, Dictionary<string, string>>(StringComparer.Ordinal);
        var compPins = new Dictionary<string, List<(string PinName, int X, int Y)>>(StringComparer.Ordinal);
        var annotations = new List<SheetAnnotation>();
        var warnings = new List<string>();
        var unmapped = new List<string>();
        int annIdx = 1;

        static int G(double v) => (int)Math.Round(v);

        foreach (var rawLine in eschText.Replace("\r\n", "\n", StringComparison.Ordinal).Split('\n'))
        {
            string line = rawLine.Trim();
            if (!line.StartsWith('[')) continue;
            try
            {
                using var jdoc = System.Text.Json.JsonDocument.Parse(line);
                var arr = jdoc.RootElement;
                if (arr.ValueKind != System.Text.Json.JsonValueKind.Array || arr.GetArrayLength() < 2) continue;
                string recType = arr[0].GetString() ?? "";

                if (recType == "WIRE" && arr.GetArrayLength() >= 3)
                {
                    // ["WIRE", "e1", [[x1,y1,x2,y2], ...]] or ["WIRE", "e1", [x1,y1,x2,y2]]
                    var pts = arr[2];
                    if (pts.ValueKind == System.Text.Json.JsonValueKind.Array && pts.GetArrayLength() > 0)
                    {
                        if (pts[0].ValueKind == System.Text.Json.JsonValueKind.Array)
                        {
                            foreach (var seg in pts.EnumerateArray())
                            {
                                if (seg.GetArrayLength() >= 4)
                                    wires.Add((G(seg[0].GetDouble()), G(seg[1].GetDouble()), G(seg[2].GetDouble()), G(seg[3].GetDouble())));
                            }
                        }
                        else if (pts.GetArrayLength() >= 4)
                        {
                            for (int i = 0; i + 3 < pts.GetArrayLength(); i += 2)
                                wires.Add((G(pts[i].GetDouble()), G(pts[i + 1].GetDouble()), G(pts[i + 2].GetDouble()), G(pts[i + 3].GetDouble())));
                        }
                    }
                }
                else if (recType is "COMPONENT" or "PART" && arr.GetArrayLength() >= 5)
                {
                    string eid = arr[1].GetString() ?? "";
                    string lib = arr[2].GetString() ?? "";
                    double cx = arr[3].GetDouble();
                    double cy = arr[4].GetDouble();
                    int rot = arr.GetArrayLength() >= 6 && arr[5].ValueKind == System.Text.Json.JsonValueKind.Number
                        ? (int)Math.Round(arr[5].GetDouble())
                        : 0;
                    compPos[eid] = (cx, cy, rot, lib);
                    compAttrs.TryAdd(eid, new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase));
                    compPins.TryAdd(eid, []);
                }
                else if (recType == "ATTR" && arr.GetArrayLength() >= 5)
                {
                    string parentId = arr[2].GetString() ?? "";
                    string key = arr[3].GetString() ?? "";
                    string val = arr[4].ValueKind == System.Text.Json.JsonValueKind.String
                        ? (arr[4].GetString() ?? "")
                        : arr[4].ToString();
                    if (!string.IsNullOrWhiteSpace(parentId))
                    {
                        if (!compAttrs.TryGetValue(parentId, out var dict))
                        {
                            dict = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
                            compAttrs[parentId] = dict;
                        }
                        dict[key] = val;
                    }
                }
                else if (recType == "PIN" && arr.GetArrayLength() >= 6)
                {
                    string parentId = arr[2].GetString() ?? "";
                    string pinName = arr[3].GetString() ?? "1";
                    int px = G(arr[4].GetDouble());
                    int py = G(arr[5].GetDouble());
                    if (!compPins.TryGetValue(parentId, out var list))
                    {
                        list = [];
                        compPins[parentId] = list;
                    }
                    list.Add((pinName, px, py));
                }
                else if (recType is "NETFLAG" or "NETLABEL" && arr.GetArrayLength() >= 5)
                {
                    string netName = arr[2].GetString() ?? "0";
                    int nx = G(arr[3].GetDouble());
                    int ny = G(arr[4].GetDouble());
                    if (netName.Equals("GND", StringComparison.OrdinalIgnoreCase) || netName.Equals("AGND", StringComparison.OrdinalIgnoreCase))
                        netName = "0";
                    labels.Add((nx, ny, netName));
                }
                else if (recType == "TEXT" && arr.GetArrayLength() >= 5)
                {
                    string txt = arr[2].GetString() ?? "";
                    double tx = arr[3].GetDouble();
                    double ty = arr[4].GetDouble();
                    if (!string.IsNullOrWhiteSpace(txt))
                    {
                        annotations.Add(new SheetAnnotation($"ann_{annIdx++}", tx, ty, txt, IsSpiceDirective: txt.TrimStart().StartsWith('.')));
                    }
                }
            }
            catch
            {
                warnings.Add($"Skipped malformed EasyEDA Pro record: {line[..Math.Min(60, line.Length)]}");
            }
        }

        var uf = new PointUnionFind();
        foreach (var w in wires) uf.Union((w.X1, w.Y1), (w.X2, w.Y2));
        foreach (var w1 in wires)
        {
            foreach (var w2 in wires)
            {
                if (PointOnOrthoSegment(w1.X1, w1.Y1, w2.X1, w2.Y1, w2.X2, w2.Y2, tol: 2))
                    uf.Union((w1.X1, w1.Y1), (w2.X1, w2.Y1));
                if (PointOnOrthoSegment(w1.X2, w1.Y2, w2.X1, w2.Y1, w2.X2, w2.Y2, tol: 2))
                    uf.Union((w1.X2, w1.Y2), (w2.X1, w2.Y1));
            }
        }
        foreach (var (lx, ly, _) in labels)
        {
            foreach (var w in wires)
            {
                if (PointOnOrthoSegment(lx, ly, w.X1, w.Y1, w.X2, w.Y2, tol: 3))
                    uf.Union((lx, ly), (w.X1, w.Y1));
            }
        }

        var components = new List<PlacedComponent>();
        var pinLocations = new List<(PinRef Pin, (int X, int Y) Pt)>();
        int autoIdx = 1;

        foreach (var (eid, pos) in compPos)
        {
            compAttrs.TryGetValue(eid, out var attrs);
            attrs ??= new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            string des = attrs.TryGetValue("Designator", out var d1) && !string.IsNullOrWhiteSpace(d1)
                ? d1
                : (attrs.TryGetValue("Name", out var d2) && !string.IsNullOrWhiteSpace(d2) ? d2 : $"U{autoIdx++}");
            string val = attrs.TryGetValue("Value", out var v1) ? v1 : (attrs.TryGetValue("SpiceValue", out var v2) ? v2 : "");
            string upper = $"{pos.LibName} {des}".ToUpperInvariant();

            if (upper.Contains("GND") || upper.Contains("POWER:GND"))
            {
                labels.Add((G(pos.X), G(pos.Y), "0"));
                continue;
            }

            PlacedComponent? comp = null;
            string[] pinRoles = ["p", "n"];
            if (des.StartsWith('R') || upper.Contains("RES"))
            {
                double ohms = TryParseSpiceNumber(val, out var r) && r > 0 ? r : 1000.0;
                comp = new PlacedComponent(des, "spice.resistor", pos.X, pos.Y, pos.Rot, new Dictionary<string, double> { ["ohms"] = ohms }, DisplayValue: val);
            }
            else if (des.StartsWith('C') || upper.Contains("CAP"))
            {
                double farads = TryParseSpiceNumber(val, out var c) && c > 0 ? c : 1e-6;
                comp = new PlacedComponent(des, "spice.capacitor", pos.X, pos.Y, pos.Rot, new Dictionary<string, double> { ["farads"] = farads }, DisplayValue: val);
            }
            else if (des.StartsWith('L') || upper.Contains("IND"))
            {
                double h = TryParseSpiceNumber(val, out var l) && l > 0 ? l : 1e-3;
                comp = new PlacedComponent(des, "spice.inductor", pos.X, pos.Y, pos.Rot, new Dictionary<string, double> { ["henries"] = h }, DisplayValue: val);
            }
            else if (des.StartsWith('V') || upper.Contains("VSRC") || upper.Contains("VOLTAGE"))
            {
                double dc = TryParseSpiceNumber(val, out var vdc) ? vdc : 5.0;
                comp = new PlacedComponent(des, "spice.vsrc", pos.X, pos.Y, pos.Rot, new Dictionary<string, double> { ["dc_volts"] = dc }, DisplayValue: val);
            }
            else if (des.StartsWith('I') || upper.Contains("ISRC"))
            {
                double dc = TryParseSpiceNumber(val, out var idc) ? idc : 1e-3;
                comp = new PlacedComponent(des, "spice.isrc", pos.X, pos.Y, pos.Rot, new Dictionary<string, double> { ["dc_amps"] = dc }, DisplayValue: val);
            }
            else if (des.StartsWith('D') || upper.Contains("DIODE") || upper.Contains("LED"))
            {
                comp = new PlacedComponent(des, "spice.diode", pos.X, pos.Y, pos.Rot, new Dictionary<string, double> { ["is_amps"] = 1e-14, ["n_emission"] = 1.0 }, ModelName: string.IsNullOrWhiteSpace(val) ? null : val, DisplayValue: val);
            }
            else if (des.StartsWith('Q') || upper.Contains("NPN") || upper.Contains("PNP"))
            {
                bool isPnp = upper.Contains("PNP");
                pinRoles = ["c", "b", "e"];
                comp = new PlacedComponent(des, isPnp ? "spice.pnp" : "spice.npn", pos.X, pos.Y, pos.Rot, new Dictionary<string, double> { ["bf"] = 100.0, ["is_amps"] = 1e-16 }, ModelName: string.IsNullOrWhiteSpace(val) ? null : val, DisplayValue: val);
            }
            else if (des.StartsWith('M') || upper.Contains("NMOS") || upper.Contains("PMOS"))
            {
                bool isPmos = upper.Contains("PMOS");
                pinRoles = ["d", "g", "s", "b"];
                comp = new PlacedComponent(des, isPmos ? "spice.pmos" : "spice.nmos", pos.X, pos.Y, pos.Rot, new Dictionary<string, double> { ["vth0_volts"] = 0.7, ["kp_a_per_v2"] = 1e-3, ["w_m"] = 10e-6, ["l_m"] = 1e-6 }, ModelName: string.IsNullOrWhiteSpace(val) ? null : val, DisplayValue: val);
            }
            else
            {
                unmapped.Add(pos.LibName);
                warnings.Add($"EasyEDA Pro symbol '{pos.LibName}' ({des}) was not mapped to a built-in primitive.");
                continue;
            }

            components.Add(comp);
            var explicitPins = compPins.TryGetValue(eid, out var pl) && pl.Count > 0
                ? pl
                : [
                    (pinRoles[0], G(pos.X), G(pos.Y - 20)),
                    (pinRoles.Length > 1 ? pinRoles[1] : "n", G(pos.X), G(pos.Y + 20))
                  ];
            for (int pi = 0; pi < explicitPins.Count; ++pi)
            {
                string role = pi < pinRoles.Length ? pinRoles[pi] : explicitPins[pi].PinName;
                var pt = (explicitPins[pi].X, explicitPins[pi].Y);
                foreach (var w in wires)
                {
                    if (PointOnOrthoSegment(pt.Item1, pt.Item2, w.X1, w.Y1, w.X2, w.Y2, tol: 3))
                        uf.Union(pt, (w.X1, w.Y1));
                }
                foreach (var l in labels)
                {
                    if (Math.Abs(l.X - pt.Item1) <= 3 && Math.Abs(l.Y - pt.Item2) <= 3)
                        uf.Union(pt, (l.X, l.Y));
                }
                pinLocations.Add((new PinRef(comp.InstanceId, role), pt));
            }
        }

        var nets = BuildWireNets(uf, labels, pinLocations, wires, scale: 1.0);
        var sheet = new SchematicSheet("root", schematicName, components, nets, annotations);
        var doc = new SchematicDocument(
            SchemaVersion: "2.1",
            Name: schematicName,
            RootSheet: sheet,
            Metadata: new SchematicMetadata(Description: "Imported from EasyEDA Pro .esch"));

        return new ExternalSchematicImportResult(
            SourceFormat: "easyeda.pro",
            Document: doc,
            MappedComponentCount: components.Count,
            NetCount: nets.Count,
            DirectiveCount: annotations.Count(a => a.IsSpiceDirective),
            UnmappedSymbols: unmapped,
            Warnings: warnings);
    }

    /// <summary>
    /// Parses an LTspice Version 4 ASCII schematic (.asc) into a native <see cref="SchematicDocument"/>.
    /// Maps WIRE connectivity + FLAG net labels + SYMBOL instances + SYMATTR values + TEXT directives.
    /// </summary>
    public static ExternalSchematicImportResult ImportLtspiceAsc(string ascText, string schematicName = "LTspice Import")
    {
        ArgumentNullException.ThrowIfNull(ascText);

        var wires = new List<(int X1, int Y1, int X2, int Y2)>();
        var flags = new List<(int X, int Y, string Name)>();
        var rawSymbols = new List<LtspiceRawSymbol>();
        var annotations = new List<SheetAnnotation>();
        var warnings = new List<string>();
        var unmapped = new List<string>();

        LtspiceRawSymbol? currentSym = null;
        int annIdx = 1;

        foreach (var rawLine in ascText.Replace("\r\n", "\n", StringComparison.Ordinal).Split('\n'))
        {
            string line = rawLine.Trim();
            if (line.Length == 0) continue;

            if (line.StartsWith("WIRE ", StringComparison.OrdinalIgnoreCase))
            {
                var p = line.Split(' ', StringSplitOptions.RemoveEmptyEntries);
                if (p.Length >= 5 &&
                    int.TryParse(p[1], NumberStyles.Integer, CultureInfo.InvariantCulture, out int x1) &&
                    int.TryParse(p[2], NumberStyles.Integer, CultureInfo.InvariantCulture, out int y1) &&
                    int.TryParse(p[3], NumberStyles.Integer, CultureInfo.InvariantCulture, out int x2) &&
                    int.TryParse(p[4], NumberStyles.Integer, CultureInfo.InvariantCulture, out int y2))
                {
                    wires.Add((x1, y1, x2, y2));
                }
            }
            else if (line.StartsWith("FLAG ", StringComparison.OrdinalIgnoreCase))
            {
                var p = line.Split(' ', 4, StringSplitOptions.RemoveEmptyEntries);
                if (p.Length >= 4 &&
                    int.TryParse(p[1], NumberStyles.Integer, CultureInfo.InvariantCulture, out int x) &&
                    int.TryParse(p[2], NumberStyles.Integer, CultureInfo.InvariantCulture, out int y))
                {
                    flags.Add((x, y, p[3].Trim()));
                }
            }
            else if (line.StartsWith("SYMBOL ", StringComparison.OrdinalIgnoreCase))
            {
                var p = line.Split(' ', StringSplitOptions.RemoveEmptyEntries);
                if (p.Length >= 5 &&
                    int.TryParse(p[2], NumberStyles.Integer, CultureInfo.InvariantCulture, out int x) &&
                    int.TryParse(p[3], NumberStyles.Integer, CultureInfo.InvariantCulture, out int y))
                {
                    currentSym = new LtspiceRawSymbol(p[1], x, y, p[4]);
                    rawSymbols.Add(currentSym);
                }
            }
            else if (line.StartsWith("SYMATTR ", StringComparison.OrdinalIgnoreCase) && currentSym is not null)
            {
                var p = line.Split(' ', 3, StringSplitOptions.RemoveEmptyEntries);
                if (p.Length >= 3)
                {
                    currentSym.Attributes[p[1]] = p[2].Trim();
                }
            }
            else if (line.StartsWith("TEXT ", StringComparison.OrdinalIgnoreCase))
            {
                var p = line.Split(' ', 6, StringSplitOptions.RemoveEmptyEntries);
                if (p.Length >= 6 &&
                    int.TryParse(p[1], NumberStyles.Integer, CultureInfo.InvariantCulture, out int tx) &&
                    int.TryParse(p[2], NumberStyles.Integer, CultureInfo.InvariantCulture, out int ty))
                {
                    string txt = p[5].Trim();
                    bool isDirective = txt.StartsWith('!');
                    string cleaned = (isDirective || txt.StartsWith(';')) ? txt[1..].Trim() : txt;
                    annotations.Add(new SheetAnnotation(
                        $"ann_{annIdx++}",
                        tx * 0.5,
                        ty * 0.5,
                        cleaned.Replace("\\n", "\n", StringComparison.Ordinal),
                        IsSpiceDirective: isDirective));
                }
            }
        }

        // Union-find connectivity over LTspice grid endpoints (including T-junctions on orthogonal segments).
        var uf = new PointUnionFind();
        foreach (var (x1, y1, x2, y2) in wires)
        {
            uf.Union((x1, y1), (x2, y2));
        }

        // Snap flags and T-junctions onto existing wire segments.
        foreach (var (fx, fy, _) in flags)
        {
            foreach (var w in wires)
            {
                if (PointOnOrthoSegment(fx, fy, w.X1, w.Y1, w.X2, w.Y2))
                {
                    uf.Union((fx, fy), (w.X1, w.Y1));
                }
            }
        }
        foreach (var w1 in wires)
        {
            foreach (var w2 in wires)
            {
                if (PointOnOrthoSegment(w1.X1, w1.Y1, w2.X1, w2.Y1, w2.X2, w2.Y2))
                    uf.Union((w1.X1, w1.Y1), (w2.X1, w2.Y1));
                if (PointOnOrthoSegment(w1.X2, w1.Y2, w2.X1, w2.Y1, w2.X2, w2.Y2))
                    uf.Union((w1.X2, w1.Y2), (w2.X1, w2.Y1));
            }
        }

        var components = new List<PlacedComponent>();
        var pinLocations = new List<(PinRef Pin, (int X, int Y) Pt)>();
        int autoIdx = 1;

        foreach (var sym in rawSymbols)
        {
            var mapped = MapLtspiceSymbol(sym, autoIdx++, warnings, unmapped);
            if (mapped is null) continue;
            components.Add(mapped.Value.Component);
            foreach (var (pinName, dx, dy) in mapped.Value.LocalPinOffsets)
            {
                var (rx, ry) = TransformLtspiceOffset(dx, dy, sym.Orientation);
                var pt = (sym.X + rx, sym.Y + ry);
                // Connect pin point to any wire passing through it (within 4 LTspice units).
                foreach (var w in wires)
                {
                    if (PointOnOrthoSegment(pt.Item1, pt.Item2, w.X1, w.Y1, w.X2, w.Y2, tol: 4))
                    {
                        uf.Union(pt, (w.X1, w.Y1));
                    }
                }
                foreach (var f in flags)
                {
                    if (Math.Abs(f.X - pt.Item1) <= 4 && Math.Abs(f.Y - pt.Item2) <= 4)
                    {
                        uf.Union(pt, (f.X, f.Y));
                    }
                }
                pinLocations.Add((new PinRef(mapped.Value.Component.InstanceId, pinName), pt));
            }
        }

        var nets = BuildWireNets(uf, flags, pinLocations, wires, scale: 0.5);
        var sheet = new SchematicSheet("root", schematicName, components, nets, annotations);
        var doc = new SchematicDocument(
            SchemaVersion: "2.1",
            Name: schematicName,
            RootSheet: sheet,
            Metadata: new SchematicMetadata(Description: "Imported from LTspice .asc"));

        return new ExternalSchematicImportResult(
            SourceFormat: "ltspice.asc",
            Document: doc,
            MappedComponentCount: components.Count,
            NetCount: nets.Count,
            DirectiveCount: annotations.Count(a => a.IsSpiceDirective),
            UnmappedSymbols: unmapped,
            Warnings: warnings);
    }

    /// <summary>
    /// Parses a KiCad 6/7/8/9 S-expression schematic (.kicad_sch) into a native <see cref="SchematicDocument"/>.
    /// </summary>
    public static ExternalSchematicImportResult ImportKicadSch(string kicadSchText, string schematicName = "KiCad Import")
    {
        ArgumentNullException.ThrowIfNull(kicadSchText);
        var root = ParseSExpr(kicadSchText);
        if (root.Children.Count == 0 || !string.Equals(root.Head, "kicad_sch", StringComparison.Ordinal))
        {
            throw new InvalidDataException("Input is not a valid KiCad S-expression (.kicad_sch) document.");
        }

        var wires = new List<(int X1, int Y1, int X2, int Y2)>();
        var labels = new List<(int X, int Y, string Name)>();
        var components = new List<PlacedComponent>();
        var pinLocations = new List<(PinRef Pin, (int X, int Y) Pt)>();
        var annotations = new List<SheetAnnotation>();
        var warnings = new List<string>();
        var unmapped = new List<string>();
        int autoIdx = 1;
        int annIdx = 1;

        static int ToGrid(double mm) => (int)Math.Round(mm * 10.0); // 0.1 mm integer grid for exact snapping

        foreach (var node in root.Children.Skip(1))
        {
            if (node.Head == "wire")
            {
                var pts = node.FindChild("pts");
                if (pts is not null)
                {
                    var xys = pts.Children.Where(c => c.Head == "xy").ToList();
                    for (int i = 1; i < xys.Count; ++i)
                    {
                        wires.Add((
                            ToGrid(xys[i - 1].ArgDouble(0)), ToGrid(xys[i - 1].ArgDouble(1)),
                            ToGrid(xys[i].ArgDouble(0)), ToGrid(xys[i].ArgDouble(1))));
                    }
                }
            }
            else if (node.Head is "label" or "global_label" or "hierarchical_label")
            {
                string name = node.ArgString(0);
                var at = node.FindChild("at");
                if (at is not null && !string.IsNullOrWhiteSpace(name))
                {
                    labels.Add((ToGrid(at.ArgDouble(0)), ToGrid(at.ArgDouble(1)), name));
                }
            }
            else if (node.Head == "text")
            {
                string text = node.ArgString(0);
                var at = node.FindChild("at");
                if (!string.IsNullOrWhiteSpace(text))
                {
                    bool isDir = text.TrimStart().StartsWith('.');
                    annotations.Add(new SheetAnnotation(
                        $"ann_{annIdx++}",
                        (at?.ArgDouble(0) ?? 0.0) * 4.0,
                        (at?.ArgDouble(1) ?? 0.0) * 4.0,
                        text,
                        IsSpiceDirective: isDir));
                }
            }
            else if (node.Head == "symbol")
            {
                string libId = node.FindChild("lib_id")?.ArgString(0) ?? "";
                var at = node.FindChild("at");
                double sxMm = at?.ArgDouble(0) ?? 0.0;
                double syMm = at?.ArgDouble(1) ?? 0.0;
                int rot = (int)Math.Round(at?.ArgDouble(2) ?? 0.0);

                var props = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
                foreach (var prop in node.Children.Where(c => c.Head == "property"))
                {
                    string k = prop.ArgString(0);
                    string v = prop.ArgString(1);
                    if (!string.IsNullOrWhiteSpace(k)) props[k] = v;
                }

                // Power symbols (power:GND, power:+5V, etc.) become net labels at their pin origin.
                if (libId.StartsWith("power:", StringComparison.OrdinalIgnoreCase))
                {
                    string pwrName = props.TryGetValue("Value", out var pv) && !string.IsNullOrWhiteSpace(pv)
                        ? pv
                        : libId["power:".Length..];
                    if (pwrName.Equals("GND", StringComparison.OrdinalIgnoreCase) ||
                        pwrName.Equals("GNDD", StringComparison.OrdinalIgnoreCase) ||
                        pwrName.Equals("AGND", StringComparison.OrdinalIgnoreCase) ||
                        pwrName.Equals("0", StringComparison.Ordinal))
                    {
                        pwrName = "0";
                    }
                    labels.Add((ToGrid(sxMm), ToGrid(syMm), pwrName));
                    continue;
                }

                var mapped = MapKicadSymbol(libId, props, sxMm, syMm, rot, autoIdx++, warnings, unmapped);
                if (mapped is null) continue;
                components.Add(mapped.Value.Component);
                foreach (var (pinName, dxMm, dyMm) in mapped.Value.LocalPinOffsetsMm)
                {
                    var (rx, ry) = RotateMm(dxMm, dyMm, rot);
                    pinLocations.Add((
                        new PinRef(mapped.Value.Component.InstanceId, pinName),
                        (ToGrid(sxMm + rx), ToGrid(syMm + ry))));
                }
            }
        }

        var uf = new PointUnionFind();
        foreach (var w in wires) uf.Union((w.X1, w.Y1), (w.X2, w.Y2));
        foreach (var w1 in wires)
        {
            foreach (var w2 in wires)
            {
                if (PointOnOrthoSegment(w1.X1, w1.Y1, w2.X1, w2.Y1, w2.X2, w2.Y2, tol: 2))
                    uf.Union((w1.X1, w1.Y1), (w2.X1, w2.Y1));
                if (PointOnOrthoSegment(w1.X2, w1.Y2, w2.X1, w2.Y1, w2.X2, w2.Y2, tol: 2))
                    uf.Union((w1.X2, w1.Y2), (w2.X1, w2.Y1));
            }
        }
        foreach (var (lx, ly, _) in labels)
        {
            foreach (var w in wires)
            {
                if (PointOnOrthoSegment(lx, ly, w.X1, w.Y1, w.X2, w.Y2, tol: 2))
                    uf.Union((lx, ly), (w.X1, w.Y1));
            }
        }
        foreach (var (_, pt) in pinLocations)
        {
            foreach (var w in wires)
            {
                if (PointOnOrthoSegment(pt.X, pt.Y, w.X1, w.Y1, w.X2, w.Y2, tol: 3))
                    uf.Union(pt, (w.X1, w.Y1));
            }
            foreach (var l in labels)
            {
                if (Math.Abs(l.X - pt.X) <= 3 && Math.Abs(l.Y - pt.Y) <= 3)
                    uf.Union(pt, (l.X, l.Y));
            }
        }

        var nets = BuildWireNets(uf, labels, pinLocations, wires, scale: 0.4);
        var sheet = new SchematicSheet("root", schematicName, components, nets, annotations);
        var doc = new SchematicDocument(
            SchemaVersion: "2.1",
            Name: schematicName,
            RootSheet: sheet,
            Metadata: new SchematicMetadata(Description: "Imported from KiCad .kicad_sch"));

        return new ExternalSchematicImportResult(
            SourceFormat: "kicad.sch",
            Document: doc,
            MappedComponentCount: components.Count,
            NetCount: nets.Count,
            DirectiveCount: annotations.Count(a => a.IsSpiceDirective),
            UnmappedSymbols: unmapped,
            Warnings: warnings);
    }

    private sealed class LtspiceRawSymbol(string symbolName, int x, int y, string orientation)
    {
        public string SymbolName { get; } = symbolName;
        public int X { get; } = x;
        public int Y { get; } = y;
        public string Orientation { get; } = orientation;
        public Dictionary<string, string> Attributes { get; } = new(StringComparer.OrdinalIgnoreCase);
    }

    private static (PlacedComponent Component, (string Pin, int Dx, int Dy)[] LocalPinOffsets)? MapLtspiceSymbol(
        LtspiceRawSymbol sym,
        int autoIdx,
        List<string> warnings,
        List<string> unmapped)
    {
        string rawKind = Path.GetFileName(sym.SymbolName.Replace('\\', '/')).ToLowerInvariant();
        string instName = sym.Attributes.TryGetValue("InstName", out var n) && !string.IsNullOrWhiteSpace(n)
            ? n
            : $"U{autoIdx}";
        string valStr = sym.Attributes.TryGetValue("Value", out var v) ? v : "";
        int rot = ParseLtspiceRotation(sym.Orientation);
        bool mirrorX = sym.Orientation.StartsWith('M');
        double x = sym.X * 0.5;
        double y = sym.Y * 0.5;

        switch (rawKind)
        {
            case "res" or "res2":
            {
                double ohms = TryParseSpiceNumber(valStr, out var r) && r > 0 ? r : 1000.0;
                return (new PlacedComponent(instName, "spice.resistor", x, y, rot,
                    new Dictionary<string, double> { ["ohms"] = ohms }, MirrorX: mirrorX, DisplayValue: valStr),
                    [("p", 16, 16), ("n", 16, 96)]);
            }
            case "cap" or "polcap":
            {
                double farads = TryParseSpiceNumber(valStr, out var c) && c > 0 ? c : 1e-6;
                return (new PlacedComponent(instName, "spice.capacitor", x, y, rot,
                    new Dictionary<string, double> { ["farads"] = farads }, MirrorX: mirrorX, DisplayValue: valStr),
                    [("p", 16, 0), ("n", 16, 64)]);
            }
            case "ind" or "ind2":
            {
                double henries = TryParseSpiceNumber(valStr, out var l) && l > 0 ? l : 1e-3;
                return (new PlacedComponent(instName, "spice.inductor", x, y, rot,
                    new Dictionary<string, double> { ["henries"] = henries }, MirrorX: mirrorX, DisplayValue: valStr),
                    [("p", 16, 16), ("n", 16, 96)]);
            }
            case "voltage":
            {
                double dc = TryParseSpiceNumber(valStr, out var vdc) ? vdc : 5.0;
                var prms = new Dictionary<string, double> { ["dc_volts"] = dc };
                if (valStr.Contains("AC", StringComparison.OrdinalIgnoreCase)) prms["ac_mag"] = 1.0;
                return (new PlacedComponent(instName, "spice.vsrc", x, y, rot, prms, MirrorX: mirrorX, DisplayValue: valStr),
                    [("p", 0, 16), ("n", 0, 96)]);
            }
            case "current":
            {
                double dc = TryParseSpiceNumber(valStr, out var idc) ? idc : 1e-3;
                return (new PlacedComponent(instName, "spice.isrc", x, y, rot,
                    new Dictionary<string, double> { ["dc_amps"] = dc }, MirrorX: mirrorX, DisplayValue: valStr),
                    [("p", 0, 0), ("n", 0, 80)]);
            }
            case "diode" or "zener" or "schottky" or "led" or "varactor":
            {
                return (new PlacedComponent(instName, "spice.diode", x, y, rot,
                    new Dictionary<string, double> { ["is_amps"] = 1e-14, ["n_emission"] = 1.0 },
                    MirrorX: mirrorX, ModelName: string.IsNullOrWhiteSpace(valStr) ? null : valStr, DisplayValue: valStr),
                    [("p", 16, 0), ("n", 16, 64)]);
            }
            case "npn" or "npn2" or "npn3" or "npn4" or "pnp" or "pnp2" or "pnp4":
            {
                bool isPnp = rawKind.StartsWith("pnp", StringComparison.Ordinal);
                return (new PlacedComponent(instName, isPnp ? "spice.pnp" : "spice.npn", x, y, rot,
                    new Dictionary<string, double> { ["bf"] = 100.0, ["is_amps"] = 1e-16 },
                    MirrorX: mirrorX, ModelName: string.IsNullOrWhiteSpace(valStr) ? null : valStr, DisplayValue: valStr),
                    [("c", 64, 0), ("b", 0, 48), ("e", 64, 96)]);
            }
            case "nmos" or "nmos4" or "pmos" or "pmos4":
            {
                bool isPmos = rawKind.StartsWith("pmos", StringComparison.Ordinal);
                return (new PlacedComponent(instName, isPmos ? "spice.pmos" : "spice.nmos", x, y, rot,
                    new Dictionary<string, double> { ["vth0_volts"] = 0.7, ["kp_a_per_v2"] = 1e-3, ["w_m"] = 10e-6, ["l_m"] = 1e-6 },
                    MirrorX: mirrorX, ModelName: string.IsNullOrWhiteSpace(valStr) ? null : valStr, DisplayValue: valStr),
                    [("d", 48, 0), ("g", 0, 80), ("s", 48, 96), ("b", 48, 48)]);
            }
            default:
                unmapped.Add(sym.SymbolName);
                warnings.Add($"LTspice symbol '{sym.SymbolName}' ({instName}) was not mapped to a built-in primitive.");
                return null;
        }
    }

    private static (PlacedComponent Component, (string Pin, double DxMm, double DyMm)[] LocalPinOffsetsMm)? MapKicadSymbol(
        string libId,
        Dictionary<string, string> props,
        double xMm,
        double yMm,
        int rot,
        int autoIdx,
        List<string> warnings,
        List<string> unmapped)
    {
        string shortId = libId.Contains(':') ? libId[(libId.IndexOf(':') + 1)..] : libId;
        string upper = shortId.ToUpperInvariant();
        string inst = props.TryGetValue("Reference", out var rref) && !string.IsNullOrWhiteSpace(rref)
            ? rref
            : $"U{autoIdx}";
        string valStr = props.TryGetValue("Value", out var v) ? v : "";
        double x = xMm * 4.0;
        double y = yMm * 4.0;

        if (upper is "R" or "R_SMALL" or "R_US" or "R_POT" || inst.StartsWith('R'))
        {
            double ohms = TryParseSpiceNumber(valStr, out var r) && r > 0 ? r : 1000.0;
            return (new PlacedComponent(inst, "spice.resistor", x, y, rot,
                new Dictionary<string, double> { ["ohms"] = ohms }, DisplayValue: valStr),
                [("p", 0.0, -3.81), ("n", 0.0, 3.81)]);
        }
        if (upper is "C" or "C_SMALL" or "C_POLARIZED" or "C_POLARIZED_SMALL" or "CP" || inst.StartsWith('C'))
        {
            double farads = TryParseSpiceNumber(valStr, out var c) && c > 0 ? c : 1e-6;
            return (new PlacedComponent(inst, "spice.capacitor", x, y, rot,
                new Dictionary<string, double> { ["farads"] = farads }, DisplayValue: valStr),
                [("p", 0.0, -3.81), ("n", 0.0, 3.81)]);
        }
        if (upper is "L" or "L_SMALL" or "L_CORE_FERRITE" || inst.StartsWith('L'))
        {
            double henries = TryParseSpiceNumber(valStr, out var l) && l > 0 ? l : 1e-3;
            return (new PlacedComponent(inst, "spice.inductor", x, y, rot,
                new Dictionary<string, double> { ["henries"] = henries }, DisplayValue: valStr),
                [("p", 0.0, -3.81), ("n", 0.0, 3.81)]);
        }
        if (upper is "VDC" or "VSOURCE" or "VSIN" or "VPULSE" || inst.StartsWith('V'))
        {
            double dc = TryParseSpiceNumber(valStr, out var vdc) ? vdc : 5.0;
            return (new PlacedComponent(inst, "spice.vsrc", x, y, rot,
                new Dictionary<string, double> { ["dc_volts"] = dc }, DisplayValue: valStr),
                [("p", 0.0, -5.08), ("n", 0.0, 5.08)]);
        }
        if (upper is "IDC" or "ISOURCE" || inst.StartsWith('I'))
        {
            double dc = TryParseSpiceNumber(valStr, out var idc) ? idc : 1e-3;
            return (new PlacedComponent(inst, "spice.isrc", x, y, rot,
                new Dictionary<string, double> { ["dc_amps"] = dc }, DisplayValue: valStr),
                [("p", 0.0, -5.08), ("n", 0.0, 5.08)]);
        }
        if (upper is "D" or "D_SMALL" or "D_SCHOTTKY" or "D_ZENER" or "LED" || inst.StartsWith('D'))
        {
            return (new PlacedComponent(inst, "spice.diode", x, y, rot,
                new Dictionary<string, double> { ["is_amps"] = 1e-14, ["n_emission"] = 1.0 },
                ModelName: string.IsNullOrWhiteSpace(valStr) ? null : valStr, DisplayValue: valStr),
                [("p", -3.81, 0.0), ("n", 3.81, 0.0)]);
        }
        if (upper.Contains("NPN") || upper.Contains("PNP") || inst.StartsWith('Q'))
        {
            bool isPnp = upper.Contains("PNP");
            return (new PlacedComponent(inst, isPnp ? "spice.pnp" : "spice.npn", x, y, rot,
                new Dictionary<string, double> { ["bf"] = 100.0, ["is_amps"] = 1e-16 },
                ModelName: string.IsNullOrWhiteSpace(valStr) ? null : valStr, DisplayValue: valStr),
                [("c", 2.54, -5.08), ("b", -5.08, 0.0), ("e", 2.54, 5.08)]);
        }
        if (upper.Contains("NMOS") || upper.Contains("PMOS") || inst.StartsWith('M'))
        {
            bool isPmos = upper.Contains("PMOS");
            return (new PlacedComponent(inst, isPmos ? "spice.pmos" : "spice.nmos", x, y, rot,
                new Dictionary<string, double> { ["vth0_volts"] = 0.7, ["kp_a_per_v2"] = 1e-3, ["w_m"] = 10e-6, ["l_m"] = 1e-6 },
                ModelName: string.IsNullOrWhiteSpace(valStr) ? null : valStr, DisplayValue: valStr),
                [("d", 2.54, -5.08), ("g", -5.08, 0.0), ("s", 2.54, 5.08), ("b", 2.54, 5.08)]);
        }

        unmapped.Add(libId);
        warnings.Add($"KiCad symbol '{libId}' ({inst}) was not mapped to a built-in primitive.");
        return null;
    }

    private static List<WireNet> BuildWireNets(
        PointUnionFind uf,
        List<(int X, int Y, string Name)> labels,
        List<(PinRef Pin, (int X, int Y) Pt)> pinLocations,
        List<(int X1, int Y1, int X2, int Y2)> wires,
        double scale)
    {
        var netNamesByRoot = new Dictionary<(int, int), string>();
        foreach (var (lx, ly, name) in labels)
        {
            var root = uf.Find((lx, ly));
            if (string.Equals(name, "0", StringComparison.Ordinal) ||
                string.Equals(name, "GND", StringComparison.OrdinalIgnoreCase))
            {
                netNamesByRoot[root] = "0";
            }
            else if (!netNamesByRoot.ContainsKey(root))
            {
                netNamesByRoot[root] = SanitizeNetName(name);
            }
        }

        var pinsByRoot = new Dictionary<(int, int), List<PinRef>>();
        foreach (var (pin, pt) in pinLocations)
        {
            var root = uf.Find(pt);
            if (!pinsByRoot.TryGetValue(root, out var list))
            {
                list = [];
                pinsByRoot[root] = list;
            }
            list.Add(pin);
        }

        var segsByRoot = new Dictionary<(int, int), List<WireSegment>>();
        foreach (var (x1, y1, x2, y2) in wires)
        {
            var root = uf.Find((x1, y1));
            if (!segsByRoot.TryGetValue(root, out var list))
            {
                list = [];
                segsByRoot[root] = list;
            }
            list.Add(new WireSegment(x1 * scale, y1 * scale, x2 * scale, y2 * scale));
        }

        // Merge nets that share the exact same explicit label (e.g. multiple GND or VCC flags).
        var mergedByName = new Dictionary<string, (bool IsGnd, List<PinRef> Pins, List<WireSegment> Segs)>(StringComparer.OrdinalIgnoreCase);
        int anonIdx = 1;
        var allRoots = pinsByRoot.Keys.Union(netNamesByRoot.Keys).ToList();
        foreach (var root in allRoots)
        {
            var pins = pinsByRoot.TryGetValue(root, out var pl) ? pl : [];
            if (pins.Count == 0 && !netNamesByRoot.ContainsKey(root)) continue;
            string name = netNamesByRoot.TryGetValue(root, out var nm) ? nm : $"net{anonIdx++}";
            bool isGnd = name == "0";
            if (!mergedByName.TryGetValue(name, out var bucket))
            {
                bucket = (isGnd, [], []);
                mergedByName[name] = bucket;
            }
            bucket.Pins.AddRange(pins);
            if (segsByRoot.TryGetValue(root, out var sl)) bucket.Segs.AddRange(sl);
        }

        return mergedByName
            .Where(kv => kv.Value.Pins.Count > 0 || kv.Value.IsGnd)
            .OrderBy(kv => kv.Value.IsGnd ? "" : kv.Key, StringComparer.OrdinalIgnoreCase)
            .Select(kv => new WireNet(
                kv.Value.IsGnd ? "0" : kv.Key,
                kv.Value.Pins.Distinct().ToList(),
                IsGlobalGround: kv.Value.IsGnd,
                RoutedSegments: kv.Value.Segs.Count > 0 ? kv.Value.Segs : null))
            .ToList();
    }

    private static string SanitizeNetName(string raw)
    {
        var sb = new StringBuilder(raw.Length);
        foreach (char c in raw.Trim())
        {
            sb.Append(char.IsLetterOrDigit(c) || c == '_' ? c : '_');
        }
        return sb.Length > 0 ? sb.ToString() : "n_unnamed";
    }

    private static int ParseLtspiceRotation(string orientation)
    {
        if (orientation.Length >= 2 && int.TryParse(orientation[1..], out int deg)) return deg % 360;
        return 0;
    }

    private static (int X, int Y) TransformLtspiceOffset(int dx, int dy, string orientation)
    {
        int x = orientation.StartsWith('M') ? -dx : dx;
        int y = dy;
        return ParseLtspiceRotation(orientation) switch
        {
            90 => (-y, x),
            180 => (-x, -y),
            270 => (y, -x),
            _ => (x, y)
        };
    }

    private static (double X, double Y) RotateMm(double dx, double dy, int deg)
    {
        int r = ((deg % 360) + 360) % 360;
        return r switch
        {
            90 => (dy, -dx),
            180 => (-dx, -dy),
            270 => (-dy, dx),
            _ => (dx, dy)
        };
    }

    private static bool PointOnOrthoSegment(int px, int py, int x1, int y1, int x2, int y2, int tol = 0)
    {
        if (Math.Abs(x1 - x2) <= tol && Math.Abs(px - x1) <= tol)
            return py >= Math.Min(y1, y2) - tol && py <= Math.Max(y1, y2) + tol;
        if (Math.Abs(y1 - y2) <= tol && Math.Abs(py - y1) <= tol)
            return px >= Math.Min(x1, x2) - tol && px <= Math.Max(x1, x2) + tol;
        return false;
    }

    public static bool TryParseSpiceNumber(string raw, out double value)
    {
        value = 0.0;
        if (string.IsNullOrWhiteSpace(raw)) return false;
        var m = SpiceNumberRegex().Match(raw.Trim());
        if (!m.Success) return false;
        if (!double.TryParse(m.Groups[1].Value, NumberStyles.Float, CultureInfo.InvariantCulture, out double num))
            return false;
        string suf = m.Groups[2].Value.ToLowerInvariant();
        double mult = suf switch
        {
            "t" => 1e12,
            "g" => 1e9,
            "meg" => 1e6,
            "k" => 1e3,
            "m" => 1e-3,
            "u" or "µ" or "μ" => 1e-6,
            "n" => 1e-9,
            "p" => 1e-12,
            "f" => 1e-15,
            _ => 1.0
        };
        value = num * mult;
        return double.IsFinite(value);
    }

    [GeneratedRegex(@"^([+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?)\s*(meg|[tgkmunpfµμ])?", RegexOptions.IgnoreCase)]
    private static partial Regex SpiceNumberRegex();

    private sealed class PointUnionFind
    {
        private readonly Dictionary<(int, int), (int, int)> _parent = [];

        public (int, int) Find((int, int) p)
        {
            if (!_parent.TryGetValue(p, out var parent))
            {
                _parent[p] = p;
                return p;
            }
            if (parent == p) return p;
            var root = Find(parent);
            _parent[p] = root;
            return root;
        }

        public void Union((int, int) a, (int, int) b)
        {
            var ra = Find(a);
            var rb = Find(b);
            if (ra != rb) _parent[rb] = ra;
        }
    }

    private sealed class SExprNode
    {
        public string? Atom { get; init; }
        public List<SExprNode> Children { get; } = [];
        public string Head => Children.Count > 0 ? (Children[0].Atom ?? "") : (Atom ?? "");

        public SExprNode? FindChild(string head) =>
            Children.FirstOrDefault(c => c.Children.Count > 0 && string.Equals(c.Head, head, StringComparison.Ordinal));

        public string ArgString(int idx)
        {
            int pos = idx + 1;
            return pos < Children.Count ? (Children[pos].Atom ?? "") : "";
        }

        public double ArgDouble(int idx)
        {
            string s = ArgString(idx);
            return double.TryParse(s, NumberStyles.Float, CultureInfo.InvariantCulture, out var d) ? d : 0.0;
        }
    }

    private static SExprNode ParseSExpr(string text)
    {
        int i = 0;
        int len = text.Length;

        void SkipWs()
        {
            while (i < len && char.IsWhiteSpace(text[i])) ++i;
        }

        SExprNode ParseNode()
        {
            SkipWs();
            if (i >= len) return new SExprNode { Atom = "" };
            if (text[i] == '(')
            {
                ++i;
                var list = new SExprNode();
                while (i < len)
                {
                    SkipWs();
                    if (i < len && text[i] == ')') { ++i; break; }
                    if (i >= len) break;
                    list.Children.Add(ParseNode());
                }
                return list;
            }
            if (text[i] == '"')
            {
                ++i;
                var sb = new StringBuilder();
                while (i < len && text[i] != '"')
                {
                    if (text[i] == '\\' && i + 1 < len)
                    {
                        ++i;
                        sb.Append(text[i] switch { 'n' => '\n', 'r' => '\r', 't' => '\t', var c => c });
                    }
                    else sb.Append(text[i]);
                    ++i;
                }
                if (i < len && text[i] == '"') ++i;
                return new SExprNode { Atom = sb.ToString() };
            }
            int start = i;
            while (i < len && !char.IsWhiteSpace(text[i]) && text[i] != '(' && text[i] != ')') ++i;
            return new SExprNode { Atom = text[start..i] };
        }

        return ParseNode();
    }

    /// <summary>
    /// Clean-room parser for Altium Designer ASCII schematic (<c>.SchDoc</c>) files.
    /// Reads pipe-delimited <c>|RECORD=...|</c> records:
    /// <list type="bullet">
    ///   <item><description><c>RECORD=1</c>: Component instances with <c>LIBREFERENCE</c>, <c>LOCATION.X/Y</c>, <c>ORIENTATION</c>.</description></item>
    ///   <item><description><c>RECORD=2</c>: Component pins with <c>OWNERINDEX</c>, <c>DESIGNATOR</c>, <c>PINLENGTH</c>, and <c>PINCONGLOMERATE</c> tip calculation.</description></item>
    ///   <item><description><c>RECORD=4</c>: Text / SPICE directives.</description></item>
    ///   <item><description><c>RECORD=17</c>: Power / GND symbols.</description></item>
    ///   <item><description><c>RECORD=25</c>: Net labels.</description></item>
    ///   <item><description><c>RECORD=27</c>: Orthogonal wires (<c>X1,Y1..Xn,Yn</c>).</description></item>
    ///   <item><description><c>RECORD=34</c> &amp; <c>RECORD=41</c>: Component designators and value parameters.</description></item>
    /// </list>
    /// </summary>
    public static ExternalSchematicImportResult ImportAltiumSchDoc(
        string schDocText,
        string schematicName = "Altium Import")
    {
        ArgumentNullException.ThrowIfNull(schDocText);

        var records = new List<Dictionary<string, string>>();
        foreach (var rawLine in schDocText.Replace("\r\n", "\n", StringComparison.Ordinal).Split('\n'))
        {
            string line = rawLine.Trim();
            if (string.IsNullOrEmpty(line) || !line.Contains("RECORD=", StringComparison.OrdinalIgnoreCase)) continue;
            var dict = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            foreach (var part in line.Split('|', StringSplitOptions.RemoveEmptyEntries))
            {
                int eq = part.IndexOf('=');
                if (eq <= 0) continue;
                dict[part[..eq].Trim()] = part[(eq + 1)..].Trim();
            }
            if (dict.ContainsKey("RECORD"))
            {
                records.Add(dict);
            }
        }

        if (records.Count == 0)
        {
            throw new InvalidDataException("Input does not contain any Altium Designer ASCII |RECORD=...| lines.");
        }

        // First pass: map record index -> component metadata, pins, designator, parameters
        var compIndices = new List<int>();
        var compDesignator = new Dictionary<int, string>();
        var compValue = new Dictionary<int, string>();
        var compPins = new Dictionary<int, List<(string PinName, int X, int Y)>>();
        var wires = new List<(int X1, int Y1, int X2, int Y2)>();
        var labels = new List<(int X, int Y, string Name)>();
        var annotations = new List<SheetAnnotation>();
        var warnings = new List<string>();
        var unmapped = new List<string>();
        int annIdx = 1;

        static int GetInt(Dictionary<string, string> r, string key, int fallback = 0) =>
            r.TryGetValue(key, out var s) && int.TryParse(s, NumberStyles.Integer, CultureInfo.InvariantCulture, out int v)
                ? v
                : fallback;

        // Altium uses Y-up coordinates; negate Y so screen Y grows downward consistently.
        static int FlipY(int y) => -y;

        for (int idx = 0; idx < records.Count; idx++)
        {
            var r = records[idx];
            int recType = GetInt(r, "RECORD", -1);
            int owner = GetInt(r, "OWNERINDEX", -1);

            switch (recType)
            {
                case 1: // Component
                    compIndices.Add(idx);
                    if (r.TryGetValue("DESIGNATOR", out var inlineDes) && !string.IsNullOrWhiteSpace(inlineDes))
                        compDesignator[idx] = inlineDes;
                    if (r.TryGetValue("VALUE", out var inlineVal) && !string.IsNullOrWhiteSpace(inlineVal))
                        compValue[idx] = inlineVal;
                    break;

                case 2: // Pin
                {
                    int px = GetInt(r, "LOCATION.X");
                    int py = GetInt(r, "LOCATION.Y");
                    int pinLen = GetInt(r, "PINLENGTH", 0);
                    int cong = GetInt(r, "PINCONGLOMERATE", 0);
                    int orient = cong & 0x3;
                    int tipX = px + orient switch { 0 => pinLen, 2 => -pinLen, _ => 0 };
                    int tipY = py + orient switch { 1 => pinLen, 3 => -pinLen, _ => 0 };
                    string pinName = r.TryGetValue("DESIGNATOR", out var pd) && !string.IsNullOrWhiteSpace(pd)
                        ? pd
                        : (r.TryGetValue("NAME", out var pn) ? pn : "1");
                    if (!compPins.TryGetValue(owner, out var list)) compPins[owner] = list = [];
                    list.Add((pinName, tipX, FlipY(tipY)));
                    break;
                }

                case 4: // Text / SPICE directive
                {
                    string text = r.GetValueOrDefault("TEXT", string.Empty).Trim();
                    if (!string.IsNullOrEmpty(text))
                    {
                        bool isDir = text.StartsWith('.');
                        annotations.Add(new SheetAnnotation(
                            $"alt_ann_{annIdx++}",
                            GetInt(r, "LOCATION.X") * 2.0,
                            FlipY(GetInt(r, "LOCATION.Y")) * 2.0,
                            text,
                            isDir));
                    }
                    break;
                }

                case 17: // Power / Ground symbol
                {
                    string pwr = r.GetValueOrDefault("TEXT", "GND").Trim();
                    string netName = pwr.Equals("GND", StringComparison.OrdinalIgnoreCase) ||
                                     pwr.Equals("AGND", StringComparison.OrdinalIgnoreCase) ||
                                     pwr.Equals("DGND", StringComparison.OrdinalIgnoreCase)
                        ? "0"
                        : pwr;
                    labels.Add((GetInt(r, "LOCATION.X"), FlipY(GetInt(r, "LOCATION.Y")), netName));
                    break;
                }

                case 25: // Net label
                {
                    string lbl = r.GetValueOrDefault("TEXT", string.Empty).Trim();
                    if (!string.IsNullOrEmpty(lbl))
                    {
                        labels.Add((GetInt(r, "LOCATION.X"), FlipY(GetInt(r, "LOCATION.Y")), lbl));
                    }
                    break;
                }

                case 27: // Wire polyline
                {
                    int count = GetInt(r, "LOCATIONCOUNT", 2);
                    for (int k = 1; k < count; k++)
                    {
                        int x1 = GetInt(r, $"X{k}");
                        int y1 = FlipY(GetInt(r, $"Y{k}"));
                        int x2 = GetInt(r, $"X{k + 1}");
                        int y2 = FlipY(GetInt(r, $"Y{k + 1}"));
                        wires.Add((x1, y1, x2, y2));
                    }
                    break;
                }

                case 34: // Designator child
                    if (owner >= 0 && r.TryGetValue("TEXT", out var desText) && !string.IsNullOrWhiteSpace(desText))
                        compDesignator[owner] = desText.Trim();
                    break;

                case 41: // Parameter child (Value / Comment / Resistance / Capacitance / Inductance / Voltage)
                    if (owner >= 0 && r.TryGetValue("TEXT", out var pText) && !string.IsNullOrWhiteSpace(pText))
                    {
                        string pName = r.GetValueOrDefault("NAME", string.Empty);
                        if (pName.Equals("Value", StringComparison.OrdinalIgnoreCase) ||
                            pName.Equals("Comment", StringComparison.OrdinalIgnoreCase) ||
                            pName.Equals("Resistance", StringComparison.OrdinalIgnoreCase) ||
                            pName.Equals("Capacitance", StringComparison.OrdinalIgnoreCase) ||
                            pName.Equals("Inductance", StringComparison.OrdinalIgnoreCase) ||
                            pName.Equals("Voltage", StringComparison.OrdinalIgnoreCase) ||
                            !compValue.ContainsKey(owner))
                        {
                            compValue[owner] = pText.Trim();
                        }
                    }
                    break;
            }
        }

        var uf = new PointUnionFind();
        for (int i = 0; i < wires.Count; ++i)
        {
            var w = wires[i];
            uf.Union((w.X1, w.Y1), (w.X2, w.Y2));
            for (int j = i + 1; j < wires.Count; ++j)
            {
                var o = wires[j];
                if (PointOnOrthoSegment(w.X1, w.Y1, o.X1, o.Y1, o.X2, o.Y2, tol: 2) ||
                    PointOnOrthoSegment(w.X2, w.Y2, o.X1, o.Y1, o.X2, o.Y2, tol: 2) ||
                    PointOnOrthoSegment(o.X1, o.Y1, w.X1, w.Y1, w.X2, w.Y2, tol: 2) ||
                    PointOnOrthoSegment(o.X2, o.Y2, w.X1, w.Y1, w.X2, w.Y2, tol: 2))
                {
                    uf.Union((w.X1, w.Y1), (o.X1, o.Y1));
                }
            }
        }
        foreach (var l in labels)
        {
            foreach (var w in wires)
            {
                if (PointOnOrthoSegment(l.X, l.Y, w.X1, w.Y1, w.X2, w.Y2, tol: 3))
                    uf.Union((l.X, l.Y), (w.X1, w.Y1));
            }
        }

        var components = new List<PlacedComponent>();
        var pinLocations = new List<(PinRef Pin, (int X, int Y) Pt)>();
        int autoIdx = 1;

        foreach (int idx in compIndices)
        {
            var r = records[idx];
            string libRef = r.GetValueOrDefault("LIBREFERENCE", string.Empty).Trim();
            string des = compDesignator.TryGetValue(idx, out var d) && !string.IsNullOrWhiteSpace(d)
                ? d
                : $"U{autoIdx++}";
            string val = compValue.GetValueOrDefault(idx, string.Empty).Trim();
            double x = GetInt(r, "LOCATION.X") * 2.0;
            double y = FlipY(GetInt(r, "LOCATION.Y")) * 2.0;
            int rot = (GetInt(r, "ORIENTATION", 0) & 0x3) * 90;

            var mapped = MapGenericExternalComponent(des, libRef, val, x, y, rot);
            if (mapped is null)
            {
                unmapped.Add(string.IsNullOrEmpty(libRef) ? des : libRef);
                warnings.Add($"Altium component '{libRef}' ({des}) was not mapped to a built-in primitive.");
                continue;
            }

            components.Add(mapped.Value.Component);
            var rawPins = compPins.TryGetValue(idx, out var pl) && pl.Count > 0
                ? pl
                : [
                    (mapped.Value.PinRoles[0], GetInt(r, "LOCATION.X"), FlipY(GetInt(r, "LOCATION.Y") + 10)),
                    (mapped.Value.PinRoles.Length > 1 ? mapped.Value.PinRoles[1] : "n", GetInt(r, "LOCATION.X"), FlipY(GetInt(r, "LOCATION.Y") - 10))
                  ];

            for (int pi = 0; pi < rawPins.Count; pi++)
            {
                string role = MapPinRole(rawPins[pi].PinName, pi, mapped.Value.PinRoles);
                var pt = (rawPins[pi].X, rawPins[pi].Y);
                foreach (var w in wires)
                {
                    if (PointOnOrthoSegment(pt.Item1, pt.Item2, w.X1, w.Y1, w.X2, w.Y2, tol: 3))
                        uf.Union(pt, (w.X1, w.Y1));
                }
                foreach (var l in labels)
                {
                    if (Math.Abs(l.X - pt.Item1) <= 3 && Math.Abs(l.Y - pt.Item2) <= 3)
                        uf.Union(pt, (l.X, l.Y));
                }
                pinLocations.Add((new PinRef(mapped.Value.Component.InstanceId, role), pt));
            }
        }

        var nets = BuildWireNets(uf, labels, pinLocations, wires, scale: 2.0);
        var sheet = new SchematicSheet("root", schematicName, components, nets, annotations);
        var doc = new SchematicDocument(
            SchemaVersion: "2.1",
            Name: schematicName,
            RootSheet: sheet,
            Metadata: new SchematicMetadata(Description: "Imported from Altium Designer ASCII .SchDoc"));

        return new ExternalSchematicImportResult(
            SourceFormat: "altium.schdoc",
            Document: doc,
            MappedComponentCount: components.Count,
            NetCount: nets.Count,
            DirectiveCount: annotations.Count(a => a.IsSpiceDirective),
            UnmappedSymbols: unmapped,
            Warnings: warnings);
    }

    /// <summary>
    /// Clean-room parser for NI Multisim XML (<c>.ms14</c> / <c>.ms13</c> / <c>.xml</c>) schematic exports.
    /// Supports both geometric wire/label connectivity and explicit pin-to-net bindings
    /// (<c>&lt;Pin Net="..."/&gt;</c> or <c>&lt;Net Name="..."&gt;&lt;PinRef ... /&gt;&lt;/Net&gt;</c>).
    /// </summary>
    public static ExternalSchematicImportResult ImportMultisimXml(
        string xmlText,
        string schematicName = "Multisim Import")
    {
        ArgumentNullException.ThrowIfNull(xmlText);
        XDocument xdoc;
        try
        {
            xdoc = XDocument.Parse(xmlText);
        }
        catch (Exception ex)
        {
            throw new InvalidDataException($"Invalid NI Multisim XML schematic: {ex.Message}", ex);
        }

        var root = xdoc.Root ?? throw new InvalidDataException("Multisim XML document has no root element.");
        var components = new List<PlacedComponent>();
        var annotations = new List<SheetAnnotation>();
        var warnings = new List<string>();
        var unmapped = new List<string>();
        var explicitNetPins = new Dictionary<string, List<PinRef>>(StringComparer.OrdinalIgnoreCase);
        var wires = new List<(int X1, int Y1, int X2, int Y2)>();
        var labels = new List<(int X, int Y, string Name)>();
        var pinLocations = new List<(PinRef Pin, (int X, int Y) Pt)>();
        int autoIdx = 1;
        int annIdx = 1;

        static string AttrOrElem(XElement el, params string[] names)
        {
            foreach (var n in names)
            {
                var a = el.Attributes().FirstOrDefault(x => x.Name.LocalName.Equals(n, StringComparison.OrdinalIgnoreCase));
                if (a is not null && !string.IsNullOrWhiteSpace(a.Value)) return a.Value.Trim();
                var child = el.Elements().FirstOrDefault(x => x.Name.LocalName.Equals(n, StringComparison.OrdinalIgnoreCase));
                if (child is not null && !string.IsNullOrWhiteSpace(child.Value)) return child.Value.Trim();
            }
            return string.Empty;
        }

        static double AttrDouble(XElement el, string name, double fallback = 0.0)
        {
            string s = AttrOrElem(el, name);
            return double.TryParse(s, NumberStyles.Float, CultureInfo.InvariantCulture, out double v) ? v : fallback;
        }

        static string NormalizeNet(string raw)
        {
            string t = raw.Trim();
            return t.Equals("GND", StringComparison.OrdinalIgnoreCase) ||
                   t.Equals("GROUND", StringComparison.OrdinalIgnoreCase) ||
                   t.Equals("0", StringComparison.Ordinal)
                ? "0"
                : t;
        }

        static void AddExplicitNetPin(Dictionary<string, List<PinRef>> map, string netName, PinRef pin)
        {
            string norm = NormalizeNet(netName);
            if (string.IsNullOrEmpty(norm)) return;
            if (!map.TryGetValue(norm, out var list)) map[norm] = list = [];
            if (!list.Contains(pin)) list.Add(pin);
        }

        // 1. Parse Wires
        foreach (var wireEl in root.Descendants().Where(e =>
                     e.Name.LocalName.Equals("Wire", StringComparison.OrdinalIgnoreCase) ||
                     e.Name.LocalName.Equals("Segment", StringComparison.OrdinalIgnoreCase)))
        {
            var pts = wireEl.Elements().Where(e => e.Name.LocalName.Equals("Point", StringComparison.OrdinalIgnoreCase)).ToList();
            if (pts.Count >= 2)
            {
                for (int i = 1; i < pts.Count; i++)
                {
                    wires.Add((
                        (int)Math.Round(AttrDouble(pts[i - 1], "X")),
                        (int)Math.Round(AttrDouble(pts[i - 1], "Y")),
                        (int)Math.Round(AttrDouble(pts[i], "X")),
                        (int)Math.Round(AttrDouble(pts[i], "Y"))));
                }
            }
            else if (wireEl.Attribute("X1") is not null || wireEl.Attribute("x1") is not null)
            {
                wires.Add((
                    (int)Math.Round(AttrDouble(wireEl, "X1")),
                    (int)Math.Round(AttrDouble(wireEl, "Y1")),
                    (int)Math.Round(AttrDouble(wireEl, "X2")),
                    (int)Math.Round(AttrDouble(wireEl, "Y2"))));
            }
            string wNet = AttrOrElem(wireEl, "Net", "NetName");
            if (!string.IsNullOrEmpty(wNet) && wires.Count > 0)
            {
                var last = wires[^1];
                labels.Add((last.X1, last.Y1, NormalizeNet(wNet)));
            }
        }

        // 2. Parse NetLabels & Directives
        foreach (var lblEl in root.Descendants().Where(e =>
                     e.Name.LocalName.Equals("NetLabel", StringComparison.OrdinalIgnoreCase) ||
                     e.Name.LocalName.Equals("Label", StringComparison.OrdinalIgnoreCase)))
        {
            string name = AttrOrElem(lblEl, "Name", "Text", "Net");
            if (!string.IsNullOrEmpty(name))
            {
                labels.Add(((int)Math.Round(AttrDouble(lblEl, "X")), (int)Math.Round(AttrDouble(lblEl, "Y")), NormalizeNet(name)));
            }
        }

        foreach (var dirEl in root.Descendants().Where(e =>
                     e.Name.LocalName.Equals("Directive", StringComparison.OrdinalIgnoreCase) ||
                     e.Name.LocalName.Equals("SpiceDirective", StringComparison.OrdinalIgnoreCase) ||
                     e.Name.LocalName.Equals("Annotation", StringComparison.OrdinalIgnoreCase)))
        {
            string text = !string.IsNullOrWhiteSpace(dirEl.Attribute("Text")?.Value)
                ? dirEl.Attribute("Text")!.Value.Trim()
                : dirEl.Value.Trim();
            if (!string.IsNullOrEmpty(text))
            {
                annotations.Add(new SheetAnnotation(
                    $"ms_ann_{annIdx++}",
                    AttrDouble(dirEl, "X", 40.0),
                    AttrDouble(dirEl, "Y", 40.0),
                    text,
                    text.StartsWith('.')));
            }
        }

        // 3. Parse Components
        var compPinRolesById = new Dictionary<string, string[]>(StringComparer.OrdinalIgnoreCase);
        foreach (var compEl in root.Descendants().Where(e =>
                     e.Name.LocalName.Equals("Component", StringComparison.OrdinalIgnoreCase) ||
                     e.Name.LocalName.Equals("Part", StringComparison.OrdinalIgnoreCase)))
        {
            string des = AttrOrElem(compEl, "RefDes", "Designator", "Id", "Name");
            if (string.IsNullOrEmpty(des)) des = $"U{autoIdx++}";
            string typeHint = AttrOrElem(compEl, "Type", "ComponentType", "Model", "Symbol", "Category");
            string val = AttrOrElem(compEl, "Value", "Resistance", "Capacitance", "Inductance", "Voltage", "Current");
            double x = AttrDouble(compEl, "X", 120.0 + components.Count * 120.0);
            double y = AttrDouble(compEl, "Y", 160.0);
            int rot = (int)Math.Round(AttrDouble(compEl, "Rotation", 0.0));

            // Skip virtual ground components; attach their pin/location as net "0"
            if (typeHint.Contains("GROUND", StringComparison.OrdinalIgnoreCase) ||
                typeHint.Equals("GND", StringComparison.OrdinalIgnoreCase) ||
                des.Equals("GND", StringComparison.OrdinalIgnoreCase))
            {
                labels.Add(((int)Math.Round(x), (int)Math.Round(y), "0"));
                continue;
            }

            var mapped = MapGenericExternalComponent(des, typeHint, val, x, y, rot);
            if (mapped is null)
            {
                unmapped.Add(string.IsNullOrEmpty(typeHint) ? des : typeHint);
                warnings.Add($"Multisim component '{typeHint}' ({des}) was not mapped to a built-in primitive.");
                continue;
            }

            components.Add(mapped.Value.Component);
            compPinRolesById[mapped.Value.Component.InstanceId] = mapped.Value.PinRoles;

            var pinEls = compEl.Elements().Where(e =>
                e.Name.LocalName.Equals("Pin", StringComparison.OrdinalIgnoreCase) ||
                e.Name.LocalName.Equals("Terminal", StringComparison.OrdinalIgnoreCase)).ToList();

            for (int pi = 0; pi < pinEls.Count; pi++)
            {
                var pEl = pinEls[pi];
                string rawPin = AttrOrElem(pEl, "Name", "Number", "Id", "Index");
                string role = MapPinRole(rawPin, pi, mapped.Value.PinRoles);
                var pinRef = new PinRef(mapped.Value.Component.InstanceId, role);

                string netAttr = AttrOrElem(pEl, "Net", "NetName", "Node");
                if (!string.IsNullOrEmpty(netAttr))
                {
                    AddExplicitNetPin(explicitNetPins, netAttr, pinRef);
                }
                if (pEl.Attribute("X") is not null || pEl.Attribute("x") is not null)
                {
                    pinLocations.Add((pinRef, ((int)Math.Round(AttrDouble(pEl, "X")), (int)Math.Round(AttrDouble(pEl, "Y")))));
                }
            }
        }

        // 4. Parse explicit <Net Name="..."><PinRef Component="..." Pin="..."/></Net> elements
        foreach (var netEl in root.Descendants().Where(e => e.Name.LocalName.Equals("Net", StringComparison.OrdinalIgnoreCase)))
        {
            string netName = AttrOrElem(netEl, "Name", "Id");
            if (string.IsNullOrEmpty(netName)) continue;
            foreach (var prefEl in netEl.Elements().Where(e =>
                         e.Name.LocalName.Equals("PinRef", StringComparison.OrdinalIgnoreCase) ||
                         e.Name.LocalName.Equals("Connection", StringComparison.OrdinalIgnoreCase)))
            {
                string cid = AttrOrElem(prefEl, "Component", "RefDes", "InstanceId");
                string pid = AttrOrElem(prefEl, "Pin", "Terminal", "PinName");
                if (string.IsNullOrEmpty(cid)) continue;
                string role = compPinRolesById.TryGetValue(cid, out var roles)
                    ? MapPinRole(pid, 0, roles)
                    : pid;
                AddExplicitNetPin(explicitNetPins, netName, new PinRef(cid, role));
            }
        }

        List<WireNet> nets;
        if (explicitNetPins.Count > 0 && wires.Count == 0)
        {
            nets = explicitNetPins
                .OrderBy(kv => kv.Key == "0" ? "" : kv.Key, StringComparer.OrdinalIgnoreCase)
                .Select(kv => new WireNet(kv.Key, kv.Value, kv.Key == "0"))
                .ToList();
        }
        else
        {
            var uf = new PointUnionFind();
            for (int i = 0; i < wires.Count; ++i)
            {
                var w = wires[i];
                uf.Union((w.X1, w.Y1), (w.X2, w.Y2));
                for (int j = i + 1; j < wires.Count; ++j)
                {
                    var o = wires[j];
                    if (PointOnOrthoSegment(w.X1, w.Y1, o.X1, o.Y1, o.X2, o.Y2, tol: 3) ||
                        PointOnOrthoSegment(w.X2, w.Y2, o.X1, o.Y1, o.X2, o.Y2, tol: 3) ||
                        PointOnOrthoSegment(o.X1, o.Y1, w.X1, w.Y1, w.X2, w.Y2, tol: 3) ||
                        PointOnOrthoSegment(o.X2, o.Y2, w.X1, w.Y1, w.X2, w.Y2, tol: 3))
                    {
                        uf.Union((w.X1, w.Y1), (o.X1, o.Y1));
                    }
                }
            }
            foreach (var l in labels)
            {
                foreach (var w in wires)
                {
                    if (PointOnOrthoSegment(l.X, l.Y, w.X1, w.Y1, w.X2, w.Y2, tol: 4))
                        uf.Union((l.X, l.Y), (w.X1, w.Y1));
                }
            }
            foreach (var (_, pt) in pinLocations)
            {
                foreach (var w in wires)
                {
                    if (PointOnOrthoSegment(pt.Item1, pt.Item2, w.X1, w.Y1, w.X2, w.Y2, tol: 4))
                        uf.Union(pt, (w.X1, w.Y1));
                }
                foreach (var l in labels)
                {
                    if (Math.Abs(l.X - pt.Item1) <= 4 && Math.Abs(l.Y - pt.Item2) <= 4)
                        uf.Union(pt, (l.X, l.Y));
                }
            }

            nets = BuildWireNets(uf, labels, pinLocations, wires, scale: 1.0);
            // Merge any explicit Pin.Net bindings that weren't geometrically wired
            var byName = nets.ToDictionary(n => n.NetName, n => n, StringComparer.OrdinalIgnoreCase);
            foreach (var (netName, pins) in explicitNetPins)
            {
                if (byName.TryGetValue(netName, out var existing))
                {
                    var merged = existing.ConnectedPins.Concat(pins).Distinct().ToList();
                    int idx = nets.IndexOf(existing);
                    nets[idx] = existing with { ConnectedPins = merged };
                }
                else
                {
                    nets.Add(new WireNet(netName, pins, netName == "0"));
                }
            }
        }

        var sheet = new SchematicSheet("root", schematicName, components, nets, annotations);
        var doc = new SchematicDocument(
            SchemaVersion: "2.1",
            Name: schematicName,
            RootSheet: sheet,
            Metadata: new SchematicMetadata(Description: "Imported from NI Multisim XML"));

        return new ExternalSchematicImportResult(
            SourceFormat: "multisim.xml",
            Document: doc,
            MappedComponentCount: components.Count,
            NetCount: nets.Count,
            DirectiveCount: annotations.Count(a => a.IsSpiceDirective),
            UnmappedSymbols: unmapped,
            Warnings: warnings);
    }

    private static (PlacedComponent Component, string[] PinRoles)? MapGenericExternalComponent(
        string designator,
        string typeHint,
        string valueText,
        double x,
        double y,
        int rot)
    {
        string des = designator.Trim();
        string upper = (typeHint + " " + des).ToUpperInvariant();
        char prefix = des.Length > 0 ? char.ToUpperInvariant(des[0]) : 'U';

        if (prefix == 'R' || upper.Contains("RES"))
        {
            double ohms = TryParseSpiceNumber(valueText, out double r) && r > 0 ? r : 1e3;
            return (new PlacedComponent(des, "spice.resistor", x, y, rot,
                new Dictionary<string, double> { ["ohms"] = ohms },
                DisplayValue: string.IsNullOrWhiteSpace(valueText) ? "1k" : valueText), ["p", "n"]);
        }
        if (prefix == 'C' || upper.Contains("CAP"))
        {
            double farads = TryParseSpiceNumber(valueText, out double c) && c > 0 ? c : 1e-6;
            return (new PlacedComponent(des, "spice.capacitor", x, y, rot,
                new Dictionary<string, double> { ["farads"] = farads },
                DisplayValue: string.IsNullOrWhiteSpace(valueText) ? "1u" : valueText), ["p", "n"]);
        }
        if (prefix == 'L' || upper.Contains("IND"))
        {
            double henries = TryParseSpiceNumber(valueText, out double l) && l > 0 ? l : 1e-3;
            return (new PlacedComponent(des, "spice.inductor", x, y, rot,
                new Dictionary<string, double> { ["henries"] = henries },
                DisplayValue: string.IsNullOrWhiteSpace(valueText) ? "1m" : valueText), ["p", "n"]);
        }
        if (prefix == 'V' || upper.Contains("VSOURCE") || upper.Contains("VSRC") || upper.Contains("DC_POWER") || upper.Contains("VOLTAGE"))
        {
            double volts = TryParseSpiceNumber(valueText, out double v) ? v : 5.0;
            return (new PlacedComponent(des, "spice.vsrc", x, y, rot,
                new Dictionary<string, double> { ["dc_volts"] = volts, ["ac_mag"] = 1.0 },
                DisplayValue: string.IsNullOrWhiteSpace(valueText) ? "5V" : valueText), ["p", "n"]);
        }
        if (prefix == 'I' || upper.Contains("ISOURCE") || upper.Contains("ISRC") || upper.Contains("CURRENT"))
        {
            double amps = TryParseSpiceNumber(valueText, out double i) ? i : 1e-3;
            return (new PlacedComponent(des, "spice.isrc", x, y, rot,
                new Dictionary<string, double> { ["dc_amps"] = amps },
                DisplayValue: string.IsNullOrWhiteSpace(valueText) ? "1mA" : valueText), ["p", "n"]);
        }
        if (prefix == 'D' || upper.Contains("DIODE") || upper.Contains("LED") || upper.Contains("ZENER"))
        {
            return (new PlacedComponent(des, "spice.diode", x, y, rot,
                new Dictionary<string, double> { ["is_amps"] = 1e-14, ["n_emission"] = 1.0 },
                ModelName: string.IsNullOrWhiteSpace(valueText) ? null : valueText,
                DisplayValue: string.IsNullOrWhiteSpace(valueText) ? "1N4148" : valueText), ["a", "k"]);
        }
        if (prefix == 'Q' || upper.Contains("NPN") || upper.Contains("PNP") || upper.Contains("BJT"))
        {
            bool isPnp = upper.Contains("PNP");
            return (new PlacedComponent(des, isPnp ? "spice.pnp" : "spice.npn", x, y, rot,
                new Dictionary<string, double> { ["bf"] = 100.0, ["is_amps"] = 1e-16 },
                ModelName: string.IsNullOrWhiteSpace(valueText) ? null : valueText,
                DisplayValue: valueText), ["c", "b", "e"]);
        }
        if (prefix == 'M' || upper.Contains("NMOS") || upper.Contains("PMOS") || upper.Contains("MOSFET"))
        {
            bool isPmos = upper.Contains("PMOS");
            return (new PlacedComponent(des, isPmos ? "spice.pmos" : "spice.nmos", x, y, rot,
                new Dictionary<string, double> { ["vth0_volts"] = 0.7, ["kp_a_per_v2"] = 1e-3, ["w_m"] = 10e-6, ["l_m"] = 1e-6 },
                ModelName: string.IsNullOrWhiteSpace(valueText) ? null : valueText,
                DisplayValue: valueText), ["d", "g", "s", "b"]);
        }
        if (upper.Contains("OPAMP") || upper.Contains("OP_AMP") || upper.Contains("LM741") || upper.Contains("TL072"))
        {
            return (new PlacedComponent(des, "spice.vcvs", x, y, rot,
                new Dictionary<string, double> { ["gain"] = 1e5 },
                DisplayValue: string.IsNullOrWhiteSpace(valueText) ? "OPAMP" : valueText), ["out_p", "out_n", "ctrl_p", "ctrl_n"]);
        }
        return null;
    }

    private static string MapPinRole(string rawPin, int index, string[] pinRoles)
    {
        if (!string.IsNullOrWhiteSpace(rawPin))
        {
            string norm = rawPin.Trim().ToLowerInvariant();
            if (pinRoles.Contains(norm, StringComparer.OrdinalIgnoreCase)) return norm;
            if (norm is "+" or "pos" or "anode" or "1") return pinRoles[0];
            if (norm is "-" or "neg" or "cathode" or "2") return pinRoles.Length > 1 ? pinRoles[1] : pinRoles[0];
            if (norm is "3") return pinRoles.Length > 2 ? pinRoles[2] : pinRoles[^1];
            if (norm is "4") return pinRoles.Length > 3 ? pinRoles[3] : pinRoles[^1];
            if (norm is "in+" or "inp") return pinRoles.Contains("in_p") ? "in_p" : pinRoles[0];
            if (norm is "in-" or "inn") return pinRoles.Contains("in_n") ? "in_n" : (pinRoles.Length > 1 ? pinRoles[1] : pinRoles[0]);
            if (norm is "out" or "o") return pinRoles.Contains("out") ? "out" : pinRoles[^1];
        }
        return index < pinRoles.Length ? pinRoles[index] : pinRoles[^1];
    }
}
