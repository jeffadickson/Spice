using System.Globalization;

namespace Spice.Schematic;

/// <summary>
/// Axis-aligned keepout rectangle around a component body used by the obstacle-aware
/// orthogonal schematic router and gloss optimizer.
/// </summary>
public sealed record ComponentObstacle(
    string InstanceId,
    double MinX,
    double MinY,
    double MaxX,
    double MaxY);

/// <summary>
/// Recorded non-connecting perpendicular wire-over-wire crossing between two distinct nets,
/// rendered as a bridge/hop arc in schematic SVG output.
/// </summary>
public sealed record WireCrossing(
    double X,
    double Y,
    string HorizontalNetName,
    string VerticalNetName);

/// <summary>
/// Complete routed and glossed geometry for a single schematic net.
/// </summary>
public sealed record RoutedNetGeometry(
    string NetName,
    bool IsGlobalGround,
    IReadOnlyList<WireSegment> Segments,
    IReadOnlyList<(double X, double Y)> Junctions,
    double LabelX,
    double LabelY);

/// <summary>
/// Quantitative routing quality metrics reported before and after the routing gloss pass.
/// </summary>
public sealed record RoutingMetrics(
    int NetCount,
    int SegmentsBeforeGloss,
    int SegmentsAfterGloss,
    int BendCountBeforeGloss,
    int BendCountAfterGloss,
    double TotalWireLengthBeforeGloss,
    double TotalWireLengthAfterGloss,
    int CrossingCount,
    int JunctionCount,
    int ObstacleViolations);

/// <summary>
/// Full routed + glossed sheet layout produced by <see cref="SchematicWiringEngine"/>.
/// </summary>
public sealed record SheetRoutingPlan(
    IReadOnlyList<RoutedNetGeometry> Nets,
    IReadOnlyList<WireCrossing> Crossings,
    IReadOnlyList<ComponentObstacle> Obstacles,
    RoutingMetrics Metrics);

/// <summary>
/// Kind of automated wiring edit performed by <see cref="SchematicWiringEngine.AutoConnectSheet"/>
/// or <see cref="SchematicWiringEngine.AutoConnectComponentOnDrop"/>.
/// </summary>
public enum AutoConnectActionKind
{
    PinToPinTouch,
    PinToWireTap,
    InlineWireSplit,
    GroundRoleSnap,
    PortSnap,
    AlignedProximityWire
}

/// <summary>
/// Individual deterministic auto-connection edit recorded for UI status feedback and tests.
/// </summary>
public sealed record AutoConnectAction(
    AutoConnectActionKind Kind,
    string NetName,
    string Description,
    IReadOnlyList<PinRef> InvolvedPins);

/// <summary>
/// Configuration options for schematic auto-connection.
/// </summary>
public sealed record AutoConnectOptions(
    double PinTouchTolerance = 14.0,
    double WireTapTolerance = 10.0,
    bool EnableInlineWireSplit = true,
    bool MergeExistingNetsOnTouch = true,
    bool ConnectGroundRolePins = true,
    bool ConnectSheetPorts = true,
    bool ConnectAlignedFloatingPins = false,
    double AlignedFloatingMaxDistance = 80.0);

/// <summary>
/// Result returned by <see cref="SchematicWiringEngine.AutoConnectSheet"/> and
/// <see cref="SchematicWiringEngine.AutoConnectComponentOnDrop"/>.
/// </summary>
public sealed record AutoConnectResult(
    SchematicSheet UpdatedSheet,
    IReadOnlyList<AutoConnectAction> Actions,
    int PinsConnected,
    int NetsMerged,
    int WiresSplit);

/// <summary>
/// Result returned by <see cref="SchematicWiringEngine.GlossDocument"/>.
/// </summary>
public sealed record GlossResult(
    SchematicDocument UpdatedDocument,
    SheetRoutingPlan RoutingPlan);

/// <summary>
/// Deterministic CAD-grade schematic wiring engine providing:
/// 1. Smart auto-connection (pin-to-pin contact/proximity, pin-on-wire T-tap, inline 2-pin
///    wire splitting on component drop, ground-role/port snapping, and aligned floating-pin wiring).
/// 2. Obstacle-aware orthogonal routing (Manhattan Minimum Spanning Tree decomposition +
///    grid A* pathfinding with turn, obstacle, overlap, and crossing penalties + same-net Steiner reuse).
/// 3. Multi-pass routing gloss (collinear merge, spur/backtrack removal, U-turn detour straightening,
///    staircase L-collapse, parallel bus channel spreading, true T-junction detection, crossing hop
///    arc detection, and optimal net label placement).
/// </summary>
public static class SchematicWiringEngine
{
    private const double Eps = 1e-4;

    private readonly record struct GridPt(int X, int Y);

    private sealed class MutableNet
    {
        public string NetName { get; set; }
        public bool IsGlobalGround { get; set; }
        public List<PinRef> Pins { get; } = [];

        public MutableNet(string name, bool isGnd, IEnumerable<PinRef> pins)
        {
            NetName = name;
            IsGlobalGround = isGnd;
            foreach (var p in pins)
            {
                if (!Pins.Any(e => SamePin(e, p)))
                {
                    Pins.Add(p);
                }
            }
        }
    }

    private sealed record PinInfo(
        PinRef Ref,
        PlacedComponent Component,
        double X,
        double Y,
        double DirX,
        double DirY,
        string Role);

    // =========================================================================
    //  1. SMART AUTO-CONNECTION ENGINE
    // =========================================================================

    /// <summary>
    /// Automatically connects pins on <paramref name="droppedInstanceId"/> after a placement or
    /// drag-drop operation:
    /// - Inline 2-pin wire split when both pins of an unconnected 2-pin component land on the same routed wire.
    /// - Pin-to-pin contact/proximity connection when a dropped pin touches another component's pin.
    /// - Pin-to-wire T-tap when a floating pin lands directly on an existing routed wire segment.
    /// - Optional ground-role or sheet-port auto-connection.
    /// </summary>
    public static AutoConnectResult AutoConnectComponentOnDrop(
        SchematicDocument document,
        string? activeSheetId,
        string droppedInstanceId,
        ComponentLibraryStore? library = null,
        AutoConnectOptions? options = null)
    {
        var opts = options ?? new AutoConnectOptions();
        var sheet = SchematicCompiler.ResolveSheet(document, activeSheetId);
        var dropped = sheet.Components.FirstOrDefault(c =>
            string.Equals(c.InstanceId, droppedInstanceId, StringComparison.OrdinalIgnoreCase));
        if (dropped is null)
        {
            return new AutoConnectResult(sheet, [], 0, 0, 0);
        }

        // Compute pre-drop wire geometry WITHOUT the newly dropped component acting as an obstacle,
        // so inline wire splitting and pin-on-wire T-taps see the exact wire the part landed on.
        // Preserve any explicit RoutedSegments already stored on untouched nets.
        var preDropSheet = sheet with
        {
            Components = sheet.Components
                .Where(c => !string.Equals(c.InstanceId, dropped.InstanceId, StringComparison.OrdinalIgnoreCase))
                .ToList()
        };
        var computedPreDrop = RouteAndGlossSheet(document, preDropSheet, library);
        var preDropNets = computedPreDrop.Nets
            .Select(rn =>
            {
                var origNet = sheet.Nets.FirstOrDefault(n =>
                    string.Equals(n.NetName, rn.NetName, StringComparison.OrdinalIgnoreCase));
                if (origNet is { RoutedSegments.Count: > 0 } &&
                    !origNet.ConnectedPins.Any(p => string.Equals(p.InstanceId, dropped.InstanceId, StringComparison.OrdinalIgnoreCase)))
                {
                    return rn with { Segments = origNet.RoutedSegments };
                }
                return rn;
            })
            .ToList();
        var initialPlan = computedPreDrop with { Nets = preDropNets };
        var pins = CollectPinInfos(document, sheet, library);
        var droppedPins = pins.Where(p => string.Equals(p.Ref.InstanceId, dropped.InstanceId, StringComparison.OrdinalIgnoreCase)).ToList();
        var otherPins = pins.Where(p => !string.Equals(p.Ref.InstanceId, dropped.InstanceId, StringComparison.OrdinalIgnoreCase)).ToList();

        var nets = sheet.Nets.Select(n => new MutableNet(n.NetName, n.IsGlobalGround, n.ConnectedPins)).ToList();
        var actions = new List<AutoConnectAction>();
        int pinsConnected = 0;
        int netsMerged = 0;
        int wiresSplit = 0;

        // 1. Inline 2-pin wire split: if dropped component has exactly 2 currently unconnected pins
        //    and both lie along segments of the same existing routed net (with >= 2 existing pins),
        //    split that net into two nets and insert the 2-pin component in series.
        if (opts.EnableInlineWireSplit && droppedPins.Count == 2)
        {
            var p0 = droppedPins[0];
            var p1 = droppedPins[1];
            bool p0Free = FindNetOfPin(nets, p0.Ref) is null;
            bool p1Free = FindNetOfPin(nets, p1.Ref) is null;
            if (p0Free && p1Free)
            {
                var hitNet0 = FindNearestRoutedNet(initialPlan, p0.X, p0.Y, opts.WireTapTolerance);
                var hitNet1 = FindNearestRoutedNet(initialPlan, p1.X, p1.Y, opts.WireTapTolerance);
                if (hitNet0 is not null && hitNet1 is not null &&
                    string.Equals(hitNet0.NetName, hitNet1.NetName, StringComparison.OrdinalIgnoreCase))
                {
                    var targetNet = nets.FirstOrDefault(n =>
                        string.Equals(n.NetName, hitNet0.NetName, StringComparison.OrdinalIgnoreCase));
                    if (targetNet is not null && targetNet.Pins.Count >= 2)
                    {
                        var pinPosMap = otherPins.ToDictionary(p => PinKey(p.Ref), p => (p.X, p.Y), StringComparer.OrdinalIgnoreCase);
                        // Partition existing net pins by which side of the dropped component (p0 vs p1) they are closer to.
                        var side0 = new List<PinRef>();
                        var side1 = new List<PinRef>();
                        foreach (var existing in targetNet.Pins)
                        {
                            if (!pinPosMap.TryGetValue(PinKey(existing), out var ep))
                            {
                                side0.Add(existing);
                                continue;
                            }
                            double d0 = Dist(ep.X, ep.Y, p0.X, p0.Y);
                            double d1 = Dist(ep.X, ep.Y, p1.X, p1.Y);
                            if (d0 <= d1) side0.Add(existing);
                            else side1.Add(existing);
                        }

                        // Only split when pins actually lie on both sides of the inserted part.
                        if (side0.Count > 0 && side1.Count > 0)
                        {
                            var newNetName = NextUniqueNetName(nets, targetNet.IsGlobalGround ? "n" : $"{targetNet.NetName}_b");
                            targetNet.Pins.Clear();
                            targetNet.Pins.AddRange(side0);
                            targetNet.Pins.Add(p0.Ref);

                            var splitNet = new MutableNet(newNetName, isGnd: false, side1);
                            splitNet.Pins.Add(p1.Ref);
                            nets.Add(splitNet);

                            wiresSplit++;
                            pinsConnected += 2;
                            actions.Add(new AutoConnectAction(
                                AutoConnectActionKind.InlineWireSplit,
                                newNetName,
                                $"Inserted {dropped.InstanceId} inline on net '{targetNet.NetName}' (created '{newNetName}').",
                                [p0.Ref, p1.Ref]));
                        }
                    }
                }
            }
        }

        // 2. Pin-to-pin contact/proximity auto-connect for each dropped pin.
        foreach (var dp in droppedPins)
        {
            PinInfo? nearestOther = null;
            double bestDist = opts.PinTouchTolerance + 1e-6;
            foreach (var op in otherPins)
            {
                double d = Dist(dp.X, dp.Y, op.X, op.Y);
                if (d < bestDist)
                {
                    bestDist = d;
                    nearestOther = op;
                }
            }

            if (nearestOther is not null)
            {
                var (connected, merged, netName) = ConnectPinPair(
                    nets, dp.Ref, nearestOther.Ref, opts.MergeExistingNetsOnTouch);
                if (connected > 0 || merged > 0)
                {
                    pinsConnected += connected;
                    netsMerged += merged;
                    actions.Add(new AutoConnectAction(
                        AutoConnectActionKind.PinToPinTouch,
                        netName,
                        $"Auto-connected {dp.Ref.InstanceId}.{dp.Ref.PinName} to {nearestOther.Ref.InstanceId}.{nearestOther.Ref.PinName} on net '{netName}'.",
                        [dp.Ref, nearestOther.Ref]));
                    continue;
                }
            }

            // 3. Pin-on-wire T-tap: if still unconnected, check if pin sits directly on an existing routed wire.
            if (FindNetOfPin(nets, dp.Ref) is null)
            {
                var hitNet = FindNearestRoutedNet(initialPlan, dp.X, dp.Y, opts.WireTapTolerance);
                if (hitNet is not null)
                {
                    var targetNet = nets.FirstOrDefault(n =>
                        string.Equals(n.NetName, hitNet.NetName, StringComparison.OrdinalIgnoreCase));
                    if (targetNet is not null)
                    {
                        targetNet.Pins.Add(dp.Ref);
                        pinsConnected++;
                        actions.Add(new AutoConnectAction(
                            AutoConnectActionKind.PinToWireTap,
                            targetNet.NetName,
                            $"Tapped {dp.Ref.InstanceId}.{dp.Ref.PinName} onto wire net '{targetNet.NetName}'.",
                            [dp.Ref]));
                    }
                }
            }
        }

        // 4. Optional SheetPort snap for still-unconnected dropped pins.
        if (opts.ConnectSheetPorts && sheet.Ports is { Count: > 0 })
        {
            foreach (var dp in droppedPins)
            {
                if (FindNetOfPin(nets, dp.Ref) is not null) continue;
                var port = sheet.Ports.FirstOrDefault(pt => Dist(dp.X, dp.Y, pt.X, pt.Y) <= opts.PinTouchTolerance * 1.5);
                if (port is not null)
                {
                    var net = GetOrCreateNet(nets, port.Name, isGnd: string.Equals(port.Name, "0", StringComparison.Ordinal));
                    net.Pins.Add(dp.Ref);
                    pinsConnected++;
                    actions.Add(new AutoConnectAction(
                        AutoConnectActionKind.PortSnap,
                        net.NetName,
                        $"Snapped {dp.Ref.InstanceId}.{dp.Ref.PinName} to sheet port '{port.Name}'.",
                        [dp.Ref]));
                }
            }
        }

        var updatedSheet = BuildUpdatedSheet(sheet, nets);
        return new AutoConnectResult(updatedSheet, actions, pinsConnected, netsMerged, wiresSplit);
    }

