namespace Spice.Schematic;

/// <summary>
/// Topological signal-flow auto-layout engine for <see cref="SchematicDocument"/> sheets.
/// Places sources in layer 0, propagates BFS columns across non-ground nets, snaps all
/// coordinates to the sheet grid, and orients 2-pin grounded shunt elements vertically.
/// </summary>
public static class SchematicLayoutEngine
{
    private static readonly HashSet<string> TwoPinKinds = new(StringComparer.OrdinalIgnoreCase)
    {
        "spice.resistor",
        "spice.capacitor",
        "spice.inductor",
        "spice.diode",
        "spice.vsrc",
        "spice.isrc"
    };

    /// <summary>
    /// Computes a deterministic left-to-right topological layout for the target sheet
    /// (<paramref name="activeSheetId"/> or <see cref="SchematicDocument.RootSheet"/>).
    /// </summary>
    public static SchematicDocument AutoLayoutSheet(
        SchematicDocument document,
        string? activeSheetId = null,
        double colSpacing = 140.0,
        double rowSpacing = 100.0,
        double gridPitch = 20.0)
    {
        ArgumentNullException.ThrowIfNull(document);
        double pitch = gridPitch > 2.0 ? gridPitch : 20.0;
        double colStep = colSpacing > 40.0 ? colSpacing : 140.0;
        double rowStep = rowSpacing > 40.0 ? rowSpacing : 100.0;

        bool targetIsRoot = string.IsNullOrWhiteSpace(activeSheetId) ||
                            string.Equals(activeSheetId, document.RootSheet.SheetId, StringComparison.OrdinalIgnoreCase);

        SchematicSheet? target = targetIsRoot
            ? document.RootSheet
            : document.SubSheets?.FirstOrDefault(s => string.Equals(s.SheetId, activeSheetId, StringComparison.OrdinalIgnoreCase));

        if (target is null || target.Components.Count == 0)
        {
            return document;
        }

        var laidOut = LayoutSheet(target, colStep, rowStep, pitch);

        if (targetIsRoot)
        {
            return document with { RootSheet = laidOut };
        }

        var updatedSubs = document.SubSheets!
            .Select(s => string.Equals(s.SheetId, laidOut.SheetId, StringComparison.OrdinalIgnoreCase) ? laidOut : s)
            .ToList();
        return document with { SubSheets = updatedSubs };
    }