    /// <summary>
    /// Runs full sheet-level deterministic auto-connection:
    /// 1. Pin-to-pin contact/proximity across all components.
    /// 2. Pin-to-wire T-taps for floating pins lying on routed wire segments.
    /// 3. Sheet-port snapping for floating pins near hierarchical ports.
    /// 4. Ground-role pin snapping (e.g. pins with role "ground" or named "gnd"/"vss").
    /// 5. Optional aligned proximity wiring between remaining facing/collinear floating pins.
    /// </summary>
    public static AutoConnectResult AutoConnectSheet(
        SchematicDocument document,
        string? activeSheetId = null,
        ComponentLibraryStore? library = null,
        AutoConnectOptions? options = null)
    {
        var opts = options ?? new AutoConnectOptions(ConnectAlignedFloatingPins: true);
        var sheet = SchematicCompiler.ResolveSheet(document, activeSheetId);
        var initialPlan = RouteAndGlossSheet(document, sheet, library);
        var pins = CollectPinInfos(document, sheet, library);
        var nets = sheet.Nets.Select(n => new MutableNet(n.NetName, n.IsGlobalGround, n.ConnectedPins)).ToList();

        var actions = new List<AutoConnectAction>();
        int pinsConnected = 0;
        int netsMerged = 0;

        // 1. Pin-to-pin contact/proximity across all distinct component pairs.
        for (int i = 0; i < pins.Count; ++i)
        {
            for (int j = i + 1; j < pins.Count; ++j)
            {
                if (string.Equals(pins[i].Ref.InstanceId, pins[j].Ref.InstanceId, StringComparison.OrdinalIgnoreCase))
                {
                    continue;
                }
                if (Dist(pins[i].X, pins[i].Y, pins[j].X, pins[j].Y) <= opts.PinTouchTolerance)
                {
                    var (c, m, netName) = ConnectPinPair(
                        nets, pins[i].Ref, pins[j].Ref, opts.MergeExistingNetsOnTouch);
                    if (c > 0 || m > 0)
                    {
                        pinsConnected += c;
                        netsMerged += m;
                        actions.Add(new AutoConnectAction(
                            AutoConnectActionKind.PinToPinTouch,
                            netName,
                            $"Connected touching pins {pins[i].Ref.InstanceId}.{pins[i].Ref.PinName} & {pins[j].Ref.InstanceId}.{pins[j].Ref.PinName} on '{netName}'.",
                            [pins[i].Ref, pins[j].Ref]));
                    }
                }
            }
        }

        // 2. Pin-on-wire T-tap for floating pins.
        foreach (var p in pins)
        {
            if (FindNetOfPin(nets, p.Ref) is not null) continue;
            var hit = FindNearestRoutedNet(initialPlan, p.X, p.Y, opts.WireTapTolerance);
            if (hit is not null)
            {
                var target = nets.FirstOrDefault(n =>
                    string.Equals(n.NetName, hit.NetName, StringComparison.OrdinalIgnoreCase));
                if (target is not null)
                {
                    target.Pins.Add(p.Ref);
                    pinsConnected++;
                    actions.Add(new AutoConnectAction(
                        AutoConnectActionKind.PinToWireTap,
                        target.NetName,
                        $"Tapped floating pin {p.Ref.InstanceId}.{p.Ref.PinName} onto net '{target.NetName}'.",
                        [p.Ref]));
                }
            }
        }

        // 3. Sheet port snapping for floating pins.
        if (opts.ConnectSheetPorts && sheet.Ports is { Count: > 0 })
        {
            foreach (var p in pins)
            {
                if (FindNetOfPin(nets, p.Ref) is not null) continue;
                var port = sheet.Ports.FirstOrDefault(pt => Dist(p.X, p.Y, pt.X, pt.Y) <= Math.Max(opts.PinTouchTolerance * 1.5, sheet.GridPitch * 1.5));
                if (port is not null)
                {
                    var target = GetOrCreateNet(nets, port.Name, isGnd: string.Equals(port.Name, "0", StringComparison.Ordinal));
                    target.Pins.Add(p.Ref);
                    pinsConnected++;
                    actions.Add(new AutoConnectAction(
                        AutoConnectActionKind.PortSnap,
                        target.NetName,
                        $"Connected {p.Ref.InstanceId}.{p.Ref.PinName} to port '{port.Name}'.",
                        [p.Ref]));
                }
            }
        }

        // 4. Ground-role pin snapping (e.g. regulator gnd pin or vss pin).
        if (opts.ConnectGroundRolePins)
        {
            var gndNet = nets.FirstOrDefault(n => n.IsGlobalGround || string.Equals(n.NetName, "0", StringComparison.Ordinal));
            if (gndNet is not null)
            {
                foreach (var p in pins)
                {
                    if (FindNetOfPin(nets, p.Ref) is not null) continue;
                    var roleLow = p.Role.ToLowerInvariant();
                    var pinLow = p.Ref.PinName.ToLowerInvariant();
                    if (roleLow is "ground" or "gnd" || pinLow is "gnd" or "vss" or "0")
                    {
                        gndNet.Pins.Add(p.Ref);
                        pinsConnected++;
                        actions.Add(new AutoConnectAction(
                            AutoConnectActionKind.GroundRoleSnap,
                            gndNet.NetName,
                            $"Connected ground pin {p.Ref.InstanceId}.{p.Ref.PinName} to '{gndNet.NetName}'.",
                            [p.Ref]));
                    }
                }
            }
        }

        // 5. Aligned floating-pin proximity auto-wiring (greedy nearest clear H/V aligned pairs).
        if (opts.ConnectAlignedFloatingPins && opts.AlignedFloatingMaxDistance > 0.0)
        {
            var obstacles = BuildComponentObstacles(document, sheet, library);
            var candidatePairs = new List<(double Dist, PinInfo A, PinInfo B)>();
            var alignTol = Math.Max(4.0, sheet.GridPitch * 0.25);

            for (int i = 0; i < pins.Count; ++i)
            {
                if (FindNetOfPin(nets, pins[i].Ref) is not null) continue;
                for (int j = i + 1; j < pins.Count; ++j)
                {
                    if (FindNetOfPin(nets, pins[j].Ref) is not null) continue;
                    if (string.Equals(pins[i].Ref.InstanceId, pins[j].Ref.InstanceId, StringComparison.OrdinalIgnoreCase))
                    {
                        continue;
                    }
                    bool horizAligned = Math.Abs(pins[i].Y - pins[j].Y) <= alignTol;
                    bool vertAligned = Math.Abs(pins[i].X - pins[j].X) <= alignTol;
                    if (!horizAligned && !vertAligned) continue;

                    double d = Dist(pins[i].X, pins[i].Y, pins[j].X, pins[j].Y);
                    if (d <= opts.AlignedFloatingMaxDistance &&
                        !SegmentHitsAnyObstacle(pins[i].X, pins[i].Y, pins[j].X, pins[j].Y, obstacles,
                            pins[i].Ref.InstanceId, pins[j].Ref.InstanceId))
                    {
                        candidatePairs.Add((d, pins[i], pins[j]));
                    }
                }
            }

            foreach (var (_, a, b) in candidatePairs.OrderBy(c => c.Dist))
            {
                if (FindNetOfPin(nets, a.Ref) is not null || FindNetOfPin(nets, b.Ref) is not null)
                {
                    continue;
                }
                var (c, m, netName) = ConnectPinPair(nets, a.Ref, b.Ref, mergeExisting: false);
                if (c > 0)
                {
                    pinsConnected += c;
                    netsMerged += m;
                    actions.Add(new AutoConnectAction(
                        AutoConnectActionKind.AlignedProximityWire,
                        netName,
                        $"Auto-wired aligned floating pins {a.Ref.InstanceId}.{a.Ref.PinName} ↔ {b.Ref.InstanceId}.{b.Ref.PinName} on '{netName}'.",
                        [a.Ref, b.Ref]));
                }
            }
        }

        var updatedSheet = BuildUpdatedSheet(sheet, nets);
        return new AutoConnectResult(updatedSheet, actions, pinsConnected, netsMerged, WiresSplit: 0);
    }

    // =========================================================================
    //  2. OBSTACLE-AWARE ORTHOGONAL ROUTER & MULTI-PASS GLOSS ENGINE
    // =========================================================================

    /// <summary>
    /// Routes all nets on the active sheet with MST + obstacle-aware A* orthogonal pathfinding,
    /// applies the multi-pass routing gloss optimizer, and persists the glossed segments onto
    /// <see cref="WireNet.RoutedSegments"/> in the returned document.
    /// </summary>
    public static GlossResult GlossDocument(
        SchematicDocument document,
        string? activeSheetId = null,
        ComponentLibraryStore? library = null)
    {
        var sheet = SchematicCompiler.ResolveSheet(document, activeSheetId);
        var plan = RouteAndGlossSheet(document, sheet, library);
        var routedByName = plan.Nets.ToDictionary(n => n.NetName, n => n.Segments, StringComparer.OrdinalIgnoreCase);

        var glossedNets = sheet.Nets
            .Select(n => routedByName.TryGetValue(n.NetName, out var segs)
                ? n with { RoutedSegments = segs }
                : n)
            .ToList();
        var updatedSheet = sheet with { Nets = glossedNets };

        var updatedDoc = ReplaceSheet(document, updatedSheet);
        return new GlossResult(updatedDoc, plan);
    }

    /// <summary>
    /// Computes deterministic obstacle-aware orthogonal routes + multi-pass glossing for
    /// every net on <paramref name="sheet"/>. Used directly by <see cref="SchematicCompiler.ExportSvg"/>
    /// and <see cref="GlossDocument"/>.
    /// </summary>
    public static SheetRoutingPlan RouteAndGlossSheet(
        SchematicDocument document,
        SchematicSheet sheet,
        ComponentLibraryStore? library = null)
    {
        var grid = sheet.GridPitch > 1.0 ? sheet.GridPitch : 20.0;
        var compMap = sheet.Components.ToDictionary(c => c.InstanceId, StringComparer.Ordinal);
        var obstacles = BuildComponentObstacles(document, sheet, library);

        // Compute routing grid bounds covering all components and pins with generous detour margin.
        var allPins = CollectPinInfos(document, sheet, library);
        double minX = sheet.Components.Count > 0 ? sheet.Components.Min(c => c.X) - 100.0 : 0.0;
        double minY = sheet.Components.Count > 0 ? sheet.Components.Min(c => c.Y) - 100.0 : 0.0;
        double maxX = sheet.Components.Count > 0 ? sheet.Components.Max(c => c.X) + 100.0 : 400.0;
        double maxY = sheet.Components.Count > 0 ? sheet.Components.Max(c => c.Y) + 100.0 : 300.0;
        foreach (var p in allPins)
        {
            minX = Math.Min(minX, p.X - 4.0 * grid);
            minY = Math.Min(minY, p.Y - 4.0 * grid);
            maxX = Math.Max(maxX, p.X + 4.0 * grid);
            maxY = Math.Max(maxY, p.Y + 4.0 * grid);
        }

        int gxMin = (int)Math.Floor(minX / grid) - 2;
        int gyMin = (int)Math.Floor(minY / grid) - 2;
        int gxMax = (int)Math.Ceiling(maxX / grid) + 2;
        int gyMax = (int)Math.Ceiling(maxY / grid) + 2;

        // Guard against extreme pathological coordinates so A* stays fast and bounded.
        if (gxMax - gxMin > 180)
        {
            var cx = (gxMin + gxMax) / 2;
            gxMin = cx - 90;
            gxMax = cx + 90;
        }
        if (gyMax - gyMin > 140)
        {
            var cy = (gyMin + gyMax) / 2;
            gyMin = cy - 70;
            gyMax = cy + 70;
        }

        // Precompute blocked grid cells inside component body obstacles.
        var blockedCells = new HashSet<GridPt>();
        foreach (var obs in obstacles)
        {
            int x0 = (int)Math.Ceiling((obs.MinX + 1.0) / grid);
            int x1 = (int)Math.Floor((obs.MaxX - 1.0) / grid);
            int y0 = (int)Math.Ceiling((obs.MinY + 1.0) / grid);
            int y1 = (int)Math.Floor((obs.MaxY - 1.0) / grid);
            for (int gx = x0; gx <= x1; ++gx)
            {
                for (int gy = y0; gy <= y1; ++gy)
                {
                    blockedCells.Add(new GridPt(gx, gy));
                }
            }
        }

        // Track occupied grid edges per net so later nets avoid collinear overlaps and minimize crossings.
        // Key: canonical undirected unit grid edge ((x1,y1),(x2,y2)) -> owner net name.
        var occupiedEdges = new Dictionary<(GridPt A, GridPt B), string>();
        var occupiedNodes = new Dictionary<GridPt, HashSet<string>>();

        // Route shorter/signal nets first, global ground rail last (keeps signal paths crisp & straight).
        var orderedNets = sheet.Nets
            .Select((n, idx) => (Net: n, Index: idx))
            .OrderBy(item => item.Net.IsGlobalGround ? 1 : 0)
            .ThenBy(item => item.Net.ConnectedPins.Count)
            .ThenBy(item => item.Index)
            .ToList();

        var rawSegmentsByNet = new Dictionary<string, List<WireSegment>>(StringComparer.OrdinalIgnoreCase);
        var pinCoordsByNet = new Dictionary<string, List<(double X, double Y)>>(StringComparer.OrdinalIgnoreCase);

        int segmentsBeforeGloss = 0;
        int bendsBeforeGloss = 0;
        double lengthBeforeGloss = 0.0;

        foreach (var (net, _) in orderedNets)
        {
            var netPins = new List<(double X, double Y, GridPt Stub, double StubX, double StubY, string InstId)>();
            foreach (var pr in net.ConnectedPins)
            {
                if (!compMap.TryGetValue(pr.InstanceId, out var c)) continue;
                var part = SchematicCompiler.ResolveCustomPart(document, c, library);
                var (px, py) = SchematicCompiler.GetPinWorldPosition(c, pr.PinName, part);
                var (dx, dy) = GetPinExitDirection(c, px, py);
                var stubGrid = ComputePinExitGridPoint(px, py, dx, dy, grid, gxMin, gxMax, gyMin, gyMax);
                netPins.Add((px, py, stubGrid, stubGrid.X * grid, stubGrid.Y * grid, c.InstanceId));
            }

            pinCoordsByNet[net.NetName] = netPins.Select(p => (p.X, p.Y)).ToList();
            var segs = new List<WireSegment>();

            if (netPins.Count >= 2)
            {
                // Build Manhattan Minimum Spanning Tree over the net's pin exit stubs.
                var mstEdges = BuildManhattanMst(netPins.Select(p => (p.StubX, p.StubY)).ToList());
                var sameNetEdges = new HashSet<(GridPt A, GridPt B)>();

                // Add exact pin-to-stub straight lead extensions.
                foreach (var np in netPins)
                {
                    if (Dist(np.X, np.Y, np.StubX, np.StubY) > Eps)
                    {
                        AddOrthogonalConnector(segs, np.X, np.Y, np.StubX, np.StubY);
                    }
                }

                foreach (var (u, v) in mstEdges)
                {
                    var start = netPins[u].Stub;
                    var goal = netPins[v].Stub;
                    var path = FindOrthogonalPathAStar(
                        start, goal, net.NetName,
                        gxMin, gxMax, gyMin, gyMax,
                        blockedCells, occupiedEdges, occupiedNodes, sameNetEdges);

                    for (int k = 1; k < path.Count; ++k)
                    {
                        var a = path[k - 1];
                        var b = path[k];
                        var edge = CanonicalEdge(a, b);
                        sameNetEdges.Add(edge);
                        occupiedEdges.TryAdd(edge, net.NetName);
                        MarkOccupiedNode(occupiedNodes, a, net.NetName);
                        MarkOccupiedNode(occupiedNodes, b, net.NetName);
                        segs.Add(new WireSegment(a.X * grid, a.Y * grid, b.X * grid, b.Y * grid));
                    }
                }
            }

            segmentsBeforeGloss += segs.Count;
            bendsBeforeGloss += CountBends(segs);
            lengthBeforeGloss += ComputeTotalLength(segs);
            rawSegmentsByNet[net.NetName] = segs;
        }

        // ---- MULTI-PASS ROUTING GLOSS OPTIMIZER ----
        var glossedByNet = new Dictionary<string, List<WireSegment>>(StringComparer.OrdinalIgnoreCase);
        foreach (var net in sheet.Nets)
        {
            var raw = rawSegmentsByNet.GetValueOrDefault(net.NetName) ?? [];
            var otherSegs = rawSegmentsByNet
                .Where(kv => !string.Equals(kv.Key, net.NetName, StringComparison.OrdinalIgnoreCase))
                .SelectMany(kv => kv.Value)
                .ToList();
            var pinsForNet = pinCoordsByNet.GetValueOrDefault(net.NetName) ?? [];
            glossedByNet[net.NetName] = GlossNetSegments(raw, pinsForNet, obstacles, otherSegs, grid);
        }

        // Pass 4: Parallel channel separation (nudge overlapping parallel middle segments of different nets).
        SpreadParallelOverlaps(glossedByNet, pinCoordsByNet, obstacles, grid);

        // Finalize collinear cleanup, detect true T-junctions, crossing bridge arcs, and optimal label placement.
        var crossings = DetectCrossings(sheet.Nets, glossedByNet);
        var routedNets = new List<RoutedNetGeometry>(sheet.Nets.Count);
        int segmentsAfterGloss = 0;
        int bendsAfterGloss = 0;
        double lengthAfterGloss = 0.0;
        int totalJunctions = 0;
        int obstacleViolations = 0;

        foreach (var net in sheet.Nets)
        {
            var finalSegs = MergeCollinearAndDeduplicate(glossedByNet.GetValueOrDefault(net.NetName) ?? []);
            var pinsForNet = pinCoordsByNet.GetValueOrDefault(net.NetName) ?? [];
            var junctions = DetectJunctions(finalSegs, pinsForNet);
            var (lx, ly) = ChooseOptimalLabelAnchor(finalSegs, pinsForNet, obstacles);

            segmentsAfterGloss += finalSegs.Count;
            bendsAfterGloss += CountBends(finalSegs);
            lengthAfterGloss += ComputeTotalLength(finalSegs);
            totalJunctions += junctions.Count;
            obstacleViolations += CountObstacleViolations(finalSegs, obstacles);

            routedNets.Add(new RoutedNetGeometry(net.NetName, net.IsGlobalGround, finalSegs, junctions, lx, ly));
        }

        var metrics = new RoutingMetrics(
            NetCount: sheet.Nets.Count,
            SegmentsBeforeGloss: segmentsBeforeGloss,
            SegmentsAfterGloss: segmentsAfterGloss,
            BendCountBeforeGloss: bendsBeforeGloss,
            BendCountAfterGloss: bendsAfterGloss,
            TotalWireLengthBeforeGloss: Math.Round(lengthBeforeGloss, 2),
            TotalWireLengthAfterGloss: Math.Round(lengthAfterGloss, 2),
            CrossingCount: crossings.Count,
            JunctionCount: totalJunctions,
            ObstacleViolations: obstacleViolations);

        return new SheetRoutingPlan(routedNets, crossings, obstacles, metrics);
    }