    private static SchematicSheet LayoutSheet(SchematicSheet sheet, double colSpacing, double rowSpacing, double gridPitch)
    {
        var comps = sheet.Components;
        var compById = comps.ToDictionary(c => c.InstanceId, StringComparer.OrdinalIgnoreCase);

        // Identify ground nets and build non-ground net adjacency.
        var compGroundPins = new Dictionary<string, HashSet<string>>(StringComparer.OrdinalIgnoreCase);
        var compSignalNets = new Dictionary<string, HashSet<string>>(StringComparer.OrdinalIgnoreCase);
        var netMembers = new Dictionary<string, List<string>>(StringComparer.OrdinalIgnoreCase);

        foreach (var comp in comps)
        {
            compGroundPins[comp.InstanceId] = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            compSignalNets[comp.InstanceId] = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        }

        foreach (var net in sheet.Nets)
        {
            bool isGnd = net.IsGlobalGround ||
                         string.Equals(net.NetName, "0", StringComparison.Ordinal) ||
                         string.Equals(net.NetName, "GND", StringComparison.OrdinalIgnoreCase);

            foreach (var pr in net.ConnectedPins)
            {
                if (!compById.ContainsKey(pr.InstanceId)) continue;
                if (isGnd)
                {
                    compGroundPins[pr.InstanceId].Add(pr.PinName);
                }
                else
                {
                    compSignalNets[pr.InstanceId].Add(net.NetName);
                    if (!netMembers.TryGetValue(net.NetName, out var list))
                    {
                        list = [];
                        netMembers[net.NetName] = list;
                    }
                    if (!list.Contains(pr.InstanceId, StringComparer.OrdinalIgnoreCase))
                    {
                        list.Add(pr.InstanceId);
                    }
                }
            }
        }

        // Seed BFS layer 0 at independent sources (or first component if none exist).
        var layers = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
        var queue = new Queue<string>();
        var seeds = comps
            .Where(c => c.DeviceKindId is "spice.vsrc" or "spice.isrc")
            .OrderBy(c => c.InstanceId, StringComparer.OrdinalIgnoreCase)
            .ToList();

        if (seeds.Count == 0)
        {
            seeds.Add(comps[0]);
        }

        foreach (var s in seeds)
        {
            if (layers.TryAdd(s.InstanceId, 0))
            {
                queue.Enqueue(s.InstanceId);
            }
        }

        while (queue.Count > 0)
        {
            string cur = queue.Dequeue();
            int nextLayer = layers[cur] + 1;
            foreach (var netName in compSignalNets[cur])
            {
                if (!netMembers.TryGetValue(netName, out var members)) continue;
                foreach (var nbr in members)
                {
                    if (layers.TryAdd(nbr, nextLayer))
                    {
                        queue.Enqueue(nbr);
                    }
                }
            }
        }

        int maxLayer = layers.Count > 0 ? layers.Values.Max() : 0;
        foreach (var c in comps)
        {
            if (!layers.ContainsKey(c.InstanceId))
            {
                layers[c.InstanceId] = maxLayer + 1;
            }
        }

        // Group and sort deterministically inside each topological column:
        // sources first, then series parts above grounded shunt parts, then by InstanceId.
        var grouped = comps
            .GroupBy(c => layers[c.InstanceId])
            .OrderBy(g => g.Key);

        var placed = new Dictionary<string, PlacedComponent>(StringComparer.OrdinalIgnoreCase);
        foreach (var col in grouped)
        {
            var ordered = col
                .OrderBy(c => c.DeviceKindId is "spice.vsrc" or "spice.isrc" ? 0 : 1)
                .ThenBy(c => compGroundPins[c.InstanceId].Count > 0 ? 1 : 0)
                .ThenBy(c => c.InstanceId, StringComparer.OrdinalIgnoreCase)
                .ToList();

            double rawX = 80.0 + col.Key * colSpacing;
            double snapX = Snap(rawX, gridPitch);

            for (int row = 0; row < ordered.Count; ++row)
            {
                var comp = ordered[row];
                double rawY = 100.0 + row * rowSpacing;
                double snapY = Snap(rawY, gridPitch);

                int rot = comp.RotationDegrees;
                if (TwoPinKinds.Contains(comp.DeviceKindId))
                {
                    var gndPins = compGroundPins[comp.InstanceId];
                    bool hasGndN = gndPins.Contains("n") || gndPins.Contains("2") || gndPins.Contains("k");
                    bool hasGndP = gndPins.Contains("p") || gndPins.Contains("1") || gndPins.Contains("a");
                    if (hasGndN && !hasGndP)
                    {
                        rot = 90;
                    }
                    else if (hasGndP && !hasGndN)
                    {
                        rot = 270;
                    }
                    else if (!hasGndN && !hasGndP)
                    {
                        rot = 0;
                    }
                }
                else
                {
                    rot = 0;
                }

                placed[comp.InstanceId] = comp with
                {
                    X = snapX,
                    Y = snapY,
                    RotationDegrees = rot
                };
            }
        }

        // Preserve original component list ordering.
        var newComps = comps.Select(c => placed[c.InstanceId]).ToList();
        return sheet with
        {
            Components = newComps,
            Nets = sheet.Nets.Select(n => n with { RoutedSegments = null }).ToList()
        };
    }

    private static double Snap(double v, double pitch) =>
        Math.Round(v / pitch, MidpointRounding.AwayFromZero) * pitch;
}