    // =========================================================================
    //  GLOSSING PASSES (Collinear Merge, Spur Trim, U-Turn Unwind, L-Collapse, Channel Spread)
    // =========================================================================

    /// <summary>
    /// Runs the complete single-net routing gloss pipeline on raw orthogonal segments:
    /// 1. Deduplicate and merge consecutive collinear segments.
    /// 2. Trim dead-end backtrack spurs not terminating at a pin or junction.
    /// 3. Extract maximal degree-2 polyline chains and straighten U-turn detours &amp; staircases.
    /// 4. Final collinear merge and canonical segment ordering.
    /// </summary>
    public static List<WireSegment> GlossNetSegments(
        IReadOnlyList<WireSegment> rawSegments,
        IReadOnlyList<(double X, double Y)> pinPositions,
        IReadOnlyList<ComponentObstacle> obstacles,
        IReadOnlyList<WireSegment> otherNetSegments,
        double gridPitch = 20.0)
    {
        if (rawSegments.Count == 0) return [];

        // Iterate passes to fixed point (bounded at 4 iterations) so cascading simplifications
        // (e.g., spur removal exposing a collapsible staircase or U-turn) converge in one call
        // and guarantee idempotence: Gloss(Gloss(S)) == Gloss(S).
        var segs = MergeCollinearAndDeduplicate(rawSegments);
        for (int iter = 0; iter < 4; ++iter)
        {
            int prevCount = segs.Count;
            double prevLen = ComputeTotalLength(segs);

            // Step 1: Trim dangling non-pin dead-end spurs (backtrack loops / A->B->A artifacts).
            segs = TrimDeadEndSpurs(segs, pinPositions);

            // Step 2: Decompose into maximal polyline chains between pins/junctions and straighten each chain.
            var chains = ExtractChains(segs, pinPositions);
            var glossedSegs = new List<WireSegment>();
            foreach (var chain in chains)
            {
                var simplified = SimplifyPolylineChain(chain, obstacles, otherNetSegments, gridPitch);
                for (int i = 1; i < simplified.Count; ++i)
                {
                    var a = simplified[i - 1];
                    var b = simplified[i];
                    if (Dist(a.X, a.Y, b.X, b.Y) > Eps)
                    {
                        glossedSegs.Add(new WireSegment(a.X, a.Y, b.X, b.Y));
                    }
                }
            }

            // Step 3: Collinear merge & canonical deduplication.
            segs = MergeCollinearAndDeduplicate(glossedSegs);

            double newLen = ComputeTotalLength(segs);
            if (segs.Count >= prevCount && newLen >= prevLen - 1e-6)
            {
                break;
            }
        }

        return segs;
    }

    private static List<(double X, double Y)> SimplifyPolylineChain(
        List<(double X, double Y)> pts,
        IReadOnlyList<ComponentObstacle> obstacles,
        IReadOnlyList<WireSegment> otherNetSegments,
        double gridPitch)
    {
        var cur = RemoveCollinearVertices(pts);
        if (cur.Count <= 2) return cur;

        // Pass A: Direct 1-bend L-collapse for multi-bend staircases (4+ vertices) when clear.
        if (cur.Count >= 4)
        {
            var s = cur[0];
            var e = cur[^1];
            var candHV = new List<(double X, double Y)> { s, (e.X, s.Y), e };
            var candVH = new List<(double X, double Y)> { s, (s.X, e.Y), e };
            if (IsPolylineClear(candHV, obstacles, otherNetSegments))
            {
                return RemoveCollinearVertices(candHV);
            }
            if (IsPolylineClear(candVH, obstacles, otherNetSegments))
            {
                return RemoveCollinearVertices(candVH);
            }
        }

        // Pass B: Iterative sliding-window U-turn detour unwinding & local staircase collapse.
        bool changed = true;
        int guard = 0;
        while (changed && guard++ < 16)
        {
            changed = false;
            cur = RemoveCollinearVertices(cur);
            if (cur.Count < 4) break;

            // Try collapsing any 4-vertex sub-chain (p[i] -> p[i+1] -> p[i+2] -> p[i+3]) into a single L-bend.
            for (int i = 0; i + 3 < cur.Count; ++i)
            {
                var a = cur[i];
                var d = cur[i + 3];
                var c1 = new List<(double X, double Y)> { a, (d.X, a.Y), d };
                var c2 = new List<(double X, double Y)> { a, (a.X, d.Y), d };
                List<(double X, double Y)>? best = null;
                if (IsPolylineClear(c1, obstacles, otherNetSegments)) best = c1;
                else if (IsPolylineClear(c2, obstacles, otherNetSegments)) best = c2;

                if (best is not null)
                {
                    var next = new List<(double X, double Y)>(cur.Count);
                    for (int k = 0; k < i; ++k) next.Add(cur[k]);
                    next.AddRange(best);
                    for (int k = i + 4; k < cur.Count; ++k) next.Add(cur[k]);
                    var cleaned = RemoveCollinearVertices(next);
                    if (cleaned.Count < cur.Count || PolylineLength(cleaned) < PolylineLength(cur) - Eps)
                    {
                        cur = cleaned;
                        changed = true;
                        break;
                    }
                }
            }

            if (changed) continue;

            // Try sliding the middle bar of a 3-segment Z/U-shape to shorten a U-turn detour.
            for (int i = 0; i + 3 < cur.Count; ++i)
            {
                var p0 = cur[i];
                var p1 = cur[i + 1];
                var p2 = cur[i + 2];
                var p3 = cur[i + 3];

                // Horizontal-Vertical-Horizontal U-turn: p0->p1 and p2->p3 both horizontal, opposite direction
                if (IsHoriz(p0, p1) && IsVert(p1, p2) && IsHoriz(p2, p3))
                {
                    double dir1 = p1.X - p0.X;
                    double dir2 = p3.X - p2.X;
                    if (dir1 * dir2 < -Eps)
                    {
                        // Pull the vertical bar inward toward the closer outer endpoint.
                        double pullX = Math.Abs(p0.X - p1.X) <= Math.Abs(p3.X - p2.X) ? p0.X : p3.X;
                        pullX = Math.Round(pullX / gridPitch) * gridPitch;
                        var cand = new List<(double X, double Y)> { p0, (pullX, p0.Y), (pullX, p3.Y), p3 };
                        if (PolylineLength(cand) < PolylineLength([p0, p1, p2, p3]) - Eps &&
                            IsPolylineClear(cand, obstacles, otherNetSegments))
                        {
                            var next = new List<(double X, double Y)>();
                            for (int k = 0; k < i; ++k) next.Add(cur[k]);
                            next.AddRange(cand);
                            for (int k = i + 4; k < cur.Count; ++k) next.Add(cur[k]);
                            cur = RemoveCollinearVertices(next);
                            changed = true;
                            break;
                        }
                    }
                }
                // Vertical-Horizontal-Vertical U-turn
                else if (IsVert(p0, p1) && IsHoriz(p1, p2) && IsVert(p2, p3))
                {
                    double dir1 = p1.Y - p0.Y;
                    double dir2 = p3.Y - p2.Y;
                    if (dir1 * dir2 < -Eps)
                    {
                        double pullY = Math.Abs(p0.Y - p1.Y) <= Math.Abs(p3.Y - p2.Y) ? p0.Y : p3.Y;
                        pullY = Math.Round(pullY / gridPitch) * gridPitch;
                        var cand = new List<(double X, double Y)> { p0, (p0.X, pullY), (p3.X, pullY), p3 };
                        if (PolylineLength(cand) < PolylineLength([p0, p1, p2, p3]) - Eps &&
                            IsPolylineClear(cand, obstacles, otherNetSegments))
                        {
                            var next = new List<(double X, double Y)>();
                            for (int k = 0; k < i; ++k) next.Add(cur[k]);
                            next.AddRange(cand);
                            for (int k = i + 4; k < cur.Count; ++k) next.Add(cur[k]);
                            cur = RemoveCollinearVertices(next);
                            changed = true;
                            break;
                        }
                    }
                }
            }
        }

        return RemoveCollinearVertices(cur);
    }

    /// <summary>
    /// Nudges collinearly overlapping middle segments of distinct nets onto adjacent free grid
    /// channels so parallel bus wires remain visually separated and unambiguous.
    /// </summary>
    private static void SpreadParallelOverlaps(
        Dictionary<string, List<WireSegment>> glossedByNet,
        Dictionary<string, List<(double X, double Y)>> pinCoordsByNet,
        IReadOnlyList<ComponentObstacle> obstacles,
        double grid)
    {
        var netNames = glossedByNet.Keys.OrderBy(k => k, StringComparer.OrdinalIgnoreCase).ToList();
        for (int a = 0; a < netNames.Count; ++a)
        {
            for (int b = a + 1; b < netNames.Count; ++b)
            {
                var segsA = glossedByNet[netNames[a]];
                var segsB = glossedByNet[netNames[b]];
                var pinsB = pinCoordsByNet.GetValueOrDefault(netNames[b]) ?? [];

                for (int ib = 0; ib < segsB.Count; ++ib)
                {
                    var sb = segsB[ib];
                    bool overlapsA = segsA.Any(sa => SegmentsCollinearOverlap(sa, sb));
                    if (!overlapsA) continue;

                    // Do not shift a segment that directly terminates at a pin.
                    bool touchesPin = pinsB.Any(p =>
                        Dist(p.X, p.Y, sb.X1, sb.Y1) < 1.0 || Dist(p.X, p.Y, sb.X2, sb.Y2) < 1.0);
                    if (touchesPin) continue;

                    bool horiz = Math.Abs(sb.Y1 - sb.Y2) < Eps;
                    bool vert = Math.Abs(sb.X1 - sb.X2) < Eps;
                    if (!horiz && !vert) continue;

                    var otherSegs = glossedByNet
                        .Where(kv => !string.Equals(kv.Key, netNames[b], StringComparison.OrdinalIgnoreCase))
                        .SelectMany(kv => kv.Value)
                        .ToList();

                    foreach (double delta in new[] { grid, -grid, 2.0 * grid, -2.0 * grid })
                    {
                        var shifted = horiz
                            ? new WireSegment(sb.X1, sb.Y1 + delta, sb.X2, sb.Y2 + delta)
                            : new WireSegment(sb.X1 + delta, sb.Y1, sb.X2 + delta, sb.Y2);
                        var jog1 = new WireSegment(sb.X1, sb.Y1, shifted.X1, shifted.Y1);
                        var jog2 = new WireSegment(shifted.X2, shifted.Y2, sb.X2, sb.Y2);

                        if (!SegmentHitsAnyObstacle(shifted.X1, shifted.Y1, shifted.X2, shifted.Y2, obstacles) &&
                            !otherSegs.Any(os => SegmentsCollinearOverlap(os, shifted)))
                        {
                            segsB[ib] = shifted;
                            segsB.Add(jog1);
                            segsB.Add(jog2);
                            break;
                        }
                    }
                }
            }
        }
    }

    // =========================================================================
    //  A* ORTHOGONAL PATHFINDER & MANHATTAN MST
    // =========================================================================

    private static List<(int U, int V)> BuildManhattanMst(IReadOnlyList<(double X, double Y)> pts)
    {
        int n = pts.Count;
        var edges = new List<(int U, int V)>(Math.Max(0, n - 1));
        if (n < 2) return edges;

        var inTree = new bool[n];
        var minDist = new double[n];
        var parent = new int[n];
        Array.Fill(minDist, double.PositiveInfinity);
        Array.Fill(parent, -1);
        minDist[0] = 0.0;

        for (int step = 0; step < n; ++step)
        {
            int u = -1;
            double best = double.PositiveInfinity;
            for (int i = 0; i < n; ++i)
            {
                if (!inTree[i] && minDist[i] < best)
                {
                    best = minDist[i];
                    u = i;
                }
            }
            if (u < 0) break;
            inTree[u] = true;
            if (parent[u] >= 0)
            {
                edges.Add((parent[u], u));
            }
            for (int v = 0; v < n; ++v)
            {
                if (inTree[v]) continue;
                double d = Math.Abs(pts[u].X - pts[v].X) + Math.Abs(pts[u].Y - pts[v].Y);
                if (d < minDist[v])
                {
                    minDist[v] = d;
                    parent[v] = u;
                }
            }
        }
        return edges;
    }

    private static List<GridPt> FindOrthogonalPathAStar(
        GridPt start,
        GridPt goal,
        string netName,
        int gxMin,
        int gxMax,
        int gyMin,
        int gyMax,
        HashSet<GridPt> blockedCells,
        Dictionary<(GridPt A, GridPt B), string> occupiedEdges,
        Dictionary<GridPt, HashSet<string>> occupiedNodes,
        HashSet<(GridPt A, GridPt B)> sameNetEdges)
    {
        if (start == goal) return [start];

        // State = (GridPt, incomingDir: 0=none, 1=H, 2=V)
        var open = new PriorityQueue<(GridPt Pt, int Dir), double>();
        var gScore = new Dictionary<(GridPt Pt, int Dir), double>();
        var cameFrom = new Dictionary<(GridPt Pt, int Dir), (GridPt Pt, int Dir)>();

        var startState = (start, 0);
        gScore[startState] = 0.0;
        open.Enqueue(startState, Manhattan(start, goal));

        ReadOnlySpan<(int Dx, int Dy, int Dir)> dirs =
        [
            (1, 0, 1), (-1, 0, 1), (0, 1, 2), (0, -1, 2)
        ];

        (GridPt Pt, int Dir)? goalState = null;
        int expansions = 0;
        const int maxExpansions = 16000;

        while (open.TryDequeue(out var current, out _))
        {
            if (current.Pt == goal)
            {
                goalState = current;
                break;
            }
            if (++expansions > maxExpansions) break;

            double curG = gScore[current];
            foreach (var (dx, dy, dir) in dirs)
            {
                var nextPt = new GridPt(current.Pt.X + dx, current.Pt.Y + dy);
                if (nextPt.X < gxMin || nextPt.X > gxMax || nextPt.Y < gyMin || nextPt.Y > gyMax)
                {
                    continue;
                }

                var edge = CanonicalEdge(current.Pt, nextPt);
                double stepCost;
                if (sameNetEdges.Contains(edge))
                {
                    // Reuse existing segments of the SAME net for clean Steiner T-junctions!
                    stepCost = 0.05;
                }
                else
                {
                    stepCost = 1.0;
                    if (current.Dir != 0 && current.Dir != dir)
                    {
                        stepCost += 1.8; // Bend penalty encourages clean L-routes
                    }
                    if (nextPt != goal && blockedCells.Contains(nextPt))
                    {
                        stepCost += 1000.0; // Avoid component interiors
                    }
                    if (occupiedEdges.TryGetValue(edge, out var owner) &&
                        !string.Equals(owner, netName, StringComparison.OrdinalIgnoreCase))
                    {
                        stepCost += 250.0; // Strongly avoid parallel overlap with another net
                    }
                    else if (nextPt != goal &&
                             occupiedNodes.TryGetValue(nextPt, out var owners) &&
                             owners.Any(o => !string.Equals(o, netName, StringComparison.OrdinalIgnoreCase)))
                    {
                        stepCost += 12.0; // Prefer fewer wire-over-wire crossings
                    }
                }

                var nextState = (nextPt, dir);
                double tentativeG = curG + stepCost;
                if (!gScore.TryGetValue(nextState, out var existingG) || tentativeG < existingG)
                {
                    gScore[nextState] = tentativeG;
                    cameFrom[nextState] = current;
                    double f = tentativeG + Manhattan(nextPt, goal);
                    open.Enqueue(nextState, f);
                }
            }
        }

        if (goalState is null)
        {
            // Fallback clean L-route if grid cap reached
            return [start, new GridPt(goal.X, start.Y), goal];
        }

        var path = new List<GridPt>();
        var cursor = goalState.Value;
        path.Add(cursor.Pt);
        while (cameFrom.TryGetValue(cursor, out var prev))
        {
            cursor = prev;
            path.Add(cursor.Pt);
        }
        path.Reverse();
        return path;
    }

    // =========================================================================
    //  GEOMETRY, JUNCTIONS, CROSSINGS, OBSTACLES & LABEL HELPERS
    // =========================================================================

    private static List<ComponentObstacle> BuildComponentObstacles(
        SchematicDocument document,
        SchematicSheet sheet,
        ComponentLibraryStore? library)
    {
        var obstacles = new List<ComponentObstacle>(sheet.Components.Count);
        foreach (var comp in sheet.Components)
        {
            var part = SchematicCompiler.ResolveCustomPart(document, comp, library);
            var localPins = SchematicCompiler.GetLocalPins(comp, part);
            var worldPins = localPins
                .Select(lp => SchematicCompiler.GetPinWorldPosition(comp, lp.Pin, part))
                .ToList();

            double halfW = 24.0;
            double halfH = 16.0;
            if (worldPins.Count > 0)
            {
                double maxDx = worldPins.Max(p => Math.Abs(p.X - comp.X));
                double maxDy = worldPins.Max(p => Math.Abs(p.Y - comp.Y));
                // Keepout sits strictly INSIDE the pin ring so pins remain cleanly reachable from outside.
                halfW = Math.Max(14.0, maxDx - 10.0);
                halfH = Math.Max(14.0, maxDy - 8.0);
            }

            obstacles.Add(new ComponentObstacle(
                comp.InstanceId,
                comp.X - halfW,
                comp.Y - halfH,
                comp.X + halfW,
                comp.Y + halfH));
        }
        return obstacles;
    }

    private static List<PinInfo> CollectPinInfos(
        SchematicDocument document,
        SchematicSheet sheet,
        ComponentLibraryStore? library)
    {
        var result = new List<PinInfo>();
        foreach (var comp in sheet.Components)
        {
            var part = SchematicCompiler.ResolveCustomPart(document, comp, library);
            var localPins = SchematicCompiler.GetLocalPins(comp, part);
            foreach (var lp in localPins)
            {
                var (wx, wy) = SchematicCompiler.GetPinWorldPosition(comp, lp.Pin, part);
                var (dx, dy) = GetPinExitDirection(comp, wx, wy);
                var role = part?.Pins.FirstOrDefault(p =>
                    string.Equals(p.Name, lp.Pin, StringComparison.OrdinalIgnoreCase))?.Role ?? "passive";
                result.Add(new PinInfo(new PinRef(comp.InstanceId, lp.Pin), comp, wx, wy, dx, dy, role));
            }
        }
        return result;
    }

    private static (double Dx, double Dy) GetPinExitDirection(PlacedComponent comp, double pinX, double pinY)
    {
        double dx = pinX - comp.X;
        double dy = pinY - comp.Y;
        if (Math.Abs(dx) >= Math.Abs(dy))
        {
            return (dx >= 0.0 ? 1.0 : -1.0, 0.0);
        }
        return (0.0, dy >= 0.0 ? 1.0 : -1.0);
    }

    private static GridPt ComputePinExitGridPoint(
        double pinX,
        double pinY,
        double dirX,
        double dirY,
        double grid,
        int gxMin,
        int gxMax,
        int gyMin,
        int gyMax)
    {
        // Project pin slightly outward along its lead axis to the nearest grid intersection.
        double tx = pinX + dirX * (grid * 0.25);
        double ty = pinY + dirY * (grid * 0.25);
        int gx = Math.Clamp((int)Math.Round(tx / grid), gxMin, gxMax);
        int gy = Math.Clamp((int)Math.Round(ty / grid), gyMin, gyMax);
        return new GridPt(gx, gy);
    }

    private static void AddOrthogonalConnector(List<WireSegment> segs, double x1, double y1, double x2, double y2)
    {
        if (Math.Abs(x1 - x2) < Eps || Math.Abs(y1 - y2) < Eps)
        {
            segs.Add(new WireSegment(x1, y1, x2, y2));
        }
        else
        {
            segs.Add(new WireSegment(x1, y1, x2, y1));
            segs.Add(new WireSegment(x2, y1, x2, y2));
        }
    }

    private static List<WireSegment> MergeCollinearAndDeduplicate(IReadOnlyList<WireSegment> input)
    {
        // Normalize endpoints & drop zero-length segments.
        var horiz = new Dictionary<long, List<(double A, double B)>>();
        var vert = new Dictionary<long, List<(double A, double B)>>();
        var other = new List<WireSegment>();

        foreach (var s in input)
        {
            if (Dist(s.X1, s.Y1, s.X2, s.Y2) <= Eps) continue;
            if (Math.Abs(s.Y1 - s.Y2) <= Eps)
            {
                long yKey = (long)Math.Round(s.Y1 * 100.0);
                if (!horiz.TryGetValue(yKey, out var list)) horiz[yKey] = list = [];
                list.Add((Math.Min(s.X1, s.X2), Math.Max(s.X1, s.X2)));
            }
            else if (Math.Abs(s.X1 - s.X2) <= Eps)
            {
                long xKey = (long)Math.Round(s.X1 * 100.0);
                if (!vert.TryGetValue(xKey, out var list)) vert[xKey] = list = [];
                list.Add((Math.Min(s.Y1, s.Y2), Math.Max(s.Y1, s.Y2)));
            }
            else
            {
                other.Add(s);
            }
        }

        var merged = new List<WireSegment>();
        foreach (var (yKey, intervals) in horiz.OrderBy(kv => kv.Key))
        {
            double y = yKey / 100.0;
            foreach (var (a, b) in MergeIntervals(intervals))
            {
                merged.Add(new WireSegment(a, y, b, y));
            }
        }
        foreach (var (xKey, intervals) in vert.OrderBy(kv => kv.Key))
        {
            double x = xKey / 100.0;
            foreach (var (a, b) in MergeIntervals(intervals))
            {
                merged.Add(new WireSegment(x, a, x, b));
            }
        }
        merged.AddRange(other);
        return merged;
    }

    private static List<(double A, double B)> MergeIntervals(List<(double A, double B)> intervals)
    {
        if (intervals.Count == 0) return [];
        intervals.Sort((u, v) => u.A != v.A ? u.A.CompareTo(v.A) : u.B.CompareTo(v.B));
        var result = new List<(double A, double B)>();
        var cur = intervals[0];
        for (int i = 1; i < intervals.Count; ++i)
        {
            if (intervals[i].A <= cur.B + 0.05)
            {
                cur = (cur.A, Math.Max(cur.B, intervals[i].B));
            }
            else
            {
                result.Add(cur);
                cur = intervals[i];
            }
        }
        result.Add(cur);
        return result;
    }

    /// <summary>
    /// Splits segments at all interior T-intersections and pin points so graph degree is exact,
    /// then iteratively removes degree-1 stub segments whose leaf endpoint is not a pin.
    /// </summary>
    private static List<WireSegment> TrimDeadEndSpurs(
        IReadOnlyList<WireSegment> input,
        IReadOnlyList<(double X, double Y)> pinPositions)
    {
        var split = SplitAtIntersectionsAndPins(input, pinPositions);
        var pinKeys = pinPositions.Select(PtKey).ToHashSet();

        bool changed = true;
        int guard = 0;
        while (changed && guard++ < 16)
        {
            changed = false;
            var degree = new Dictionary<(long X, long Y), int>();
            foreach (var s in split)
            {
                var k1 = PtKey((s.X1, s.Y1));
                var k2 = PtKey((s.X2, s.Y2));
                degree[k1] = degree.GetValueOrDefault(k1) + 1;
                degree[k2] = degree.GetValueOrDefault(k2) + 1;
            }

            var next = new List<WireSegment>(split.Count);
            foreach (var s in split)
            {
                var k1 = PtKey((s.X1, s.Y1));
                var k2 = PtKey((s.X2, s.Y2));
                bool leaf1 = degree[k1] == 1 && !pinKeys.Contains(k1);
                bool leaf2 = degree[k2] == 1 && !pinKeys.Contains(k2);
                if (leaf1 || leaf2)
                {
                    changed = true;
                    continue;
                }
                next.Add(s);
            }
            split = next;
        }
        return MergeCollinearAndDeduplicate(split);
    }

    private static List<WireSegment> SplitAtIntersectionsAndPins(
        IReadOnlyList<WireSegment> segs,
        IReadOnlyList<(double X, double Y)> pinPositions)
    {
        var splitPoints = new List<List<double>>(segs.Count);
        for (int i = 0; i < segs.Count; ++i) splitPoints.Add([]);

        for (int i = 0; i < segs.Count; ++i)
        {
            var si = segs[i];
            bool hi = Math.Abs(si.Y1 - si.Y2) <= Eps;
            bool vi = Math.Abs(si.X1 - si.X2) <= Eps;
            if (!hi && !vi) continue;

            // Split at other segment endpoints & perpendicular crossings.
            for (int j = 0; j < segs.Count; ++j)
            {
                if (i == j) continue;
                var sj = segs[j];
                if (TryGetOrthogonalIntersection(si, sj, out var ix, out var iy))
                {
                    splitPoints[i].Add(hi ? ix : iy);
                }
                if (PointStrictlyInsideSegment(sj.X1, sj.Y1, si)) splitPoints[i].Add(hi ? sj.X1 : sj.Y1);
                if (PointStrictlyInsideSegment(sj.X2, sj.Y2, si)) splitPoints[i].Add(hi ? sj.X2 : sj.Y2);
            }
            foreach (var p in pinPositions)
            {
                if (PointStrictlyInsideSegment(p.X, p.Y, si)) splitPoints[i].Add(hi ? p.X : p.Y);
            }
        }

        var result = new List<WireSegment>();
        for (int i = 0; i < segs.Count; ++i)
        {
            var s = segs[i];
            bool h = Math.Abs(s.Y1 - s.Y2) <= Eps;
            bool v = Math.Abs(s.X1 - s.X2) <= Eps;
            if (!h && !v)
            {
                result.Add(s);
                continue;
            }
            double lo = h ? Math.Min(s.X1, s.X2) : Math.Min(s.Y1, s.Y2);
            double hi = h ? Math.Max(s.X1, s.X2) : Math.Max(s.Y1, s.Y2);
            var cuts = splitPoints[i].Where(c => c > lo + 0.05 && c < hi - 0.05).OrderBy(c => c).ToList();
            double prev = lo;
            foreach (var c in cuts)
            {
                if (c - prev > 0.05)
                {
                    result.Add(h ? new WireSegment(prev, s.Y1, c, s.Y1) : new WireSegment(s.X1, prev, s.X1, c));
                    prev = c;
                }
            }
            if (hi - prev > 0.05)
            {
                result.Add(h ? new WireSegment(prev, s.Y1, hi, s.Y1) : new WireSegment(s.X1, prev, s.X1, hi));
            }
        }
        return result;
    }

    private static List<List<(double X, double Y)>> ExtractChains(
        IReadOnlyList<WireSegment> segs,
        IReadOnlyList<(double X, double Y)> pinPositions)
    {
        var split = SplitAtIntersectionsAndPins(segs, pinPositions);
        var pinKeys = pinPositions.Select(PtKey).ToHashSet();
        var adj = new Dictionary<(long X, long Y), List<(int EdgeIdx, (long X, long Y) Other, (double X, double Y) OtherPt)>>();
        var coords = new Dictionary<(long X, long Y), (double X, double Y)>();

        for (int i = 0; i < split.Count; ++i)
        {
            var s = split[i];
            var k1 = PtKey((s.X1, s.Y1));
            var k2 = PtKey((s.X2, s.Y2));
            coords[k1] = (s.X1, s.Y1);
            coords[k2] = (s.X2, s.Y2);
            if (!adj.TryGetValue(k1, out var l1)) adj[k1] = l1 = [];
            if (!adj.TryGetValue(k2, out var l2)) adj[k2] = l2 = [];
            l1.Add((i, k2, (s.X2, s.Y2)));
            l2.Add((i, k1, (s.X1, s.Y1)));
        }

        bool IsTerminal((long X, long Y) k) => pinKeys.Contains(k) || adj[k].Count != 2;

        var used = new bool[split.Count];
        var chains = new List<List<(double X, double Y)>>();

        // Start chains from every terminal node (pin or degree != 2 junction).
        foreach (var node in adj.Keys.OrderBy(k => k.X).ThenBy(k => k.Y))
        {
            if (!IsTerminal(node)) continue;
            foreach (var (edgeIdx, nextNode, _) in adj[node])
            {
                if (used[edgeIdx]) continue;
                used[edgeIdx] = true;
                var chain = new List<(double X, double Y)> { coords[node], coords[nextNode] };
                var cur = nextNode;
                while (!IsTerminal(cur))
                {
                    var nextEdge = adj[cur].FirstOrDefault(e => !used[e.EdgeIdx]);
                    if (nextEdge.Other == default && !adj[cur].Any(e => !used[e.EdgeIdx])) break;
                    used[nextEdge.EdgeIdx] = true;
                    cur = nextEdge.Other;
                    chain.Add(coords[cur]);
                }
                chains.Add(chain);
            }
        }

        // Capture any pure cycle segments if present.
        for (int i = 0; i < split.Count; ++i)
        {
            if (used[i]) continue;
            used[i] = true;
            chains.Add([(split[i].X1, split[i].Y1), (split[i].X2, split[i].Y2)]);
        }

        return chains;
    }

    private static List<(double X, double Y)> DetectJunctions(
        IReadOnlyList<WireSegment> segs,
        IReadOnlyList<(double X, double Y)> pinPositions)
    {
        var split = SplitAtIntersectionsAndPins(segs, pinPositions);
        var degree = new Dictionary<(long X, long Y), int>();
        var coords = new Dictionary<(long X, long Y), (double X, double Y)>();

        foreach (var s in split)
        {
            var k1 = PtKey((s.X1, s.Y1));
            var k2 = PtKey((s.X2, s.Y2));
            coords[k1] = (s.X1, s.Y1);
            coords[k2] = (s.X2, s.Y2);
            degree[k1] = degree.GetValueOrDefault(k1) + 1;
            degree[k2] = degree.GetValueOrDefault(k2) + 1;
        }

        // A true schematic junction dot occurs wherever 3 or more wire branches meet at a single point.
        return degree
            .Where(kv => kv.Value >= 3)
            .OrderBy(kv => kv.Key.X).ThenBy(kv => kv.Key.Y)
            .Select(kv => coords[kv.Key])
            .ToList();
    }

    private static List<WireCrossing> DetectCrossings(
        IReadOnlyList<WireNet> nets,
        Dictionary<string, List<WireSegment>> segsByNet)
    {
        var crossings = new List<WireCrossing>();
        var seen = new HashSet<(long X, long Y)>();

        for (int i = 0; i < nets.Count; ++i)
        {
            var segsI = segsByNet.GetValueOrDefault(nets[i].NetName);
            if (segsI is null) continue;
            for (int j = i + 1; j < nets.Count; ++j)
            {
                var segsJ = segsByNet.GetValueOrDefault(nets[j].NetName);
                if (segsJ is null) continue;

                foreach (var si in segsI)
                {
                    foreach (var sj in segsJ)
                    {
                        if (TryGetStrictPerpendicularCrossing(si, sj, out var cx, out var cy, out bool siIsHoriz))
                        {
                            var key = PtKey((cx, cy));
                            if (seen.Add(key))
                            {
                                var hNet = siIsHoriz ? nets[i].NetName : nets[j].NetName;
                                var vNet = siIsHoriz ? nets[j].NetName : nets[i].NetName;
                                crossings.Add(new WireCrossing(cx, cy, hNet, vNet));
                            }
                        }
                    }
                }
            }
        }
        return crossings;
    }

    private static (double X, double Y) ChooseOptimalLabelAnchor(
        IReadOnlyList<WireSegment> segs,
        IReadOnlyList<(double X, double Y)> pinPositions,
        IReadOnlyList<ComponentObstacle> obstacles)
    {
        if (segs.Count > 0)
        {
            // Prefer the longest clear horizontal wire segment (top-most on tie), then longest vertical.
            WireSegment? best = null;
            double bestScore = double.NegativeInfinity;
            foreach (var s in segs)
            {
                double len = Dist(s.X1, s.Y1, s.X2, s.Y2);
                bool horiz = Math.Abs(s.Y1 - s.Y2) <= Eps;
                double mx = 0.5 * (s.X1 + s.X2);
                double my = 0.5 * (s.Y1 + s.Y2);
                bool clear = !obstacles.Any(o => mx >= o.MinX - 8 && mx <= o.MaxX + 8 && my >= o.MinY - 12 && my <= o.MaxY + 8);
                double score = len + (horiz ? 40.0 : 0.0) + (clear ? 60.0 : -60.0);
                if (score > bestScore)
                {
                    bestScore = score;
                    best = s;
                }
            }
            if (best is not null)
            {
                return (0.5 * (best.X1 + best.X2), Math.Min(best.Y1, best.Y2) - 9.0);
            }
        }
        if (pinPositions.Count >= 2)
        {
            return (0.5 * (pinPositions[0].X + pinPositions[1].X), Math.Min(pinPositions[0].Y, pinPositions[1].Y) - 10.0);
        }
        if (pinPositions.Count == 1)
        {
            return (pinPositions[0].X, pinPositions[0].Y - 12.0);
        }
        return (0.0, 0.0);
    }

    // =========================================================================
    //  LOW-LEVEL GEOMETRY & NET MUTATION UTILITIES
    // =========================================================================

    private static List<(double X, double Y)> RemoveCollinearVertices(IReadOnlyList<(double X, double Y)> pts)
    {
        var dedup = new List<(double X, double Y)>(pts.Count);
        foreach (var p in pts)
        {
            if (dedup.Count == 0 || Dist(dedup[^1].X, dedup[^1].Y, p.X, p.Y) > Eps)
            {
                dedup.Add(p);
            }
        }
        if (dedup.Count <= 2) return dedup;

        var res = new List<(double X, double Y)> { dedup[0] };
        for (int i = 1; i + 1 < dedup.Count; ++i)
        {
            var a = res[^1];
            var b = dedup[i];
            var c = dedup[i + 1];
            bool collinearH = Math.Abs(a.Y - b.Y) <= Eps && Math.Abs(b.Y - c.Y) <= Eps;
            bool collinearV = Math.Abs(a.X - b.X) <= Eps && Math.Abs(b.X - c.X) <= Eps;
            if (collinearH || collinearV) continue;
            res.Add(b);
        }
        res.Add(dedup[^1]);
        return res;
    }

    private static bool IsPolylineClear(
        IReadOnlyList<(double X, double Y)> pts,
        IReadOnlyList<ComponentObstacle> obstacles,
        IReadOnlyList<WireSegment> otherNetSegments)
    {
        for (int i = 1; i < pts.Count; ++i)
        {
            var a = pts[i - 1];
            var b = pts[i];
            if (Dist(a.X, a.Y, b.X, b.Y) <= Eps) continue;
            if (SegmentHitsAnyObstacle(a.X, a.Y, b.X, b.Y, obstacles)) return false;
            var seg = new WireSegment(a.X, a.Y, b.X, b.Y);
            if (otherNetSegments.Any(os => SegmentsCollinearOverlap(os, seg))) return false;
        }
        return true;
    }

    private static bool SegmentHitsAnyObstacle(
        double x1,
        double y1,
        double x2,
        double y2,
        IReadOnlyList<ComponentObstacle> obstacles,
        string? ignoreInstA = null,
        string? ignoreInstB = null)
    {
        double minX = Math.Min(x1, x2);
        double maxX = Math.Max(x1, x2);
        double minY = Math.Min(y1, y2);
        double maxY = Math.Max(y1, y2);
        foreach (var obs in obstacles)
        {
            if (ignoreInstA is not null && string.Equals(obs.InstanceId, ignoreInstA, StringComparison.OrdinalIgnoreCase)) continue;
            if (ignoreInstB is not null && string.Equals(obs.InstanceId, ignoreInstB, StringComparison.OrdinalIgnoreCase)) continue;
            if (maxX > obs.MinX + 0.5 && minX < obs.MaxX - 0.5 &&
                maxY > obs.MinY + 0.5 && minY < obs.MaxY - 0.5)
            {
                return true;
            }
        }
        return false;
    }

    private static bool SegmentsCollinearOverlap(WireSegment a, WireSegment b)
    {
        bool ah = Math.Abs(a.Y1 - a.Y2) <= Eps;
        bool bh = Math.Abs(b.Y1 - b.Y2) <= Eps;
        if (ah && bh && Math.Abs(a.Y1 - b.Y1) <= 0.5)
        {
            double lo = Math.Max(Math.Min(a.X1, a.X2), Math.Min(b.X1, b.X2));
            double hi = Math.Min(Math.Max(a.X1, a.X2), Math.Max(b.X1, b.X2));
            return hi - lo > 0.5;
        }
        bool av = Math.Abs(a.X1 - a.X2) <= Eps;
        bool bv = Math.Abs(b.X1 - b.X2) <= Eps;
        if (av && bv && Math.Abs(a.X1 - b.X1) <= 0.5)
        {
            double lo = Math.Max(Math.Min(a.Y1, a.Y2), Math.Min(b.Y1, b.Y2));
            double hi = Math.Min(Math.Max(a.Y1, a.Y2), Math.Max(b.Y1, b.Y2));
            return hi - lo > 0.5;
        }
        return false;
    }

    private static bool TryGetOrthogonalIntersection(WireSegment a, WireSegment b, out double ix, out double iy)
    {
        ix = 0; iy = 0;
        bool ah = Math.Abs(a.Y1 - a.Y2) <= Eps;
        bool av = Math.Abs(a.X1 - a.X2) <= Eps;
        bool bh = Math.Abs(b.Y1 - b.Y2) <= Eps;
        bool bv = Math.Abs(b.X1 - b.X2) <= Eps;

        if (ah && bv)
        {
            double x = b.X1, y = a.Y1;
            if (x >= Math.Min(a.X1, a.X2) - Eps && x <= Math.Max(a.X1, a.X2) + Eps &&
                y >= Math.Min(b.Y1, b.Y2) - Eps && y <= Math.Max(b.Y1, b.Y2) + Eps)
            {
                ix = x; iy = y;
                return true;
            }
        }
        else if (av && bh)
        {
            double x = a.X1, y = b.Y1;
            if (x >= Math.Min(b.X1, b.X2) - Eps && x <= Math.Max(b.X1, b.X2) + Eps &&
                y >= Math.Min(a.Y1, a.Y2) - Eps && y <= Math.Max(a.Y1, a.Y2) + Eps)
            {
                ix = x; iy = y;
                return true;
            }
        }
        return false;
    }

    private static bool TryGetStrictPerpendicularCrossing(
        WireSegment a,
        WireSegment b,
        out double cx,
        out double cy,
        out bool aIsHoriz)
    {
        cx = 0; cy = 0; aIsHoriz = false;
        bool ah = Math.Abs(a.Y1 - a.Y2) <= Eps;
        bool av = Math.Abs(a.X1 - a.X2) <= Eps;
        bool bh = Math.Abs(b.Y1 - b.Y2) <= Eps;
        bool bv = Math.Abs(b.X1 - b.X2) <= Eps;

        if (ah && bv)
        {
            double x = b.X1, y = a.Y1;
            if (x > Math.Min(a.X1, a.X2) + 2.0 && x < Math.Max(a.X1, a.X2) - 2.0 &&
                y > Math.Min(b.Y1, b.Y2) + 2.0 && y < Math.Max(b.Y1, b.Y2) - 2.0)
            {
                cx = x; cy = y; aIsHoriz = true;
                return true;
            }
        }
        else if (av && bh)
        {
            double x = a.X1, y = b.Y1;
            if (x > Math.Min(b.X1, b.X2) + 2.0 && x < Math.Max(b.X1, b.X2) - 2.0 &&
                y > Math.Min(a.Y1, a.Y2) + 2.0 && y < Math.Max(a.Y1, a.Y2) - 2.0)
            {
                cx = x; cy = y; aIsHoriz = false;
                return true;
            }
        }
        return false;
    }

    private static bool PointStrictlyInsideSegment(double px, double py, WireSegment s)
    {
        if (Math.Abs(s.Y1 - s.Y2) <= Eps && Math.Abs(py - s.Y1) <= 0.1)
        {
            return px > Math.Min(s.X1, s.X2) + 0.1 && px < Math.Max(s.X1, s.X2) - 0.1;
        }
        if (Math.Abs(s.X1 - s.X2) <= Eps && Math.Abs(px - s.X1) <= 0.1)
        {
            return py > Math.Min(s.Y1, s.Y2) + 0.1 && py < Math.Max(s.Y1, s.Y2) - 0.1;
        }
        return false;
    }

    private static RoutedNetGeometry? FindNearestRoutedNet(
        SheetRoutingPlan plan,
        double px,
        double py,
        double tolerance)
    {
        RoutedNetGeometry? best = null;
        double bestDist = tolerance + 1e-6;
        foreach (var rn in plan.Nets)
        {
            foreach (var seg in rn.Segments)
            {
                double d = PointToSegmentDistance(px, py, seg.X1, seg.Y1, seg.X2, seg.Y2);
                if (d < bestDist)
                {
                    bestDist = d;
                    best = rn;
                }
            }
        }
        return best;
    }

    private static double PointToSegmentDistance(double px, double py, double x1, double y1, double x2, double y2)
    {
        double dx = x2 - x1;
        double dy = y2 - y1;
        double len2 = dx * dx + dy * dy;
        if (len2 <= 1e-12) return Dist(px, py, x1, y1);
        double t = Math.Clamp(((px - x1) * dx + (py - y1) * dy) / len2, 0.0, 1.0);
        return Dist(px, py, x1 + t * dx, y1 + t * dy);
    }

    private static int CountBends(IReadOnlyList<WireSegment> segs)
    {
        var dirsAt = new Dictionary<(long X, long Y), (bool HasH, bool HasV)>();
        foreach (var s in segs)
        {
            bool h = Math.Abs(s.Y1 - s.Y2) <= Eps;
            bool v = Math.Abs(s.X1 - s.X2) <= Eps;
            foreach (var pt in new[] { (s.X1, s.Y1), (s.X2, s.Y2) })
            {
                var k = PtKey(pt);
                var cur = dirsAt.GetValueOrDefault(k);
                dirsAt[k] = (cur.HasH || h, cur.HasV || v);
            }
        }
        return dirsAt.Values.Count(d => d.HasH && d.HasV);
    }

    private static int CountObstacleViolations(
        IReadOnlyList<WireSegment> segs,
        IReadOnlyList<ComponentObstacle> obstacles) =>
        segs.Count(s => SegmentHitsAnyObstacle(s.X1, s.Y1, s.X2, s.Y2, obstacles));

    private static double ComputeTotalLength(IReadOnlyList<WireSegment> segs) =>
        segs.Sum(s => Dist(s.X1, s.Y1, s.X2, s.Y2));

    private static double PolylineLength(IReadOnlyList<(double X, double Y)> pts)
    {
        double sum = 0.0;
        for (int i = 1; i < pts.Count; ++i) sum += Dist(pts[i - 1].X, pts[i - 1].Y, pts[i].X, pts[i].Y);
        return sum;
    }

    private static bool IsHoriz((double X, double Y) a, (double X, double Y) b) => Math.Abs(a.Y - b.Y) <= Eps;
    private static bool IsVert((double X, double Y) a, (double X, double Y) b) => Math.Abs(a.X - b.X) <= Eps;
    private static double Dist(double x1, double y1, double x2, double y2) => double.Hypot(x2 - x1, y2 - y1);
    private static double Manhattan(GridPt a, GridPt b) => Math.Abs(a.X - b.X) + Math.Abs(a.Y - b.Y);
    private static (long X, long Y) PtKey((double X, double Y) p) => ((long)Math.Round(p.X * 10.0), (long)Math.Round(p.Y * 10.0));

    private static (GridPt A, GridPt B) CanonicalEdge(GridPt a, GridPt b) =>
        (a.X < b.X || (a.X == b.X && a.Y <= b.Y)) ? (a, b) : (b, a);

    private static void MarkOccupiedNode(Dictionary<GridPt, HashSet<string>> map, GridPt pt, string netName)
    {
        if (!map.TryGetValue(pt, out var set))
        {
            set = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            map[pt] = set;
        }
        set.Add(netName);
    }

    private static bool SamePin(PinRef a, PinRef b) =>
        string.Equals(a.InstanceId, b.InstanceId, StringComparison.OrdinalIgnoreCase) &&
        string.Equals(a.PinName, b.PinName, StringComparison.OrdinalIgnoreCase);

    private static string PinKey(PinRef p) => $"{p.InstanceId}:{p.PinName}";

    private static MutableNet? FindNetOfPin(List<MutableNet> nets, PinRef pin) =>
        nets.FirstOrDefault(n => n.Pins.Any(p => SamePin(p, pin)));

    private static MutableNet GetOrCreateNet(List<MutableNet> nets, string name, bool isGnd)
    {
        var existing = nets.FirstOrDefault(n => string.Equals(n.NetName, name, StringComparison.OrdinalIgnoreCase));
        if (existing is not null) return existing;
        var created = new MutableNet(name, isGnd, []);
        nets.Add(created);
        return created;
    }

    private static string NextUniqueNetName(List<MutableNet> nets, string prefix)
    {
        if (!nets.Any(n => string.Equals(n.NetName, prefix, StringComparison.OrdinalIgnoreCase)) &&
            prefix.Contains('_', StringComparison.Ordinal))
        {
            return prefix;
        }
        int k = 1;
        while (nets.Any(n => string.Equals(n.NetName, $"{prefix}{k}", StringComparison.OrdinalIgnoreCase)))
        {
            ++k;
        }
        return $"{prefix}{k}";
    }

    private static (int PinsConnected, int NetsMerged, string NetName) ConnectPinPair(
        List<MutableNet> nets,
        PinRef a,
        PinRef b,
        bool mergeExisting)
    {
        var netA = FindNetOfPin(nets, a);
        var netB = FindNetOfPin(nets, b);
        if (netA is not null && ReferenceEquals(netA, netB))
        {
            return (0, 0, netA.NetName);
        }
        if (netA is null && netB is null)
        {
            var name = NextUniqueNetName(nets, "n");
            nets.Add(new MutableNet(name, isGnd: false, [a, b]));
            return (2, 0, name);
        }
        if (netA is not null && netB is null)
        {
            netA.Pins.Add(b);
            return (1, 0, netA.NetName);
        }
        if (netA is null && netB is not null)
        {
            netB.Pins.Add(a);
            return (1, 0, netB.NetName);
        }
        if (!mergeExisting)
        {
            return (0, 0, netA!.NetName);
        }

        // Merge two distinct nets, preferring global ground, then named descriptive nets over auto-generated "n<k>".
        bool keepA = netA!.IsGlobalGround ||
                     (!netB!.IsGlobalGround && NetNamePriority(netA.NetName) <= NetNamePriority(netB.NetName));
        var keeper = keepA ? netA : netB!;
        var donor = keepA ? netB! : netA;
        foreach (var p in donor.Pins)
        {
            if (!keeper.Pins.Any(e => SamePin(e, p)))
            {
                keeper.Pins.Add(p);
            }
        }
        nets.Remove(donor);
        return (0, 1, keeper.NetName);
    }

    private static int NetNamePriority(string name)
    {
        if (string.Equals(name, "0", StringComparison.Ordinal) || string.Equals(name, "GND", StringComparison.OrdinalIgnoreCase)) return 0;
        if (name.Length >= 2 && (name[0] is 'n' or 'N') && int.TryParse(name[1..], NumberStyles.Integer, CultureInfo.InvariantCulture, out _)) return 2;
        return 1;
    }

    private static SchematicSheet BuildUpdatedSheet(SchematicSheet original, List<MutableNet> nets)
    {
        var outNets = nets
            .Where(n => n.Pins.Count > 0)
            .Select(n => new WireNet(n.NetName, n.Pins.ToList(), n.IsGlobalGround, RoutedSegments: null))
            .ToList();
        return original with { Nets = outNets };
    }

    private static SchematicDocument ReplaceSheet(SchematicDocument doc, SchematicSheet updatedSheet)
    {
        if (string.Equals(doc.RootSheet.SheetId, updatedSheet.SheetId, StringComparison.OrdinalIgnoreCase))
        {
            return doc with { RootSheet = updatedSheet };
        }
        if (doc.SubSheets is null) return doc;
        var subs = doc.SubSheets
            .Select(s => string.Equals(s.SheetId, updatedSheet.SheetId, StringComparison.OrdinalIgnoreCase) ? updatedSheet : s)
            .ToList();
        return doc with { SubSheets = subs };
    }
}
