using System.Collections.Concurrent;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using Cameo.Netlist;
using Cameo.Netlist.Scripting;
using Spice.Cameo;
using Spice.Ir;
using Spice.Schematic;
using Spice.Sdk;

namespace Spice.App;

/// <summary>
/// Embedded cross-platform HTTP workbench host for Spice.App backed strictly by public
/// Cameo.Netlist, Cameo.Netlist.Scripting, Spice.Cameo, Spice.Ir, Spice.Schematic, and
/// Spice.Sdk (NativeCppBackend) APIs. Exposes interactive schematic capture, Cameo script
/// execution, multi-dialect netlist/bundle export, versioned save/load, and persistent
/// custom component library endpoints.
/// </summary>
public sealed class WorkbenchServer : IAsyncDisposable
{
    private static readonly JsonSerializerOptions JsonOpts = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        PropertyNameCaseInsensitive = true,
        WriteIndented = true,
        Converters = { new JsonStringEnumConverter(JsonNamingPolicy.CamelCase) }
    };

    private readonly NativeCppBackend _backend;
    private readonly bool _ownsBackend;
    private readonly ComponentLibraryStore _library;
    private readonly WaveformDatasetStore _waveforms = new(capacity: 24);
    private readonly WaveformStreamHub _streams = new(capacity: 16);
    private readonly ConcurrentDictionary<string, NativeLiveSession> _liveSessions = new(StringComparer.Ordinal);
    private readonly ConcurrentDictionary<string, string> _liveNetlists = new(StringComparer.Ordinal);
    private readonly ConcurrentDictionary<string, ConcurrentDictionary<string, LiveSnapshotRecord>> _liveSnapshots = new(StringComparer.Ordinal);
    private readonly HttpListener _listener;
    private readonly CancellationTokenSource _cts = new();
    private Task? _loopTask;

    public string BaseUrl { get; }
    public ComponentLibraryStore Library => _library;
    public WaveformDatasetStore Waveforms => _waveforms;
    public WaveformStreamHub Streams => _streams;

    public WorkbenchServer(int port = 0, NativeCppBackend? backend = null, ComponentLibraryStore? library = null)
    {
        if (port == 0)
        {
            using var probe = new TcpListener(IPAddress.Loopback, 0);
            probe.Start();
            port = ((IPEndPoint)probe.LocalEndpoint).Port;
            probe.Stop();
        }
        BaseUrl = $"http://127.0.0.1:{port}/";
        _ownsBackend = backend is null;
        _backend = backend ?? new NativeCppBackend(enableAudits: true);
        _library = library ?? new ComponentLibraryStore(ComponentLibraryStore.GetDefaultLibraryPath());
        _listener = new HttpListener();
        _listener.Prefixes.Add(BaseUrl);
    }

    public void Start()
    {
        _listener.Start();
        _loopTask = Task.Run(() => ServeLoopAsync(_cts.Token));
    }

    public async ValueTask DisposeAsync()
    {
        await _cts.CancelAsync();
        if (_listener.IsListening)
        {
            _listener.Stop();
        }
        _listener.Close();
        if (_loopTask is not null)
        {
            try { await _loopTask; } catch (OperationCanceledException) { } catch (HttpListenerException) { }
        }
        foreach (var kv in _liveSessions)
        {
            kv.Value.Dispose();
        }
        _liveSessions.Clear();
        _liveNetlists.Clear();
        _liveSnapshots.Clear();
        if (_ownsBackend)
        {
            _backend.Dispose();
        }
        _cts.Dispose();
    }

    private async Task ServeLoopAsync(CancellationToken ct)
    {
        while (!ct.IsCancellationRequested && _listener.IsListening)
        {
            HttpListenerContext ctx;
            try
            {
                ctx = await _listener.GetContextAsync().WaitAsync(ct);
            }
            catch (OperationCanceledException)
            {
                break;
            }
            catch (HttpListenerException)
            {
                break;
            }
            catch (ObjectDisposedException)
            {
                break;
            }

            _ = Task.Run(() => HandleRequestAsync(ctx, ct), ct);
        }
    }

    private async Task HandleRequestAsync(HttpListenerContext ctx, CancellationToken ct)
    {
        try
        {
            var path = ctx.Request.Url?.AbsolutePath ?? "/";
            var method = ctx.Request.HttpMethod.ToUpperInvariant();

            if (method == "GET" && (path == "/" || path == "/index.html"))
            {
                await WriteTextAsync(ctx.Response, 200, "text/html; charset=utf-8", WorkbenchUi.Html);
                return;
            }
            if (method == "GET" && path == "/api/info")
            {
                var caps = _backend.QueryCapabilities();
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    backend = _backend.BackendId,
                    abi = $"{caps.AbiMajor}.{caps.AbiMinor}",
                    klu_available = caps.KluAvailable,
                    osdi_available = caps.OsdiAvailable,
                    audits_available = caps.AuditsAvailable,
                    dotnet_runtime = Environment.Version.ToString(),
                    dotnet_simd_isa = SimdWaveformOps.RuntimeIsaName,
                    dotnet_simd_double_lanes = SimdWaveformOps.DoubleLaneCount,
                    library_count = _library.ListAll().Count,
                    custom_library_count = _library.ListCustom().Count,
                    device_kinds = DeviceRegistry.Default.All.Select(d => d.KindId).OrderBy(k => k, StringComparer.Ordinal).ToArray()
                });
                return;
            }

            // ---- COMPONENT & MODEL LIBRARY ENDPOINTS ----
            if (method == "GET" && path == "/api/library")
            {
                var parts = _library.ListAll().Select(p => new
                {
                    part = p,
                    preview_svg = SchematicCompiler.ExportSymbolPreviewSvg(p)
                }).ToArray();
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    format_id = ComponentLibraryStore.LibraryFormatId,
                    schema_version = ComponentLibraryStore.CurrentSchemaVersion,
                    storage_path = _library.StoragePath,
                    components = parts
                });
                return;
            }
            if (method == "POST" && path == "/api/library")
            {
                var part = await ReadJsonAsync<CustomComponentDefinition>(ctx.Request);
                if (part is null)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing custom component payload" });
                    return;
                }
                var errors = ComponentLibraryStore.Validate(part);
                if (errors.Count > 0)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "validation_failed", diagnostics = errors });
                    return;
                }
                var saved = _library.UpsertCustom(part);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    saved = true,
                    part = saved,
                    preview_svg = SchematicCompiler.ExportSymbolPreviewSvg(saved)
                });
                return;
            }
            if (method == "DELETE" && path.StartsWith("/api/library/", StringComparison.Ordinal))
            {
                var id = Uri.UnescapeDataString(path["/api/library/".Length..]);
                var removed = _library.DeleteCustom(id);
                await WriteJsonAsync(ctx.Response, removed ? 200 : 404, new { deleted = removed, id });
                return;
            }
            if (method == "POST" && path == "/api/library/from-schematic")
            {
                var req = await ReadJsonAsync<CreatePartFromSchematicRequest>(ctx.Request);
                if (req?.Document is null || string.IsNullOrWhiteSpace(req.Name))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing document or component name" });
                    return;
                }
                var saved = _library.CreateFromSchematic(
                    req.Document,
                    req.PartId ?? "",
                    req.Name,
                    req.Category ?? "Custom Subcircuits",
                    req.Description);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    saved = true,
                    part = saved,
                    preview_svg = SchematicCompiler.ExportSymbolPreviewSvg(saved)
                });
                return;
            }
            if (method == "POST" && path == "/api/library/import-spice")
            {
                var req = await ReadJsonAsync<ImportSpiceLibraryRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.SpiceText))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing spiceText" });
                    return;
                }
                var report = _library.ImportSpiceLibraryText(
                    req.SpiceText,
                    req.DefaultCategory,
                    overwriteExisting: req.Overwrite ?? false,
                    dryRun: req.DryRun ?? false);
                var items = report.Components.Select(p => new
                {
                    part = p,
                    preview_svg = SchematicCompiler.ExportSymbolPreviewSvg(p)
                }).ToArray();
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    dry_run = report.DryRun,
                    total_found = report.TotalFound,
                    imported_count = report.ImportedCount,
                    skipped_count = report.SkippedCount,
                    error_count = report.ErrorCount,
                    components = items,
                    diagnostics = report.Diagnostics
                });
                return;
            }
            if (method == "GET" && path == "/api/library/export")
            {
                var json = _library.ExportCustomLibraryJson();
                await WriteTextAsync(ctx.Response, 200, "application/json; charset=utf-8", json);
                return;
            }
            if (method == "POST" && path == "/api/library/import-json")
            {
                using var sr = new StreamReader(ctx.Request.InputStream, ctx.Request.ContentEncoding);
                var rawBody = await sr.ReadToEndAsync();
                if (string.IsNullOrWhiteSpace(rawBody))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing library JSON payload" });
                    return;
                }
                string libraryJson = rawBody;
                try
                {
                    var wrapper = JsonSerializer.Deserialize<ImportLibraryJsonRequest>(rawBody, JsonOpts);
                    if (!string.IsNullOrWhiteSpace(wrapper?.Content))
                    {
                        libraryJson = wrapper.Content;
                    }
                }
                catch
                {
                    // Treat rawBody directly as ComponentLibraryFile JSON.
                }

                try
                {
                    var imported = _library.ImportCustomLibraryJson(libraryJson);
                    await WriteJsonAsync(ctx.Response, 200, new { imported });
                }
                catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or JsonException)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = ex.Message });
                }
                return;
            }

            // ---- SCHEMATIC SAVE / LOAD / IMPORT / EXPORT ----
            if (method == "POST" && path == "/api/schematic/save")
            {
                var req = await ReadJsonAsync<SchematicSaveRequest>(ctx.Request);
                if (req?.Document is null)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing document" });
                    return;
                }
                var stamped = req.Document with
                {
                    Metadata = (req.Document.Metadata ?? new SchematicMetadata()) with
                    {
                        Author = req.Author ?? req.Document.Metadata?.Author,
                        Description = req.Description ?? req.Document.Metadata?.Description,
                        ModifiedUtc = DateTime.UtcNow.ToString("O")
                    }
                };
                var json = SchematicCompiler.SerializeJson(stamped, _library);
                var parsed = SchematicCompiler.DeserializeJson(json, verifyChecksum: true);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    filename = $"{parsed.Name}.spice.json",
                    schema_version = parsed.SchemaVersion,
                    sha256 = parsed.Metadata?.ContentSha256,
                    content = json
                });
                return;
            }
            if (method == "POST" && path == "/api/schematic/load")
            {
                var req = await ReadJsonAsync<SchematicLoadRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.Content))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing file content" });
                    return;
                }
                try
                {
                    var doc = SchematicCompiler.DeserializeJson(req.Content, verifyChecksum: req.VerifyChecksum ?? true);
                    await WriteJsonAsync(ctx.Response, 200, new
                    {
                        loaded = true,
                        document = doc,
                        schema_version = doc.SchemaVersion,
                        sha256 = doc.Metadata?.ContentSha256
                    });
                }
                catch (InvalidDataException ex)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { loaded = false, error = ex.Message });
                }
                return;
            }
            if (method == "POST" && path == "/api/schematic/import-spice")
            {
                var req = await ReadJsonAsync<ImportSpiceRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.SpiceText))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing spiceText" });
                    return;
                }
                var doc = SchematicExporter.ImportFromSpiceNetlist(req.SpiceText, req.Name);
                await WriteJsonAsync(ctx.Response, 200, new { imported = true, document = doc });
                return;
            }
            if (method == "POST" && path == "/api/cameo/run")
            {
                var req = await ReadJsonAsync<CameoRunRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.Script))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing script" });
                    return;
                }
                var res = CameoSimulationHost.RunScript(
                    req.Script,
                    _backend,
                    _library,
                    new CameoNetlistScriptOptions(
                        MaxSteps: req.MaxSteps is > 0 ? req.MaxSteps.Value : 2_000_000,
                        FileName: string.IsNullOrWhiteSpace(req.FileName) ? "workbench.cameo" : req.FileName));

                SchematicDocument? schem = null;
                string? velosimJson = null;
                string? circuitJson = null;
                if (res.Document is not null)
                {
                    schem = CameoNetlistBridge.ToSchematicDocument(res.Document, _library);
                    velosimJson = CameoNetlistBridge.ExportVeloSimNetlistJson(res.Document, _library);
                    circuitJson = CameoNetlistBridge.ExportCircuitJson(res.Document, _library);
                }

                await WriteJsonAsync(ctx.Response, res.Succeeded ? 200 : 400, new
                {
                    succeeded = res.Succeeded,
                    design = res.Document?.Name,
                    electrical_sha256 = res.Document?.ElectricalSha256,
                    layout_sha256 = res.Document?.LayoutSha256,
                    spicenet = res.FormattedSpicenet,
                    velosim_json = velosimJson,
                    circuit_json = circuitJson,
                    document = schem,
                    runs = res.Runs,
                    assertions = res.Assertions,
                    diagnostics = res.Diagnostics,
                    stdout = res.Stdout
                });
                return;
            }
            if (method == "POST" && path == "/api/schematic/import-netlist")
            {
                var req = await ReadJsonAsync<ImportFlagshipNetlistRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.Content))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing content" });
                    return;
                }
                var trimmed = req.Content.TrimStart();
                FlagshipParseResult parsed;
                string detected;
                if (trimmed.StartsWith("<svg", StringComparison.OrdinalIgnoreCase) || trimmed.StartsWith("<?xml", StringComparison.OrdinalIgnoreCase))
                {
                    detected = "polyglot_svg";
                    parsed = CameoNetlistBridge.ExtractFromPolyglotSvg(req.Content, _library, verifyHashes: req.VerifyHashes ?? true);
                }
                else if (trimmed.StartsWith('{'))
                {
                    detected = "velosim.netlist.v1";
                    parsed = CameoNetlistBridge.ImportVeloSimNetlistJson(req.Content, _library, verifyModelHashes: req.VerifyHashes ?? true);
                }
                else if (CameoNetlistScriptHost.LooksLikeCameoNetlistScript(req.Content))
                {
                    detected = "cameo.script";
                    var eval = CameoNetlistScriptHost.Evaluate(
                        req.Content,
                        new CameoNetlistScriptOptions(LibraryResolver: CameoNetlistBridge.CreateLibraryResolver(_library)));
                    parsed = new FlagshipParseResult(eval.Succeeded, eval.Document, eval.Diagnostics);
                }
                else
                {
                    detected = FlagshipNetlist.FormatId;
                    parsed = CameoNetlistBridge.Parse(req.Content, _library, verifyHashes: req.VerifyHashes ?? false);
                }

                if (!parsed.Succeeded || parsed.Document is null)
                {
                    await WriteJsonAsync(ctx.Response, 400, new
                    {
                        imported = false,
                        format = detected,
                        error = "Flagship netlist import failed.",
                        diagnostics = parsed.Diagnostics
                    });
                    return;
                }

                var elab = CameoNetlistBridge.Elaborate(parsed.Document, _library);
                if (!elab.Succeeded)
                {
                    await WriteJsonAsync(ctx.Response, 400, new
                    {
                        imported = false,
                        format = detected,
                        error = "Flagship netlist elaboration failed.",
                        diagnostics = elab.Diagnostics
                    });
                    return;
                }

                var schem = CameoNetlistBridge.ToSchematicDocument(parsed.Document, _library);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    imported = true,
                    format = detected,
                    electrical_sha256 = parsed.Document.ElectricalSha256,
                    layout_sha256 = parsed.Document.LayoutSha256,
                    rtl_block_count = parsed.Document.RtlBlocks.Count,
                    bridge_count = elab.Bridges.Count,
                    document = schem,
                    diagnostics = parsed.Diagnostics
                });
                return;
            }
            if (method == "POST" && path == "/api/schematic/export")
            {
                var req = await ReadJsonAsync<SchematicExportRequest>(ctx.Request);
                if (req?.Document is null)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing document" });
                    return;
                }
                var fmt = (req.Format ?? "spice").ToLowerInvariant();
                var analysis = ParseAnalysis(req.Analysis ?? "op");
                var numOpts = BuildSchematicAnalysisOptions(analysis, req.Start, req.Stop, req.Step);
                var exportOpts = new SchematicExportOptions(
                    Dialect: ParseDialect(fmt),
                    Analysis: analysis,
                    AnalysisOptions: numOpts,
                    SweepSourceId: req.Source,
                    IncludeComments: req.IncludeComments ?? true,
                    IncludeProbes: req.IncludeProbes ?? true);

                string content;
                string filename;
                string contentType;
                switch (fmt)
                {
                    case "spicenet":
                    {
                        var flagship = CameoNetlistBridge.FromSchematic(req.Document, _library);
                        content = FlagshipNetlist.Format(flagship);
                        filename = $"{req.Document.Name}.spicenet";
                        contentType = "text/plain; charset=utf-8";
                        break;
                    }
                    case "polyglot_svg":
                    {
                        OperatingPointOverlay? polyOverlay = null;
                        if (req.IncludeOp ?? true)
                        {
                            var compiled = SchematicCompiler.CompileToIr(req.Document, library: _library);
                            if (compiled.Succeeded && compiled.Circuit is not null)
                            {
                                var opSim = await SolveSchematicAsync(req.Document, compiled.Circuit, AnalysisKind.OperatingPoint, new Dictionary<string, double>(), null, ct);
                                if (opSim.Status == RunTerminalStatus.Succeeded)
                                {
                                    polyOverlay = SchematicCompiler.BuildOperatingPointOverlay(req.Document, opSim, req.GridSize ?? 20.0, req.ShowGrid ?? true, showOperatingPoint: true, activeSheetId: req.ActiveSheetId);
                                }
                            }
                        }
                        content = CameoNetlistBridge.ExportPolyglotSvg(req.Document, polyOverlay, _library, lightTheme: false, gridStyle: req.GridStyle);
                        filename = $"{req.Document.Name}.spice.svg";
                        contentType = "image/svg+xml; charset=utf-8";
                        break;
                    }
                    case "velosim":
                    {
                        content = CameoNetlistBridge.ExportVeloSimNetlistJson(req.Document, _library);
                        filename = $"{req.Document.Name}.velosim.json";
                        contentType = "application/json; charset=utf-8";
                        break;
                    }
                    case "circuit_json":
                    {
                        content = CameoNetlistBridge.ExportCircuitJson(req.Document, _library);
                        filename = $"{req.Document.Name}.circuit.json";
                        contentType = "application/json; charset=utf-8";
                        break;
                    }
                    case "spice":
                    case "spice3f5":
                    case "ngspice":
                    case "xyce":
                        content = SchematicExporter.ExportNetlist(req.Document, exportOpts, library: _library);
                        filename = $"{req.Document.Name}.cir";
                        contentType = "text/plain; charset=utf-8";
                        break;
                    case "ltspice":
                        content = SchematicExporter.ExportNetlist(req.Document, exportOpts, library: _library);
                        filename = $"{req.Document.Name}.net";
                        contentType = "text/plain; charset=utf-8";
                        break;
                    case "spectre":
                        content = SchematicExporter.ExportNetlist(req.Document, exportOpts, library: _library);
                        filename = $"{req.Document.Name}.scs";
                        contentType = "text/plain; charset=utf-8";
                        break;
                    case "cameo":
                    case "starlark":
                        content = SchematicExporter.ExportCameoScript(req.Document, library: _library);
                        filename = $"{req.Document.Name}.cameo";
                        contentType = "text/plain; charset=utf-8";
                        break;
                    case "bom":
                        content = SchematicExporter.ExportBomCsv(req.Document, _library);
                        filename = $"{req.Document.Name}.bom.csv";
                        contentType = "text/csv; charset=utf-8";
                        break;
                    case "bundle":
                        content = SchematicExporter.ExportBundleJson(req.Document, exportOpts, library: _library);
                        filename = $"{req.Document.Name}.bundle.json";
                        contentType = "application/json; charset=utf-8";
                        break;
                    case "json":
                        content = SchematicCompiler.SerializeJson(req.Document, _library);
                        filename = $"{req.Document.Name}.spice.json";
                        contentType = "application/json; charset=utf-8";
                        break;
                    case "svg":
                    case "svg_light":
                    {
                        OperatingPointOverlay? opOverlay = null;
                        if (req.IncludeOp ?? true)
                        {
                            var compiled = SchematicCompiler.CompileToIr(req.Document, library: _library);
                            if (compiled.Succeeded && compiled.Circuit is not null)
                            {
                                var opSim = await SolveSchematicAsync(req.Document, compiled.Circuit, AnalysisKind.OperatingPoint, new Dictionary<string, double>(), null, ct);
                                if (opSim.Status == RunTerminalStatus.Succeeded)
                                {
                                    opOverlay = SchematicCompiler.BuildOperatingPointOverlay(req.Document, opSim, req.GridSize ?? 20.0, req.ShowGrid ?? true, showOperatingPoint: true, activeSheetId: req.ActiveSheetId);
                                }
                            }
                        }
                        content = SchematicCompiler.ExportSvg(req.Document, opOverlay, _library, lightTheme: fmt == "svg_light", gridStyle: req.GridStyle, activeSheetId: req.ActiveSheetId);
                        filename = $"{req.Document.Name}.svg";
                        contentType = "image/svg+xml; charset=utf-8";
                        break;
                    }
                    default:
                        await WriteJsonAsync(ctx.Response, 400, new { error = $"unsupported export format '{fmt}'" });
                        return;
                }

                await WriteJsonAsync(ctx.Response, 200, new
                {
                    format = fmt,
                    filename,
                    content_type = contentType,
                    content
                });
                return;
            }

            // ---- SCHEMATIC AUTO-CONNECT & ROUTING GLOSS ----
            if (method == "POST" && path == "/api/schematic/auto-connect")
            {
                var req = await ReadJsonAsync<SchematicAutoConnectRequest>(ctx.Request);
                if (req?.Document is null)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing document" });
                    return;
                }
                var opts = new AutoConnectOptions(
                    PinTouchTolerance: req.PinTouchTolerance ?? 14.0,
                    WireTapTolerance: req.WireTapTolerance ?? 10.0,
                    EnableInlineWireSplit: req.EnableInlineWireSplit ?? true,
                    MergeExistingNetsOnTouch: req.MergeExistingNetsOnTouch ?? true,
                    ConnectGroundRolePins: req.ConnectGroundRolePins ?? true,
                    ConnectSheetPorts: req.ConnectSheetPorts ?? true,
                    ConnectAlignedFloatingPins: req.ConnectAlignedFloatingPins ?? string.IsNullOrWhiteSpace(req.DroppedInstanceId),
                    AlignedFloatingMaxDistance: req.AlignedFloatingMaxDistance ?? 80.0);

                var res = !string.IsNullOrWhiteSpace(req.DroppedInstanceId)
                    ? SchematicWiringEngine.AutoConnectComponentOnDrop(req.Document, req.ActiveSheetId, req.DroppedInstanceId, _library, opts)
                    : SchematicWiringEngine.AutoConnectSheet(req.Document, req.ActiveSheetId, _library, opts);

                var updatedDoc = string.Equals(req.Document.RootSheet.SheetId, res.UpdatedSheet.SheetId, StringComparison.OrdinalIgnoreCase)
                    ? req.Document with { RootSheet = res.UpdatedSheet }
                    : req.Document with
                    {
                        SubSheets = req.Document.SubSheets?.Select(s =>
                            string.Equals(s.SheetId, res.UpdatedSheet.SheetId, StringComparison.OrdinalIgnoreCase) ? res.UpdatedSheet : s).ToList()
                    };

                var gloss = SchematicWiringEngine.GlossDocument(updatedDoc, req.ActiveSheetId, _library);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    document = gloss.UpdatedDocument,
                    pins_connected = res.PinsConnected,
                    nets_merged = res.NetsMerged,
                    wires_split = res.WiresSplit,
                    actions = res.Actions,
                    metrics = gloss.RoutingPlan.Metrics,
                    svg = SchematicCompiler.ExportSvg(gloss.UpdatedDocument, library: _library, gridStyle: req.GridStyle, activeSheetId: req.ActiveSheetId)
                });
                return;
            }
            if (method == "POST" && path == "/api/schematic/gloss")
            {
                var req = await ReadJsonAsync<SchematicGlossRequest>(ctx.Request);
                if (req?.Document is null)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing document" });
                    return;
                }
                var gloss = SchematicWiringEngine.GlossDocument(req.Document, req.ActiveSheetId, _library);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    document = gloss.UpdatedDocument,
                    metrics = gloss.RoutingPlan.Metrics,
                    crossings = gloss.RoutingPlan.Crossings,
                    svg = SchematicCompiler.ExportSvg(gloss.UpdatedDocument, library: _library, gridStyle: req.GridStyle, activeSheetId: req.ActiveSheetId)
                });
                return;
            }

            // ---- SCHEMATIC COMPILE & LIVE SIMULATE ----
            if (method == "POST" && path == "/api/schematic/compile")
            {
                var req = await ReadJsonAsync<SchematicSimRequest>(ctx.Request);
                if (req?.Document is null)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing document" });
                    return;
                }
                var compiled = SchematicCompiler.CompileToIr(req.Document, library: _library);
                var analysis = ParseAnalysis(req.Analysis ?? "op");
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    erc_ok = compiled.Succeeded,
                    diagnostics = compiled.Diagnostics,
                    svg = SchematicCompiler.ExportSvg(req.Document, library: _library, gridStyle: req.GridStyle, activeSheetId: req.ActiveSheetId),
                    spice = compiled.Succeeded ? SchematicCompiler.ExportSpiceNetlist(req.Document, analysis, library: _library) : ""
                });
                return;
            }
            if (method == "POST" && path == "/api/schematic/simulate")
            {
                var req = await ReadJsonAsync<SchematicSimRequest>(ctx.Request);
                if (req?.Document is null)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing document" });
                    return;
                }
                var gridSize = req.GridSize is > 2.0 ? req.GridSize.Value : 20.0;
                var showGrid = req.ShowGrid ?? true;
                var showOp = req.ShowOp ?? true;
                var doc = SchematicCompiler.EmbedReferencedLibraryAssets(req.Document, _library);
                var compiled = SchematicCompiler.CompileToIr(doc, library: _library);
                string rawMode = (req.Analysis ?? "op").Trim().ToLowerInvariant();
                bool isPzMode = rawMode == "pz";
                bool isStbMode = rawMode == "stb";
                var analysis = (isPzMode || isStbMode) ? AnalysisKind.Ac : ParseAnalysis(rawMode);
                if (!compiled.Succeeded || compiled.Circuit is null)
                {
                    var failSvg = SchematicCompiler.ExportSvg(
                        doc,
                        new OperatingPointOverlay(
                            new Dictionary<string, double>(),
                            new Dictionary<string, double>(),
                            gridSize,
                            showGrid,
                            ShowOperatingPoint: false),
                        _library,
                        lightTheme: req.LightTheme ?? false,
                        gridStyle: req.GridStyle,
                        activeSheetId: req.ActiveSheetId);
                    await WriteJsonAsync(ctx.Response, 200, new
                    {
                        erc_ok = false,
                        diagnostics = compiled.Diagnostics,
                        svg = failSvg,
                        spice = "",
                        status = "ErcFailed"
                    });
                    return;
                }

                var numOpts = BuildSchematicAnalysisOptions(
                    analysis,
                    isStbMode ? (req.Start ?? 1.0) : req.Start,
                    isStbMode ? (req.Stop ?? 1e7) : req.Stop,
                    isStbMode ? (req.Step ?? 20.0) : req.Step);
                var sim = await SolveSchematicAsync(doc, compiled.Circuit, analysis, numOpts, req.Source, ct, req.OutNode);

                // Always solve DC Operating Point so live node voltages & branch currents display directly on the schematic!
                var opSim = analysis == AnalysisKind.OperatingPoint
                    ? sim
                    : await SolveSchematicAsync(doc, compiled.Circuit, AnalysisKind.OperatingPoint, new Dictionary<string, double>(), null, ct);

                JsonElement? pzResult = null;
                if (isPzMode)
                {
                    try
                    {
                        var pzDeck = SchematicCompiler.ExportSpiceNetlist(doc, AnalysisKind.OperatingPoint, library: _library);
                        string? outNode = req.OutNode ?? PickDefaultOutputNode(compiled.Circuit);
                        string? inSrc = req.Source ?? compiled.Circuit.Devices.FirstOrDefault(d => d.KindId == "spice.vsrc")?.Id;
                        string pzJson = _backend.RunPoleZeroJson(pzDeck, outNode, "0", inSrc);
                        using var jdoc = JsonDocument.Parse(pzJson);
                        pzResult = jdoc.RootElement.Clone();
                    }
                    catch (Exception ex)
                    {
                        using var jdoc = JsonDocument.Parse(JsonSerializer.Serialize(new { error = ex.Message }));
                        pzResult = jdoc.RootElement.Clone();
                    }
                }

                PowerAndSoaReport? powerSoa = null;
                try
                {
                    var opDeck = SchematicCompiler.ExportSpiceNetlist(doc, AnalysisKind.OperatingPoint, library: _library);
                    using var psSession = _backend.CreateLiveSession(opDeck);
                    powerSoa = ParsePowerAndSoa(psSession.GetPowerLedgerJson(), doc);
                }
                catch { }

                Dictionary<string, double>? compPowers = null;
                HashSet<string>? overstressed = null;
                if (powerSoa is not null)
                {
                    compPowers = new Dictionary<string, double>(StringComparer.OrdinalIgnoreCase);
                    overstressed = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                    foreach (var c in powerSoa.Components)
                    {
                        compPowers[c.Id] = c.PowerW;
                        if (c.Overstressed) overstressed.Add(c.Id);
                    }
                }

                OperatingPointOverlay overlay = opSim.Status == RunTerminalStatus.Succeeded
                    ? SchematicCompiler.BuildOperatingPointOverlay(doc, opSim, gridSize, showGrid, showOp, activeSheetId: req.ActiveSheetId) with
                    {
                        ColorWiresByVoltage = req.ColorWiresByVoltage ?? true,
                        ComponentPowersW = compPowers,
                        OverstressedComponents = overstressed
                    }
                    : new OperatingPointOverlay(
                        new Dictionary<string, double>(),
                        new Dictionary<string, double>(),
                        gridSize,
                        showGrid,
                        ShowOperatingPoint: false);

                var netCurrents = ComputeNetCurrents(doc, powerSoa, overlay.BranchCurrents, req.ActiveSheetId);

                var svg = SchematicCompiler.ExportSvg(
                    doc,
                    overlay,
                    _library,
                    lightTheme: req.LightTheme ?? false,
                    gridStyle: req.GridStyle,
                    activeSheetId: req.ActiveSheetId);
                var ds = _waveforms.Store(sim);
                var view = WaveformSessionEngine.SliceViewport(ds, maxBuckets: 2048);

                object? stabilitySummary = null;
                if (isStbMode && view.BodeMetrics is { Count: > 0 })
                {
                    string targetOut = req.OutNode ?? PickDefaultOutputNode(compiled.Circuit) ?? "";
                    var primary = view.BodeMetrics.Values.FirstOrDefault(m =>
                                      !string.IsNullOrEmpty(targetOut) &&
                                      m.SignalId.Equals($"v({targetOut})", StringComparison.OrdinalIgnoreCase))
                                  ?? view.BodeMetrics.Values.First();
                    bool stable = !primary.PhaseMarginDeg.HasValue || primary.PhaseMarginDeg.Value > 0.0;
                    stabilitySummary = new
                    {
                        signal = primary.SignalId,
                        dc_gain_db = FiniteOrNull(primary.DcGainDb),
                        cutoff_3db_hz = FiniteOrNull(primary.Cutoff3DbHz),
                        unity_gain_freq_hz = FiniteOrNull(primary.UnityGainFreqHz),
                        phase_margin_deg = FiniteOrNull(primary.PhaseMarginDeg),
                        phase_cross_180_hz = FiniteOrNull(primary.PhaseCross180Hz),
                        gain_margin_db = FiniteOrNull(primary.GainMarginDb),
                        stable
                    };
                }

                var spiceText = SchematicExporter.ExportNetlist(
                    doc,
                    new SchematicExportOptions(NetlistDialect.CanonicalSpice3f5, analysis, numOpts, req.Source),
                    library: _library);
                var liveTelemetry = ComputeLivePhysicsTelemetry(doc, powerSoa);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    erc_ok = true,
                    diagnostics = compiled.Diagnostics,
                    svg,
                    spice = spiceText,
                    status = sim.Status.ToString(),
                    backend = sim.BackendId,
                    error_message = sim.ErrorMessage,
                    op_voltages = overlay.NodeVoltages,
                    op_currents = overlay.BranchCurrents,
                    net_currents = netCurrents,
                    power_soa = powerSoa,
                    live_telemetry = liveTelemetry,
                    pz_result = pzResult,
                    stability_summary = stabilitySummary,
                    dataset_id = ds.DatasetId,
                    axis_name = view.AxisName,
                    axis_unit = view.AxisUnit,
                    is_complex = view.IsComplex,
                    sample_count = view.TotalSamples,
                    decimated = view.Decimated,
                    axis = view.Axis,
                    series = view.Series,
                    phase_deg = view.PhaseDeg,
                    complex_re = view.ComplexReal,
                    complex_im = view.ComplexImag,
                    bode_metrics = view.BodeMetrics
                });
                return;
            }
            if (method == "POST" && path == "/api/schematic/export-interactive-html")
            {
                var req = await ReadJsonAsync<SchematicInteractiveShareRequest>(ctx.Request);
                if (req?.Document is null)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing document" });
                    return;
                }
                var doc = SchematicCompiler.EmbedReferencedLibraryAssets(req.Document, _library);
                var compiled = SchematicCompiler.CompileToIr(doc, library: _library);
                if (!compiled.Succeeded || compiled.Circuit is null)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "ERC validation failed", diagnostics = compiled.Diagnostics });
                    return;
                }

                string mode = string.IsNullOrWhiteSpace(req.Analysis) ? "tran" : req.Analysis.Trim().ToLowerInvariant();
                var opSim = await SolveSchematicAsync(doc, compiled.Circuit, AnalysisKind.OperatingPoint, new Dictionary<string, double>(), null, ct);

                WaveformDataset? waveDs = null;
                if (!string.IsNullOrWhiteSpace(req.DatasetId) && _waveforms.TryGet(req.DatasetId, out var cachedDs))
                {
                    waveDs = cachedDs;
                }
                else
                {
                    var kind = mode is "pz" or "stb" ? AnalysisKind.Ac : ParseAnalysis(mode);
                    var numOpts = BuildSchematicAnalysisOptions(kind, null, null, null);
                    var sim = await SolveSchematicAsync(doc, compiled.Circuit, kind, numOpts, null, ct);
                    if (sim.Status == RunTerminalStatus.Succeeded)
                    {
                        waveDs = WaveformDataset.FromManifest(sim);
                    }
                }

                OperatingPointOverlay overlay = opSim.Status == RunTerminalStatus.Succeeded
                    ? SchematicCompiler.BuildOperatingPointOverlay(doc, opSim, 20.0, true, true, activeSheetId: req.ActiveSheetId) with
                    {
                        ColorWiresByVoltage = req.ColorWiresByVoltage ?? true
                    }
                    : new OperatingPointOverlay(new Dictionary<string, double>(), new Dictionary<string, double>(), 20.0, true, false);

                string svg = SchematicCompiler.ExportSvg(
                    doc,
                    overlay,
                    _library,
                    lightTheme: req.LightTheme ?? false,
                    gridStyle: req.GridStyle,
                    activeSheetId: req.ActiveSheetId);

                string spiceText = SchematicCompiler.ExportSpiceNetlist(doc, AnalysisKind.OperatingPoint, library: _library);
                var opMap = new Dictionary<string, double>(StringComparer.OrdinalIgnoreCase);
                foreach (var kv in overlay.NodeVoltages) opMap[$"V({kv.Key})"] = kv.Value;
                foreach (var kv in overlay.BranchCurrents) opMap[$"I({kv.Key})"] = kv.Value;

                string html = EngineeringAnalytics.GenerateInteractiveShareHtml(new InteractiveShareHtmlRequest(
                    CircuitName: string.IsNullOrWhiteSpace(doc.Name) ? "Spice Circuit" : doc.Name,
                    AnalysisKind: mode,
                    SchematicSvg: svg,
                    SpiceNetlist: spiceText,
                    Summary: req.Summary ?? doc.Metadata?.Description,
                    OperatingPointVoltages: opMap,
                    Waveform: waveDs));

                string safeName = System.Text.RegularExpressions.Regex.Replace(doc.Name ?? "circuit", @"[^a-zA-Z0-9_\-]+", "_");
                ctx.Response.AddHeader("Content-Disposition", $"attachment; filename=\"{safeName}_interactive.html\"");
                await WriteTextAsync(ctx.Response, 200, "text/html; charset=utf-8", html);
                return;
            }
            if (method == "POST" && path == "/api/deck/simulate")
            {
                var req = await ReadJsonAsync<DeckSimRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.Deck))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing deck text" });
                    return;
                }
                var analysis = ParseAnalysis(req.Analysis ?? "op");
                var numOpts = new Dictionary<string, double>();
                switch (analysis)
                {
                    case AnalysisKind.DcSweep:
                        numOpts["start"] = req.Start ?? 0.0;
                        numOpts["stop"] = req.Stop ?? 1.2;
                        numOpts["step"] = req.Step ?? 0.1;
                        break;
                    case AnalysisKind.Ac:
                    case AnalysisKind.Noise:
                    case AnalysisKind.SParameters:
                        numOpts["f_start_hz"] = req.Start ?? 100.0;
                        numOpts["f_stop_hz"] = req.Stop ?? 1e6;
                        numOpts["points_per_decade"] = req.Step ?? 10.0;
                        numOpts["z0_ohms"] = 50.0;
                        break;
                    case AnalysisKind.Transient:
                        numOpts["step_s"] = req.Step ?? 1e-6;
                        numOpts["stop_s"] = req.Stop ?? 2e-4;
                        numOpts["method"] = 1.0;
                        break;
                    case AnalysisKind.HarmonicBalance:
                        numOpts["fundamental_hz"] = req.Start ?? 1e6;
                        numOpts["harmonics"] = req.Stop ?? 7.0;
                        break;
                    case AnalysisKind.PeriodicSteadyState:
                        numOpts["fundamental_hz"] = req.Start ?? 1e6;
                        numOpts["steps_per_period"] = req.Stop ?? 64.0;
                        numOpts["method"] = 1.0;
                        break;
                }

                var sim = await _backend.RunSpiceDeckAsync(
                    "workbench_deck",
                    req.Deck,
                    analysis,
                    new SpiceDeckExecutionOptions(
                        SweepSourceId: req.Source,
                        NoiseOutPositive: req.OutNode ?? "out",
                        NoiseInputSourceId: req.Source ?? "V1",
                        SParamPorts: [("p1", "0"), ("p2", "0")],
                        NumericOptions: numOpts),
                    ct);
                var ds = _waveforms.Store(sim);
                var view = WaveformSessionEngine.SliceViewport(ds, maxBuckets: 2048);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    status = sim.Status.ToString(),
                    backend = sim.BackendId,
                    error_message = sim.ErrorMessage,
                    dataset_id = ds.DatasetId,
                    axis_name = view.AxisName,
                    axis_unit = view.AxisUnit,
                    is_complex = view.IsComplex,
                    sample_count = view.TotalSamples,
                    decimated = view.Decimated,
                    axis = view.Axis,
                    series = view.Series,
                    phase_deg = view.PhaseDeg,
                    complex_re = view.ComplexReal,
                    complex_im = view.ComplexImag,
                    bode_metrics = view.BodeMetrics
                });
                return;
            }

            // ---- SIMD WAVEFORM VIEWER ENDPOINTS ----
            if (method == "POST" && path == "/api/waveform/slice")
            {
                var req = await ReadJsonAsync<WaveformSliceRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.DatasetId))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing dataset_id" });
                    return;
                }
                if (!_waveforms.TryGet(req.DatasetId, out var ds))
                {
                    await WriteJsonAsync(ctx.Response, 404, new { error = $"dataset '{req.DatasetId}' not found or evicted" });
                    return;
                }
                int maxBuckets = Math.Clamp(req.MaxBuckets ?? 1024, 32, 8192);
                var slice = WaveformSessionEngine.SliceViewport(
                    ds,
                    req.XMin,
                    req.XMax,
                    maxBuckets,
                    req.Signals,
                    req.Expressions);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    dataset_id = slice.DatasetId,
                    axis_name = slice.AxisName,
                    axis_unit = slice.AxisUnit,
                    is_complex = slice.IsComplex,
                    total_samples = slice.TotalSamples,
                    returned_samples = slice.ReturnedSamples,
                    decimated = slice.Decimated,
                    axis = slice.Axis,
                    series = slice.Series,
                    phase_deg = slice.PhaseDeg,
                    complex_re = slice.ComplexReal,
                    complex_im = slice.ComplexImag,
                    bode_metrics = slice.BodeMetrics
                });
                return;
            }
            if (method == "POST" && path == "/api/waveform/measure")
            {
                var req = await ReadJsonAsync<WaveformMeasureRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.DatasetId) || string.IsNullOrWhiteSpace(req.Signal))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing dataset_id or signal" });
                    return;
                }
                if (!_waveforms.TryGet(req.DatasetId, out var ds))
                {
                    await WriteJsonAsync(ctx.Response, 404, new { error = $"dataset '{req.DatasetId}' not found or evicted" });
                    return;
                }
                var m = WaveformSessionEngine.MeasureWindow(ds, req.Signal, req.CursorAX, req.CursorBX);
                await WriteJsonAsync(ctx.Response, 200, FormatMeasurementJson(m));
                return;
            }
            if (method == "POST" && path == "/api/waveform/math")
            {
                var req = await ReadJsonAsync<WaveformMathRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.DatasetId) || string.IsNullOrWhiteSpace(req.Expression))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing dataset_id or expression" });
                    return;
                }
                if (!_waveforms.TryGet(req.DatasetId, out var ds))
                {
                    await WriteJsonAsync(ctx.Response, 404, new { error = $"dataset '{req.DatasetId}' not found or evicted" });
                    return;
                }
                int maxBuckets = Math.Clamp(req.MaxBuckets ?? 2048, 32, 8192);
                string label = req.Expression.Trim();
                var slice = WaveformSessionEngine.SliceViewport(
                    ds,
                    req.XMin,
                    req.XMax,
                    maxBuckets,
                    signals: [],
                    expressions: [label]);
                var meas = WaveformSessionEngine.MeasureWindow(ds, label);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    dataset_id = ds.DatasetId,
                    expression = label,
                    axis = slice.Axis,
                    values = slice.Series.TryGetValue(label, out var vals) ? vals : [],
                    decimated = slice.Decimated,
                    measurement = FormatMeasurementJson(meas)
                });
                return;
            }
            if (method == "POST" && path == "/api/waveform/fft")
            {
                var req = await ReadJsonAsync<WaveformFftRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.DatasetId) || string.IsNullOrWhiteSpace(req.Signal))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing dataset_id or signal" });
                    return;
                }
                if (!_waveforms.TryGet(req.DatasetId, out var ds))
                {
                    await WriteJsonAsync(ctx.Response, 404, new { error = $"dataset '{req.DatasetId}' not found or evicted" });
                    return;
                }
                var fft = WaveformSessionEngine.ComputeFftSpectrum(
                    ds, req.Signal, req.Window ?? "hann", req.TStart, req.TStop, req.MaxFftPoints);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    dataset_id = fft.DatasetId,
                    expression = fft.Expression,
                    window = fft.Window,
                    fft_size = fft.FftSize,
                    sample_rate_hz = FiniteOrNull(fft.SampleRateHz),
                    frequency_resolution_hz = FiniteOrNull(fft.FrequencyResolutionHz),
                    frequencies_hz = fft.FrequenciesHz,
                    magnitude_linear = fft.MagnitudeLinear,
                    magnitude_db = fft.MagnitudeDb,
                    fundamental_hz = FiniteOrNull(fft.FundamentalHz),
                    fundamental_peak = FiniteOrNull(fft.FundamentalPeak),
                    fundamental_db = FiniteOrNull(fft.FundamentalDb),
                    thd_percent = FiniteOrNull(fft.ThdPercent),
                    thd_db = FiniteOrNull(fft.ThdDb),
                    snr_db = FiniteOrNull(fft.SnrDb),
                    sinad_db = FiniteOrNull(fft.SinadDb),
                    sfdr_db = FiniteOrNull(fft.SfdrDb),
                    enob_bits = FiniteOrNull(fft.EnobBits),
                    noise_floor_db = FiniteOrNull(fft.NoiseFloorDb),
                    harmonics = fft.Harmonics?.Select(h => new
                    {
                        order = h.Order,
                        frequency_hz = FiniteOrNull(h.FrequencyHz),
                        magnitude_linear = FiniteOrNull(h.MagnitudeLinear),
                        magnitude_db = FiniteOrNull(h.MagnitudeDb),
                        relative_db = FiniteOrNull(h.RelativeDb)
                    }).ToArray()
                });
                return;
            }
            if (method == "POST" && path == "/api/waveform/eye")
            {
                var req = await ReadJsonAsync<WaveformEyeRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.DatasetId) || string.IsNullOrWhiteSpace(req.Signal))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing dataset_id or signal" });
                    return;
                }
                if (!_waveforms.TryGet(req.DatasetId, out var ds))
                {
                    await WriteJsonAsync(ctx.Response, 404, new { error = $"dataset '{req.DatasetId}' not found or evicted" });
                    return;
                }
                double uiS = req.UnitIntervalS ?? (ds.Axis.Length >= 2 ? Math.Max(1e-12, (ds.Axis[^1] - ds.Axis[0]) / 8.0) : 1e-6);
                var eye = WaveformSessionEngine.BuildEyeDiagram(
                    ds,
                    req.Signal,
                    uiS,
                    req.TriggerOffsetS ?? 0.0,
                    req.UiSpan ?? 2,
                    req.SamplesPerTrace ?? 128,
                    req.MaxTraces ?? 64);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    dataset_id = eye.DatasetId,
                    expression = eye.Expression,
                    unit_interval_s = eye.UnitIntervalS,
                    ui_span = eye.UiSpan,
                    phase_axis_s = eye.PhaseAxisS,
                    traces = eye.Traces,
                    threshold_v = FiniteOrNull(eye.ThresholdV),
                    eye_height_v = FiniteOrNull(eye.EyeHeightV),
                    eye_width_s = FiniteOrNull(eye.EyeWidthS),
                    jitter_pp_s = FiniteOrNull(eye.JitterPeakToPeakS)
                });
                return;
            }
            if (method == "POST" && path == "/api/waveform/digital")
            {
                var req = await ReadJsonAsync<WaveformDigitalRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.DatasetId))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing dataset_id" });
                    return;
                }
                if (!_waveforms.TryGet(req.DatasetId, out var ds))
                {
                    await WriteJsonAsync(ctx.Response, 404, new { error = $"dataset '{req.DatasetId}' not found or evicted" });
                    return;
                }
                var lanes = WaveformSessionEngine.ExtractDigitalLanes(ds, req.Signals, req.ThresholdV, req.HysteresisV);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    dataset_id = ds.DatasetId,
                    axis_name = ds.AxisName,
                    axis_unit = ds.AxisUnit,
                    x_min = ds.Axis.Length > 0 ? ds.Axis[0] : 0.0,
                    x_max = ds.Axis.Length > 0 ? ds.Axis[^1] : 0.0,
                    lanes = lanes.Select(l => new
                    {
                        signal = l.SignalId,
                        threshold_v = l.ThresholdV,
                        hysteresis_v = l.HysteresisV,
                        edge_count = l.EdgeCount,
                        duty_cycle = l.DutyCycle,
                        transitions = l.Transitions.Select(t => new { time = t.Time, state = t.State.ToString() }).ToArray()
                    }).ToArray()
                });
                return;
            }
            if (method == "POST" && path == "/api/waveform/envelope")
            {
                var req = await ReadJsonAsync<WaveformEnvelopeRequest>(ctx.Request);
                if (req is null || req.DatasetIds is not { Length: > 0 } || string.IsNullOrWhiteSpace(req.Signal))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing dataset_ids or signal" });
                    return;
                }
                var datasets = new List<WaveformDataset>();
                foreach (var id in req.DatasetIds)
                {
                    if (_waveforms.TryGet(id, out var ds)) datasets.Add(ds);
                }
                if (datasets.Count == 0)
                {
                    await WriteJsonAsync(ctx.Response, 404, new { error = "no matching datasets found in cache" });
                    return;
                }
                var env = WaveformSessionEngine.ComputeFamilyEnvelope(datasets, req.Signal, req.GridPoints ?? 512);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    expression = env.Expression,
                    axis_name = env.AxisName,
                    axis_unit = env.AxisUnit,
                    run_count = env.RunCount,
                    axis = env.Axis,
                    min = env.Min,
                    max = env.Max,
                    mean = env.Mean,
                    stddev = env.StdDev,
                    plus3_sigma = env.Plus3Sigma,
                    minus3_sigma = env.Minus3Sigma
                });
                return;
            }
            if (method == "POST" && path == "/api/waveform/export")
            {
                var req = await ReadJsonAsync<WaveformExportRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.DatasetId))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing dataset_id" });
                    return;
                }
                if (!_waveforms.TryGet(req.DatasetId, out var ds))
                {
                    await WriteJsonAsync(ctx.Response, 404, new { error = $"dataset '{req.DatasetId}' not found or evicted" });
                    return;
                }
                string fmt = (req.Format ?? "fst").Trim().ToLowerInvariant();
                bool includeDig = req.IncludeDigital ?? true;
                if (fmt == "fst")
                {
                    byte[] bytes = WaveformExportAndWcp.ExportFstBytes(ds, includeDig, req.ThresholdV);
                    ctx.Response.AddHeader("Content-Disposition", $"attachment; filename=\"spice_{ds.DatasetId}.fst\"");
                    await WriteBytesAsync(ctx.Response, 200, "application/octet-stream", bytes);
                    return;
                }
                if (fmt == "vcd")
                {
                    string vcd = WaveformSessionEngine.ExportVcd(ds, includeDig, req.ThresholdV);
                    ctx.Response.AddHeader("Content-Disposition", $"attachment; filename=\"spice_{ds.DatasetId}.vcd\"");
                    await WriteTextAsync(ctx.Response, 200, "text/plain; charset=utf-8", vcd);
                    return;
                }
                if (fmt == "csv")
                {
                    string csv = WaveformSessionEngine.ExportCsv(ds);
                    ctx.Response.AddHeader("Content-Disposition", $"attachment; filename=\"spice_{ds.DatasetId}.csv\"");
                    await WriteTextAsync(ctx.Response, 200, "text/csv; charset=utf-8", csv);
                    return;
                }
                if (fmt is "hdf5" or "h5")
                {
                    byte[] h5 = ScientificWaveformFormats.WriteHdf5Bytes(ds);
                    ctx.Response.AddHeader("Content-Disposition", $"attachment; filename=\"spice_{ds.DatasetId}.h5\"");
                    await WriteBytesAsync(ctx.Response, 200, "application/x-hdf5", h5);
                    return;
                }
                if (fmt is "arrow" or "feather")
                {
                    byte[] arrow = ScientificWaveformFormats.WriteArrowIpcBytes(ds);
                    ctx.Response.AddHeader("Content-Disposition", $"attachment; filename=\"spice_{ds.DatasetId}.arrow\"");
                    await WriteBytesAsync(ctx.Response, 200, "application/vnd.apache.arrow.file", arrow);
                    return;
                }
                await WriteJsonAsync(ctx.Response, 400, new { error = $"unsupported export format '{fmt}' (expected fst, vcd, csv, hdf5, or arrow)" });
                return;
            }
            if (method == "POST" && path == "/api/waveform/surfer-wcp")
            {
                var req = await ReadJsonAsync<SurferWcpRequest>(ctx.Request);
                if (req is null)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing payload" });
                    return;
                }
                string host = string.IsNullOrWhiteSpace(req.Host) ? "127.0.0.1" : req.Host.Trim();
                int port = req.Port is > 0 and <= 65535 ? req.Port.Value : 54321;
                string cmdKind = (req.Command ?? "load").Trim().ToLowerInvariant();
                string? outFile = null;
                string cmdJson;
                if (cmdKind == "set_cursor")
                {
                    cmdJson = SurferWcpClient.BuildSetCursorCommand(req.Timestamp ?? 0UL);
                }
                else if (cmdKind == "add_variables")
                {
                    cmdJson = SurferWcpClient.BuildAddVariablesCommand(req.Variables ?? []);
                }
                else
                {
                    if (string.IsNullOrWhiteSpace(req.DatasetId))
                    {
                        await WriteJsonAsync(ctx.Response, 400, new { error = "missing dataset_id" });
                        return;
                    }
                    if (!_waveforms.TryGet(req.DatasetId, out var ds))
                    {
                        await WriteJsonAsync(ctx.Response, 404, new { error = $"dataset '{req.DatasetId}' not found or evicted" });
                        return;
                    }
                    outFile = Path.Combine(Path.GetTempPath(), $"spice_surfer_{ds.DatasetId}.fst");
                    WaveformExportAndWcp.WriteFstFile(ds, outFile, includeDigitalLanes: true);
                    cmdJson = SurferWcpClient.BuildLoadWaveformCommand(outFile);
                }
                var wcp = await SurferWcpClient.SendCommandAsync(host, port, cmdJson, TimeSpan.FromMilliseconds(800), ct);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    dataset_id = req.DatasetId,
                    command = cmdKind,
                    fst_path = outFile,
                    host,
                    port,
                    connected = wcp.Connected,
                    command_json = wcp.CommandJson,
                    response_json = wcp.ResponseJson,
                    error_message = wcp.ErrorMessage
                });
                return;
            }
            if (method == "POST" && path == "/api/waveform/timing")
            {
                var req = await ReadJsonAsync<WaveformTimingRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.DatasetId) || string.IsNullOrWhiteSpace(req.Signal))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing dataset_id or signal" });
                    return;
                }
                if (!_waveforms.TryGet(req.DatasetId, out var ds))
                {
                    await WriteJsonAsync(ctx.Response, 404, new { error = $"dataset '{req.DatasetId}' not found or evicted" });
                    return;
                }
                var tm = WaveformSessionEngine.ComputeTimingMetrics(
                    ds, req.Signal, req.ReferenceSignal, req.SettlingBandPercent ?? 2.0);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    dataset_id = tm.DatasetId,
                    expression = tm.Expression,
                    low_level = FiniteOrNull(tm.LowLevel),
                    high_level = FiniteOrNull(tm.HighLevel),
                    rise_time_s = FiniteOrNull(tm.RiseTime10To90S),
                    fall_time_s = FiniteOrNull(tm.FallTime90To10S),
                    slew_rise_v_per_s = FiniteOrNull(tm.SlewRateRiseVPerS),
                    slew_fall_v_per_s = FiniteOrNull(tm.SlewRateFallVPerS),
                    overshoot_percent = FiniteOrNull(tm.OvershootPercent),
                    undershoot_percent = FiniteOrNull(tm.UndershootPercent),
                    settling_time_s = FiniteOrNull(tm.SettlingTimeS),
                    settling_band_percent = tm.SettlingBandPercent,
                    period_s = FiniteOrNull(tm.PeriodS),
                    frequency_hz = FiniteOrNull(tm.FrequencyHz),
                    pulse_width_s = FiniteOrNull(tm.PulseWidthS),
                    duty_cycle_percent = FiniteOrNull(tm.DutyCyclePercent),
                    reference_expression = tm.ReferenceExpression,
                    propagation_delay_s = FiniteOrNull(tm.PropagationDelayS)
                });
                return;
            }
            if (method == "POST" && path == "/api/waveform/diff")
            {
                var req = await ReadJsonAsync<WaveformDiffRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.ReferenceDatasetId) ||
                    string.IsNullOrWhiteSpace(req.CurrentDatasetId) || string.IsNullOrWhiteSpace(req.Signal))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing referenceDatasetId, currentDatasetId, or signal" });
                    return;
                }
                if (!_waveforms.TryGet(req.ReferenceDatasetId, out var refDs) ||
                    !_waveforms.TryGet(req.CurrentDatasetId, out var curDs))
                {
                    await WriteJsonAsync(ctx.Response, 404, new { error = "reference or current dataset not found in cache" });
                    return;
                }
                var diff = WaveformSessionEngine.CompareDatasets(
                    refDs, curDs, req.Signal,
                    req.AbsTolerance ?? 1e-3,
                    req.RelTolerance ?? 1e-2,
                    req.MaxPoints ?? 1024);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    reference_dataset_id = diff.ReferenceDatasetId,
                    current_dataset_id = diff.CurrentDatasetId,
                    expression = diff.Expression,
                    abs_tolerance = diff.AbsTolerance,
                    rel_tolerance = diff.RelTolerance,
                    passed = diff.Passed,
                    max_abs_error = FiniteOrNull(diff.MaxAbsError),
                    max_rel_error = FiniteOrNull(diff.MaxRelError),
                    rms_error = FiniteOrNull(diff.RmsError),
                    failing_point_count = diff.FailingPointCount,
                    axis = diff.Axis,
                    reference_values = diff.ReferenceValues,
                    current_values = diff.CurrentValues,
                    delta_values = diff.DeltaValues,
                    upper_mask = diff.UpperMask,
                    lower_mask = diff.LowerMask
                });
                return;
            }
            if (method == "POST" && path == "/api/waveform/import")
            {
                var req = await ReadJsonAsync<WaveformImportRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.Format))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing format or payload" });
                    return;
                }
                string fmt = req.Format.Trim().ToLowerInvariant();
                string name = string.IsNullOrWhiteSpace(req.Name) ? $"imported_{fmt}" : req.Name.Trim();
                WaveformDataset ds;
                if (fmt == "fst")
                {
                    if (string.IsNullOrWhiteSpace(req.Base64Bytes))
                    {
                        await WriteJsonAsync(ctx.Response, 400, new { error = "missing base64Bytes for FST import" });
                        return;
                    }
                    ds = WaveformExportAndWcp.ImportFstBytes(Convert.FromBase64String(req.Base64Bytes), name);
                }
                else if (fmt == "vcd")
                {
                    ds = WaveformSessionEngine.ImportVcd(req.Content ?? "", name);
                }
                else if (fmt == "csv")
                {
                    ds = WaveformSessionEngine.ImportCsv(req.Content ?? "", name, req.AxisUnit ?? "s");
                }
                else if (fmt == "raw")
                {
                    ds = WaveformSessionEngine.ImportSpiceRawAscii(req.Content ?? "", name);
                }
                else
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = $"unsupported import format '{fmt}' (expected fst, vcd, csv, or raw)" });
                    return;
                }
                _waveforms.Store(ds);
                var view = WaveformSessionEngine.SliceViewport(ds, maxBuckets: 2048);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    status = "Succeeded",
                    backend = $"import_{fmt}",
                    dataset_id = ds.DatasetId,
                    axis_name = view.AxisName,
                    axis_unit = view.AxisUnit,
                    is_complex = view.IsComplex,
                    sample_count = view.TotalSamples,
                    decimated = view.Decimated,
                    axis = view.Axis,
                    series = view.Series,
                    phase_deg = view.PhaseDeg,
                    complex_re = view.ComplexReal,
                    complex_im = view.ComplexImag,
                    bode_metrics = view.BodeMetrics
                });
                return;
            }
            if (method == "POST" && path == "/api/waveform/stream/start")
            {
                var req = await ReadJsonAsync<WaveformStreamStartRequest>(ctx.Request);
                string name = string.IsNullOrWhiteSpace(req?.Name) ? "live_scope" : req.Name.Trim();
                string[] signals = (req?.Signals is { Length: > 0 } s) ? s : ["v(in)", "v(out)"];
                string streamId = _streams.CreateStream(name, signals, req?.AxisName ?? "time", req?.AxisUnit ?? "s");

                // Optional built-in live chunked C++26 transient demo generator for the Live Scope UI button.
                if (string.Equals(req?.Demo, "rlc", StringComparison.OrdinalIgnoreCase))
                {
                    _ = Task.Run(async () =>
                    {
                        try
                        {
                            var ckt = new CircuitBuilder("live_rlc")
                                .AddVoltageSource("V1", "in", "0", SiUnits.Volts(5.0))
                                .AddResistor("R1", "in", "mid", 8.0)
                                .AddInductor("L1", "mid", "out", 1e-3)
                                .AddCapacitor("C1", "out", "0", 1e-6)
                                .Build();
                            var sim = await _backend.RunAsync(
                                new SimulationRequestIr(
                                    "live_rlc", ckt, AnalysisKind.Transient,
                                    new Dictionary<string, double> { ["step_s"] = 5e-6, ["stop_s"] = 2e-3, ["uic"] = 1.0, ["method"] = 2.0 }),
                                _cts.Token);
                            if (sim.RealData is not null)
                            {
                                var ax = SimdWaveformOps.AsReadOnlySpan(sim.RealData.AxisValues).ToArray();
                                var vin = sim.RealData.SignalValues.TryGetValue("v(in)", out var a1) ? SimdWaveformOps.AsReadOnlySpan(a1).ToArray() : new double[ax.Length];
                                var vout = sim.RealData.SignalValues.TryGetValue("v(out)", out var a2) ? SimdWaveformOps.AsReadOnlySpan(a2).ToArray() : new double[ax.Length];
                                const int chunkSize = 25;
                                for (int off = 0; off < ax.Length && !_cts.IsCancellationRequested; off += chunkSize)
                                {
                                    int len = Math.Min(chunkSize, ax.Length - off);
                                    bool done = off + len >= ax.Length;
                                    _streams.AppendChunk(
                                        streamId,
                                        ax.AsSpan(off, len),
                                        new Dictionary<string, double[]>
                                        {
                                            ["v(in)"] = vin[off..(off + len)],
                                            ["v(out)"] = vout[off..(off + len)]
                                        },
                                        markCompleted: done);
                                    if (!done) await Task.Delay(50, _cts.Token);
                                }
                                var mat = _streams.MaterializeDataset(streamId);
                                if (mat is not null) _waveforms.Store(mat);
                            }
                        }
                        catch (OperationCanceledException) { }
                        catch { _streams.CompleteStream(streamId); }
                    }, _cts.Token);
                }

                await WriteJsonAsync(ctx.Response, 200, new { stream_id = streamId, name, signals });
                return;
            }
            if (method == "POST" && path == "/api/waveform/stream/append")
            {
                var req = await ReadJsonAsync<WaveformStreamAppendRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.StreamId) || req.Axis is null || req.Series is null)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing streamId, axis, or series" });
                    return;
                }
                long seq = _streams.AppendChunk(req.StreamId, req.Axis, req.Series, req.Completed ?? false);
                if (req.Completed == true)
                {
                    var mat = _streams.MaterializeDataset(req.StreamId);
                    if (mat is not null) _waveforms.Store(mat);
                }
                await WriteJsonAsync(ctx.Response, 200, new { stream_id = req.StreamId, sequence = seq, completed = req.Completed ?? false });
                return;
            }
            if (method == "GET" && path == "/api/waveform/stream/snapshot")
            {
                string? sid = ctx.Request.QueryString["id"];
                if (string.IsNullOrWhiteSpace(sid))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing ?id= query parameter" });
                    return;
                }
                double? win = double.TryParse(ctx.Request.QueryString["window"], System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out double w) ? w : null;
                if (!_streams.TryGetSnapshot(sid, out var snap, win, maxBuckets: 1024))
                {
                    await WriteJsonAsync(ctx.Response, 404, new { error = $"stream '{sid}' not found" });
                    return;
                }
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    stream_id = snap.StreamId,
                    dataset_id = snap.StreamId,
                    name = snap.Name,
                    axis_name = snap.AxisName,
                    axis_unit = snap.AxisUnit,
                    sequence = snap.SequenceNumber,
                    total_samples = snap.TotalSamples,
                    completed = snap.Completed,
                    decimated = snap.Decimated,
                    axis = snap.Axis,
                    series = snap.Series
                });
                return;
            }
            if (method == "POST" && path == "/api/campaign/histogram")
            {
                var req = await ReadJsonAsync<CampaignHistogramRequest>(ctx.Request);
                double[] samples;
                string metricName = req?.MetricName ?? "v(out)";
                IReadOnlyList<TornadoSensitivityEntry>? tornado = null;
                if (req?.Samples is { Length: > 0 } provided)
                {
                    samples = provided;
                }
                else
                {
                    // Run N parallel Gaussian Monte Carlo resistor-tolerance trials via C++26 NativeCppBackend.
                    int trials = Math.Clamp(req?.Trials ?? 32, 4, 256);
                    double vdd = req?.Vdd ?? 10.0;
                    double r1Nom = req?.R1 ?? 1000.0;
                    double r2Nom = req?.R2 ?? 1000.0;
                    double sigma = Math.Clamp(req?.RelSigma ?? 0.05, 1e-4, 0.4);
                    var rng = new Random(req?.Seed ?? 42);
                    var pairs = new (double R1, double R2)[trials];
                    for (int i = 0; i < trials; ++i)
                    {
                        double z1 = Math.Sqrt(-2.0 * Math.Log(Math.Max(1e-12, rng.NextDouble()))) * Math.Cos(2.0 * Math.PI * rng.NextDouble());
                        double z2 = Math.Sqrt(-2.0 * Math.Log(Math.Max(1e-12, rng.NextDouble()))) * Math.Cos(2.0 * Math.PI * rng.NextDouble());
                        pairs[i] = (Math.Max(1.0, r1Nom * (1.0 + sigma * z1)), Math.Max(1.0, r2Nom * (1.0 + sigma * z2)));
                    }
                    var results = await CampaignRunner.RunParallelMapAsync(
                        pairs,
                        (p, idx) => new SimulationRequestIr(
                            $"mc_{idx}",
                            new CircuitBuilder($"mc_{idx}")
                                .AddVoltageSource("V1", "in", "0", SiUnits.Volts(vdd))
                                .AddResistor("R1", "in", "out", p.R1)
                                .AddResistor("R2", "out", "0", p.R2)
                                .Build(),
                            AnalysisKind.OperatingPoint),
                        _backend,
                        maxDegreeOfParallelism: 4,
                        cancellationToken: ct);
                    var validR1 = new List<double>(trials);
                    var validR2 = new List<double>(trials);
                    var validY = new List<double>(trials);
                    for (int i = 0; i < results.Count; ++i)
                    {
                        if (results[i].RealData?.SignalValues.TryGetValue("v(out)", out var v) == true && double.IsFinite(v[0]))
                        {
                            validR1.Add(pairs[i].R1);
                            validR2.Add(pairs[i].R2);
                            validY.Add(v[0]);
                        }
                    }
                    samples = validY.ToArray();
                    if (samples.Length >= 3)
                    {
                        tornado = EngineeringAnalytics.ComputeSensitivityTornado(
                            new Dictionary<string, double[]>
                            {
                                ["R1 (Ohms)"] = validR1.ToArray(),
                                ["R2 (Ohms)"] = validR2.ToArray()
                            },
                            samples);
                    }
                }

                var dist = WaveformSessionEngine.ComputeDistributionHistogram(
                    samples, metricName, req?.Bins ?? 14, req?.LowerSpecLimit, req?.UpperSpecLimit);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    metric_name = dist.MetricName,
                    sample_count = dist.SampleCount,
                    min = dist.Min,
                    max = dist.Max,
                    mean = dist.Mean,
                    stddev = dist.StdDev,
                    median = dist.Median,
                    p5 = dist.P5,
                    p95 = dist.P95,
                    lower_spec_limit = FiniteOrNull(dist.LowerSpecLimit),
                    upper_spec_limit = FiniteOrNull(dist.UpperSpecLimit),
                    yield_percent = FiniteOrNull(dist.YieldPercent),
                    cp = FiniteOrNull(dist.Cp),
                    cpk = FiniteOrNull(dist.Cpk),
                    bin_edges = dist.BinEdges,
                    bin_counts = dist.BinCounts,
                    tornado = tornado?.Select(t => new
                    {
                        parameter = t.ParameterName,
                        correlation = t.PearsonCorrelation,
                        variance_share_pct = t.VarianceSharePercent,
                        metric_low = t.MetricAtLowParam,
                        metric_high = t.MetricAtHighParam
                    }).ToArray()
                });
                return;
            }

            if (method == "POST" && path == "/api/campaign/run")
            {
                var req = await ReadJsonAsync<CampaignRequest>(ctx.Request);
                var vdd = req?.Vdd ?? 10.0;
                var r1 = req?.R1 ?? 1000.0;
                var r2Vals = (req?.R2Values is { Length: > 0 } arr) ? arr : [1000.0, 2000.0, 4000.0, 9000.0];
                string mode = (req?.Analysis ?? "op").Trim().ToLowerInvariant();
                if (mode == "tran")
                {
                    double capF = req?.CapFarads ?? 1e-6;
                    double stopS = req?.StopS ?? 5e-3;
                    double stepS = req?.StepS ?? 2e-5;
                    var numOpts = new Dictionary<string, double>
                    {
                        ["step_s"] = stepS,
                        ["stop_s"] = stopS,
                        ["uic"] = 1.0,
                        ["method"] = 2.0
                    };
                    var results = await CampaignRunner.RunParallelMapAsync(
                        r2Vals,
                        (r2, idx) => new SimulationRequestIr(
                            $"corner_{idx}",
                            new CircuitBuilder($"c_{idx}")
                                .AddVoltageSource("V1", "in", "0", SiUnits.Volts(vdd))
                                .AddResistor("R1", "in", "out", r1)
                                .AddResistor("R2", "out", "0", r2)
                                .AddCapacitor("C1", "out", "0", capF)
                                .Build(),
                            AnalysisKind.Transient,
                            numOpts),
                        _backend,
                        maxDegreeOfParallelism: 4,
                        cancellationToken: ct);
                    var stored = results.Select(r => _waveforms.Store(r)).ToArray();
                    var env = WaveformSessionEngine.ComputeFamilyEnvelope(stored, "v(out)", gridPoints: 256);
                    var cornerSeries = new Dictionary<string, double[]>();
                    for (int i = 0; i < stored.Length; ++i)
                    {
                        var sl = WaveformSessionEngine.SliceViewport(stored[i], maxBuckets: 256, signals: ["v(out)"]);
                        if (sl.Series.TryGetValue("v(out)", out var vals))
                            cornerSeries[$"R2={r2Vals[i]:G4}Ω"] = vals;
                    }
                    var runs = results.Select((r, i) => new
                    {
                        case_id = r.CaseId,
                        dataset_id = stored[i].DatasetId,
                        r2_ohms = r2Vals[i],
                        status = r.Status.ToString(),
                        v_out = stored[i].TryGetSeries("v(out)", out var arrOut) && arrOut.Length > 0 ? arrOut[^1] : double.NaN
                    }).ToArray();
                    await WriteJsonAsync(ctx.Response, 200, new
                    {
                        analysis = "tran",
                        dataset_ids = stored.Select(d => d.DatasetId).ToArray(),
                        runs,
                        corner_axis = stored[0].Axis.Length > 256 ? WaveformSessionEngine.SliceViewport(stored[0], maxBuckets: 256, signals: ["v(out)"]).Axis : stored[0].Axis,
                        corner_series = cornerSeries,
                        envelope = new
                        {
                            expression = env.Expression,
                            axis_name = env.AxisName,
                            axis_unit = env.AxisUnit,
                            run_count = env.RunCount,
                            axis = env.Axis,
                            min = env.Min,
                            max = env.Max,
                            mean = env.Mean,
                            stddev = env.StdDev,
                            plus3_sigma = env.Plus3Sigma,
                            minus3_sigma = env.Minus3Sigma
                        }
                    });
                    return;
                }

                var opResults = await CampaignRunner.RunParallelMapAsync(
                    r2Vals,
                    (r2, idx) => new SimulationRequestIr(
                        $"corner_{idx}",
                        new CircuitBuilder($"c_{idx}")
                            .AddVoltageSource("V1", "in", "0", SiUnits.Volts(vdd))
                            .AddResistor("R1", "in", "out", r1)
                            .AddResistor("R2", "out", "0", r2)
                            .Build(),
                        AnalysisKind.OperatingPoint),
                    _backend,
                    maxDegreeOfParallelism: 4,
                    cancellationToken: ct);
                var opRuns = opResults.Select((r, i) => new
                {
                    case_id = r.CaseId,
                    r2_ohms = r2Vals[i],
                    status = r.Status.ToString(),
                    v_out = r.RealData?.SignalValues.TryGetValue("v(out)", out var v) == true ? v[0] : double.NaN
                }).ToArray();
                await WriteJsonAsync(ctx.Response, 200, new { runs = opRuns });
                return;
            }

            if (method == "POST" && path == "/api/schematic/auto-timestep")
            {
                var req = await ReadJsonAsync<AutoTimestepRequest>(ctx.Request);
                string netlist = !string.IsNullOrWhiteSpace(req?.Netlist)
                    ? req.Netlist
                    : (req?.Document is not null
                        ? SchematicCompiler.ExportSpiceNetlist(req.Document, AnalysisKind.Transient, library: _library)
                        : throw new ArgumentException("missing netlist or document"));
                var advice = _backend.RecommendAutoTimestep(netlist);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    step_s = advice.StepS,
                    stop_s = advice.StopS,
                    fastest_feature_s = advice.FastestFeatureS,
                    symmetric_oscillator_hint = advice.SymmetricOscillatorHint,
                    reason = advice.Reason
                });
                return;
            }

            if (method == "POST" && path == "/api/schematic/import-external")
            {
                var req = await ReadJsonAsync<ExternalImportRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.Content))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing content" });
                    return;
                }
                var imported = ExternalSchematicImporters.ImportAuto(req.FileName ?? "import.asc", req.Content);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    source_format = imported.SourceFormat,
                    document = imported.Document,
                    mapped_component_count = imported.MappedComponentCount,
                    net_count = imported.NetCount,
                    directive_count = imported.DirectiveCount,
                    unmapped_symbols = imported.UnmappedSymbols,
                    warnings = imported.Warnings,
                    svg = SchematicCompiler.ExportSvg(imported.Document, library: _library)
                });
                return;
            }

            if (method == "POST" && path == "/api/schematic/power-soa")
            {
                var req = await ReadJsonAsync<PowerSoaRequest>(ctx.Request);
                string netlist = !string.IsNullOrWhiteSpace(req?.Netlist)
                    ? req.Netlist
                    : (req?.Document is not null
                        ? SchematicCompiler.ExportSpiceNetlist(req.Document, AnalysisKind.OperatingPoint, library: _library)
                        : throw new ArgumentException("missing netlist or document"));
                using var session = _backend.CreateLiveSession(netlist);
                var report = ParsePowerAndSoa(session.GetPowerLedgerJson(), req?.Document);
                await WriteJsonAsync(ctx.Response, 200, report);
                return;
            }

            if (method == "POST" && path == "/api/live/start")
            {
                var req = await ReadJsonAsync<LiveStartRequest>(ctx.Request);
                string netlist = !string.IsNullOrWhiteSpace(req?.Netlist)
                    ? req.Netlist
                    : (req?.Document is not null
                        ? SchematicCompiler.ExportSpiceNetlist(req.Document, AnalysisKind.Transient, library: _library)
                        : throw new ArgumentException("missing netlist or document"));
                string sid = $"live_{Guid.NewGuid():N}"[..16];
                var live = _backend.CreateLiveSession(netlist, method: req?.Method ?? 1, startup: req?.Startup ?? 0);
                _liveSessions[sid] = live;
                _liveNetlists[sid] = netlist;
                _liveSnapshots[sid] = new ConcurrentDictionary<string, LiveSnapshotRecord>(StringComparer.Ordinal);
                var powerSoa = ParsePowerAndSoa(live.GetPowerLedgerJson(), req?.Document);
                var telemetry = ComputeLivePhysicsTelemetry(req?.Document, powerSoa);
                var auto = _backend.RecommendAutoTimestep(netlist);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    session_id = sid,
                    recommended_step_s = auto.StepS,
                    recommended_stop_s = auto.StopS,
                    reason = auto.Reason,
                    power_soa = powerSoa,
                    live_telemetry = telemetry
                });
                return;
            }

            if (method == "POST" && path == "/api/live/step")
            {
                var req = await ReadJsonAsync<LiveStepRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.SessionId) || !_liveSessions.TryGetValue(req.SessionId, out var live))
                {
                    await WriteJsonAsync(ctx.Response, 404, new { error = "live session not found" });
                    return;
                }
                double dt = req.DtS is > 0 ? req.DtS.Value : 1e-5;
                int steps = Math.Clamp(req.Steps ?? 16, 1, 2000);
                var manifest = live.Step(dt, steps, req.SessionId);
                var ds = _waveforms.Store(manifest);
                var powerSoa = ParsePowerAndSoa(live.GetPowerLedgerJson(), req.Document);
                var telemetry = ComputeLivePhysicsTelemetry(req.Document, powerSoa);
                var latest = new Dictionary<string, double>(StringComparer.OrdinalIgnoreCase);
                foreach (var kv in ds.Series)
                {
                    if (kv.Value.Length > 0) latest[kv.Key.ToLowerInvariant()] = kv.Value[^1];
                }
                var netCurrents = ComputeNetCurrents(req.Document, powerSoa, null, null);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    session_id = req.SessionId,
                    dataset_id = ds.DatasetId,
                    axis = ds.Axis,
                    series = ds.Series,
                    latest_signals = latest,
                    net_currents = netCurrents,
                    current_time_s = ds.Axis.Length > 0 ? ds.Axis[^1] : 0.0,
                    power_soa = powerSoa,
                    live_telemetry = telemetry
                });
                return;
            }

            if (method == "POST" && path == "/api/live/edit")
            {
                var req = await ReadJsonAsync<LiveEditRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.SessionId) || !_liveSessions.TryGetValue(req.SessionId, out var live))
                {
                    await WriteJsonAsync(ctx.Response, 404, new { error = "live session not found" });
                    return;
                }
                string netlist = !string.IsNullOrWhiteSpace(req.Netlist)
                    ? req.Netlist
                    : (req.Document is not null
                        ? SchematicCompiler.ExportSpiceNetlist(req.Document, AnalysisKind.Transient, library: _library)
                        : throw new ArgumentException("missing netlist or document"));
                var swap = live.UpdateNetlist(netlist);
                _liveNetlists[req.SessionId] = netlist;
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    session_id = req.SessionId,
                    preserved_nodes = swap.PreservedNodes,
                    preserved_branches = swap.PreservedBranches
                });
                return;
            }

            if (method == "POST" && path == "/api/live/checkpoint/save")
            {
                var req = await ReadJsonAsync<LiveCheckpointSaveRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.SessionId) || !_liveSessions.TryGetValue(req.SessionId, out var live))
                {
                    await WriteJsonAsync(ctx.Response, 404, new { error = "live session not found" });
                    return;
                }
                string ckptJson = live.SaveCheckpointJson();
                var (tPrev, _) = ParseCheckpointSummary(ckptJson);
                string snapId = $"snap_{Guid.NewGuid():N}"[..12];
                string label = string.IsNullOrWhiteSpace(req.Label) ? $"t={tPrev:G4}s" : req.Label.Trim();
                string netlist = _liveNetlists.GetValueOrDefault(req.SessionId, "");
                var bag = _liveSnapshots.GetOrAdd(req.SessionId, _ => new ConcurrentDictionary<string, LiveSnapshotRecord>(StringComparer.Ordinal));
                bag[snapId] = new LiveSnapshotRecord(snapId, label, tPrev, ckptJson, netlist, req.Document);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    snapshot_id = snapId,
                    session_id = req.SessionId,
                    label,
                    time_s = tPrev,
                    bytes = ckptJson.Length,
                    checkpoint_json = ckptJson
                });
                return;
            }

            if (method == "POST" && path == "/api/live/checkpoint/load")
            {
                var req = await ReadJsonAsync<LiveCheckpointLoadRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.SessionId) || !_liveSessions.TryGetValue(req.SessionId, out var live))
                {
                    await WriteJsonAsync(ctx.Response, 404, new { error = "live session not found" });
                    return;
                }
                LiveSnapshotRecord? snap = null;
                string? ckptJson = req.CheckpointJson;
                if (!string.IsNullOrWhiteSpace(req.SnapshotId) &&
                    _liveSnapshots.TryGetValue(req.SessionId, out var bag) &&
                    bag.TryGetValue(req.SnapshotId, out var foundSnap))
                {
                    snap = foundSnap;
                    ckptJson ??= foundSnap.CheckpointJson;
                }
                if (string.IsNullOrWhiteSpace(ckptJson))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing snapshotId or checkpointJson" });
                    return;
                }
                try
                {
                    if (req.RestoreDocument == true && snap is not null && !string.IsNullOrWhiteSpace(snap.Netlist))
                    {
                        live.UpdateNetlist(snap.Netlist);
                        _liveNetlists[req.SessionId] = snap.Netlist;
                    }
                    live.LoadCheckpointJson(ckptJson);
                }
                catch (Exception ex)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = ex.Message });
                    return;
                }
                var (restoredTimeS, latestSignals) = ParseCheckpointSummary(ckptJson);
                var effectiveDoc = (req.RestoreDocument == true && snap?.Document is not null) ? snap.Document : req.Document;
                var powerSoa = ParsePowerAndSoa(live.GetPowerLedgerJson(), effectiveDoc);
                var netCurrents = ComputeNetCurrents(effectiveDoc, powerSoa, null, null);
                var telemetry = ComputeLivePhysicsTelemetry(effectiveDoc, powerSoa);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    session_id = req.SessionId,
                    snapshot_id = snap?.SnapshotId ?? req.SnapshotId,
                    restored_time_s = restoredTimeS,
                    latest_signals = latestSignals,
                    net_currents = netCurrents,
                    power_soa = powerSoa,
                    live_telemetry = telemetry,
                    restored_document = (req.RestoreDocument == true) ? snap?.Document : null
                });
                return;
            }

            if (method == "POST" && path == "/api/live/reset")
            {
                var req = await ReadJsonAsync<LiveResetRequest>(ctx.Request);
                if (req is null || string.IsNullOrWhiteSpace(req.SessionId) || !_liveSessions.TryGetValue(req.SessionId, out var live))
                {
                    await WriteJsonAsync(ctx.Response, 404, new { error = "live session not found" });
                    return;
                }
                live.Reset();
                var powerSoa = ParsePowerAndSoa(live.GetPowerLedgerJson(), req.Document);
                var netCurrents = ComputeNetCurrents(req.Document, powerSoa, null, null);
                var telemetry = ComputeLivePhysicsTelemetry(req.Document, powerSoa);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    session_id = req.SessionId,
                    current_time_s = 0.0,
                    power_soa = powerSoa,
                    net_currents = netCurrents,
                    live_telemetry = telemetry
                });
                return;
            }

            if (method == "POST" && path == "/api/schematic/auto-layout")
            {
                var req = await ReadJsonAsync<SchematicAutoLayoutRequest>(ctx.Request);
                SchematicDocument doc;
                if (!string.IsNullOrWhiteSpace(req?.Netlist))
                {
                    doc = SchematicExporter.ImportFromSpiceNetlist(req.Netlist, req.Name ?? "imported_circuit", autoLayout: true);
                }
                else if (req?.Document is not null)
                {
                    doc = SchematicLayoutEngine.AutoLayoutSheet(req.Document);
                }
                else
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing document or netlist" });
                    return;
                }
                var svg = SchematicCompiler.ExportSvg(
                    doc,
                    library: _library,
                    lightTheme: req?.LightTheme ?? false,
                    gridStyle: req?.GridStyle);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    document = doc,
                    svg,
                    component_count = doc.RootSheet.Components.Count,
                    net_count = doc.RootSheet.Nets.Count
                });
                return;
            }

            if (method == "POST" && path == "/api/live/stop")
            {
                var req = await ReadJsonAsync<LiveStopRequest>(ctx.Request);
                bool removed = false;
                if (!string.IsNullOrWhiteSpace(req?.SessionId) && _liveSessions.TryRemove(req.SessionId, out var live))
                {
                    _liveNetlists.TryRemove(req.SessionId, out _);
                    _liveSnapshots.TryRemove(req.SessionId, out _);
                    live.Dispose();
                    removed = true;
                }
                await WriteJsonAsync(ctx.Response, 200, new { stopped = removed });
                return;
            }

            if (method == "POST" && path == "/api/live/spectrum")
            {
                var req = await ReadJsonAsync<LiveSpectrumRequest>(ctx.Request);
                if (req?.Axis is null || req.Values is null || req.Axis.Length < 8 || req.Values.Length != req.Axis.Length)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "spectrum requires axis and values arrays of equal length >= 8" });
                    return;
                }
                int nRaw = req.Values.Length;
                int n = 1;
                while ((n << 1) <= nRaw && n < 1024) n <<= 1;
                int offset = nRaw - n;
                double tSpan = req.Axis[nRaw - 1] - req.Axis[offset];
                if (!double.IsFinite(tSpan) || tSpan <= 0.0)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "non-monotonic or zero time span" });
                    return;
                }
                double fs = (n - 1) / tSpan;
                // Remove DC mean and apply Hann window (coherent gain = 0.5)
                double mean = 0.0;
                for (int i = 0; i < n; i++) mean += req.Values[offset + i];
                mean /= n;

                double[] windowed = new double[n];
                for (int i = 0; i < n; i++)
                {
                    double w = 0.5 * (1.0 - Math.Cos(2.0 * Math.PI * i / (n - 1)));
                    windowed[i] = (req.Values[offset + i] - mean) * w;
                }

                int half = n / 2;
                double[] freqs = new double[half];
                double[] magLin = new double[half];
                double[] magDb = new double[half];
                int fundBin = 1;
                double fundMag = 0.0;
                double scale = 4.0 / n; // 2/N single-sided * 2 (Hann coherent gain)

                for (int k = 0; k < half; k++)
                {
                    double re = 0.0, im = 0.0;
                    double angStep = -2.0 * Math.PI * k / n;
                    for (int i = 0; i < n; i++)
                    {
                        double ang = angStep * i;
                        re += windowed[i] * Math.Cos(ang);
                        im += windowed[i] * Math.Sin(ang);
                    }
                    double m = Math.Sqrt(re * re + im * im) * (k == 0 ? (2.0 / n) : scale);
                    freqs[k] = k * fs / n;
                    magLin[k] = m;
                    magDb[k] = 20.0 * Math.Log10(Math.Max(m, 1e-12));
                    if (k >= 1 && m > fundMag)
                    {
                        fundMag = m;
                        fundBin = k;
                    }
                }

                // Compute THD% across harmonics 2..8 around fundamental bin
                var harmonics = new List<object>();
                double harmSqSum = 0.0;
                for (int h = 1; h <= 8; h++)
                {
                    int target = fundBin * h;
                    if (target >= half) break;
                    int lo = Math.Max(1, target - 1);
                    int hi = Math.Min(half - 1, target + 1);
                    double peak = 0.0;
                    int bestBin = target;
                    for (int b = lo; b <= hi; b++)
                    {
                        if (magLin[b] > peak) { peak = magLin[b]; bestBin = b; }
                    }
                    if (h >= 2) harmSqSum += peak * peak;
                    harmonics.Add(new
                    {
                        order = h,
                        freq_hz = freqs[bestBin],
                        mag_v = peak,
                        mag_db = 20.0 * Math.Log10(Math.Max(peak, 1e-12))
                    });
                }
                double thdPct = fundMag > 1e-9 ? (Math.Sqrt(harmSqSum) / fundMag) * 100.0 : 0.0;

                await WriteJsonAsync(ctx.Response, 200, new
                {
                    sample_count = n,
                    sample_rate_hz = fs,
                    dc_offset_v = mean,
                    fundamental_hz = freqs[fundBin],
                    fundamental_v = fundMag,
                    fundamental_db = magDb[fundBin],
                    thd_pct = Math.Round(thdPct, 3),
                    freqs_hz = freqs,
                    mag_db = magDb,
                    harmonics
                });
                return;
            }

            if (method == "POST" && path == "/api/report/html")
            {
                var req = await ReadJsonAsync<HtmlReportRequest>(ctx.Request);
                string name = req?.CircuitName ?? req?.Document?.Name ?? "Spice V2 Circuit";
                string? netlist = !string.IsNullOrWhiteSpace(req?.Netlist)
                    ? req.Netlist
                    : (req?.Document is not null
                        ? SchematicCompiler.ExportSpiceNetlist(req.Document, AnalysisKind.OperatingPoint, library: _library)
                        : null);

                Dictionary<string, double>? opMap = req?.OperatingPointVoltages;
                PowerAndSoaReport? powerSoa = null;
                var notes = new List<string>();
                if (req?.Notes is not null) notes.AddRange(req.Notes);

                if (!string.IsNullOrWhiteSpace(netlist))
                {
                    if (opMap is null)
                    {
                        var opRes = await _backend.RunSpiceDeckAsync("report_op", netlist, AnalysisKind.OperatingPoint, cancellationToken: ct);
                        opMap = new Dictionary<string, double>(StringComparer.OrdinalIgnoreCase);
                        if (opRes.RealData is not null)
                        {
                            foreach (var kv in opRes.RealData.SignalValues)
                            {
                                if (kv.Value.Count > 0) opMap[kv.Key] = kv.Value[0];
                            }
                        }
                    }
                    using var live = _backend.CreateLiveSession(netlist);
                    powerSoa = ParsePowerAndSoa(live.GetPowerLedgerJson(), req?.Document);
                    var auto = _backend.RecommendAutoTimestep(netlist);
                    notes.Add(auto.Reason);
                }

                FftSpectrumResult? fft = null;
                if (!string.IsNullOrWhiteSpace(req?.DatasetId) && _waveforms.TryGet(req.DatasetId, out var ds) &&
                    !string.IsNullOrWhiteSpace(req.FftSignal))
                {
                    fft = WaveformSessionEngine.ComputeFftSpectrum(ds, req.FftSignal, req.FftWindow ?? "hann");
                }

                string html = EngineeringAnalytics.GenerateEngineeringReportHtml(new EngineeringReportRequest(
                    CircuitName: name,
                    Summary: req?.Summary,
                    OperatingPointVoltages: opMap,
                    PowerAndSoa: powerSoa,
                    Measurements: req?.Measurements,
                    Fft: fft,
                    Tornado: req?.Tornado,
                    MonteCarloYieldPct: req?.MonteCarloYieldPct,
                    MonteCarloCp: req?.MonteCarloCp,
                    MonteCarloCpk: req?.MonteCarloCpk,
                    Notes: notes));

                await WriteJsonAsync(ctx.Response, 200, new
                {
                    circuit_name = name,
                    bytes = html.Length,
                    html
                });
                return;
            }

            if (method == "GET" && path == "/api/examples")
            {
                string? cat = ctx.Request.QueryString["category"];
                string? q = ctx.Request.QueryString["q"];
                var items = CuratedExampleCatalog.Query(cat, q);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    total = items.Count,
                    catalog_total = CuratedExampleCatalog.All.Count,
                    categories = CuratedExampleCatalog.Categories,
                    category_counts = CuratedExampleCatalog.CategoryCounts,
                    examples = items.Select(e => new
                    {
                        id = e.Id,
                        category = e.Category,
                        family = string.IsNullOrWhiteSpace(e.Family) ? e.Category : e.Family,
                        name = e.Name,
                        description = e.Description,
                        notes = e.Notes,
                        analysis = e.Analysis.ToString().ToLowerInvariant(),
                        netlist = e.Netlist,
                        step_s = e.StepS,
                        stop_s = e.StopS,
                        primary_signal = e.PrimarySignal
                    }).ToArray()
                });
                return;
            }

            if (method == "POST" && path == "/api/library/part-wizard")
            {
                var req = await ReadJsonAsync<PartWizardHttpRequest>(ctx.Request);
                var result = PartWizard.Synthesize(new PartWizardRequest(
                    req?.DeviceFamily ?? "diode",
                    req?.ModelName ?? "WIZ_PART",
                    req?.DatasheetParams ?? new Dictionary<string, double>()));
                await WriteJsonAsync(ctx.Response, 200, result);
                return;
            }

            if (method == "POST" && path == "/api/library/model-compare")
            {
                var req = await ReadJsonAsync<ModelCompareHttpRequest>(ctx.Request);
                var models = (req?.Models ?? []).Select(m => (m.ModelName ?? "M", m.SpiceCard ?? "")).ToList();
                var result = await ModelCompareEngine.CompareAsync(_backend, req?.DeviceFamily ?? "diode", models, ct);
                await WriteJsonAsync(ctx.Response, 200, result);
                return;
            }

            if (method == "POST" && path == "/api/schematic/simulate-mcu")
            {
                var req = await ReadJsonAsync<McuBuckHttpRequest>(ctx.Request);
                var cfg = new LiveMcuBuckConfig(
                    VinVolts: req?.VinVolts ?? 12.0,
                    TargetVoutVolts: req?.TargetVoutVolts ?? 5.0,
                    InductanceH: req?.InductanceH ?? 100e-6,
                    CapacitanceF: req?.CapacitanceF ?? 47e-6,
                    LoadResistanceOhms: req?.LoadResistanceOhms ?? 10.0,
                    SampleRateHz: req?.SampleRateHz ?? 20_000.0,
                    Kp: req?.Kp ?? 0.06,
                    Ki: req?.Ki ?? 160.0,
                    Kd: req?.Kd ?? 2.0e-5,
                    DurationS: req?.DurationS ?? 8.0e-3,
                    LoadStepTimeS: req?.LoadStepTimeS,
                    LoadStepResistanceOhms: req?.LoadStepResistanceOhms);
                var mcu = LiveMcuCosimEngine.RunDigitalBuck(_backend, cfg);
                var manifest = new ResultManifestIr(
                    "mcu_buck", _backend.BackendId, RunTerminalStatus.Succeeded, Complete: true,
                    Signals:
                    [
                        new SignalDescriptor("V(out)", "voltage", "V", false),
                        new SignalDescriptor("I(L1)", "current", "A", false),
                        new SignalDescriptor("MCU_Duty(%)", "duty", "%", false)
                    ],
                    RealData: new RealSeriesIr("time", "s", mcu.TimeS,
                        new Dictionary<string, IReadOnlyList<double>>(StringComparer.OrdinalIgnoreCase)
                        {
                            ["V(out)"] = mcu.VoutVolts,
                            ["I(L1)"] = mcu.InductorCurrentA,
                            ["MCU_Duty(%)"] = mcu.DutyPercent
                        }));
                var ds = _waveforms.Store(manifest);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    dataset_id = ds.DatasetId,
                    time_s = mcu.TimeS,
                    vout_v = mcu.VoutVolts,
                    il_a = mcu.InductorCurrentA,
                    duty_pct = mcu.DutyPercent,
                    final_vout_v = mcu.FinalVoutVolts,
                    final_duty_pct = mcu.FinalDutyPercent,
                    steady_state_error_mv = mcu.SteadyStateErrorMv,
                    overshoot_pct = mcu.OvershootPercent,
                    settling_time_ms = mcu.SettlingTimeMs,
                    summary = mcu.ControllerSummary
                });
                return;
            }

            if (method == "POST" && path == "/api/schematic/tolerance-band")
            {
                var req = await ReadJsonAsync<ToleranceBandHttpRequest>(ctx.Request);
                if (req?.Document is null)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "missing document" });
                    return;
                }
                double tol = Math.Clamp(req.ToleranceFraction ?? 0.05, 0.001, 0.30);
                int corners = Math.Clamp(req.Corners ?? 9, 3, 25);
                var rng = new Random(req.Seed ?? 2026);
                string baseNet = SchematicCompiler.ExportSpiceNetlist(req.Document, AnalysisKind.Transient, library: _library);
                var auto = _backend.RecommendAutoTimestep(baseNet);
                double stepS = req.StepS is > 0 ? req.StepS.Value : auto.StepS;
                double stopS = req.StopS is > 0 ? req.StopS.Value : auto.StopS;

                var cornerDocs = new SchematicDocument[corners];
                cornerDocs[0] = req.Document; // nominal corner
                for (int c = 1; c < corners; ++c)
                {
                    var mutated = req.Document.RootSheet.Components.Select(comp =>
                    {
                        if (comp.DeviceKindId is not ("spice.resistor" or "spice.capacitor" or "spice.inductor"))
                            return comp;
                        var prms = new Dictionary<string, double>(comp.Parameters, StringComparer.OrdinalIgnoreCase);
                        foreach (var k in prms.Keys.ToArray())
                        {
                            if (k is "ohms" or "farads" or "henries")
                            {
                                double factor = (c == 1) ? (1.0 - tol) : (c == 2 ? (1.0 + tol) : (1.0 + tol * (2.0 * rng.NextDouble() - 1.0)));
                                prms[k] = Math.Max(1e-15, prms[k] * factor);
                            }
                        }
                        return comp with { Parameters = prms };
                    }).ToList();
                    cornerDocs[c] = req.Document with { RootSheet = req.Document.RootSheet with { Components = mutated } };
                }

                var numOpts = new Dictionary<string, double> { ["step_s"] = stepS, ["stop_s"] = stopS, ["method"] = 2.0 };
                var runs = new List<WaveformDataset>(corners);
                foreach (var (cdoc, idx) in cornerDocs.Select((d, i) => (d, i)))
                {
                    string net = SchematicCompiler.ExportSpiceNetlist(cdoc, AnalysisKind.Transient, library: _library);
                    var r = await _backend.RunSpiceDeckAsync($"tol_{idx}", net, AnalysisKind.Transient,
                        new SpiceDeckExecutionOptions(NumericOptions: numOpts), ct);
                    runs.Add(_waveforms.Store(r));
                }

                string sig = !string.IsNullOrWhiteSpace(req.Signal)
                    ? req.Signal
                    : (runs[0].Series.Keys.FirstOrDefault(k => k.StartsWith("V(", StringComparison.OrdinalIgnoreCase)) ?? runs[0].Series.Keys.First());
                var env = WaveformSessionEngine.ComputeFamilyEnvelope(runs, sig, gridPoints: 200);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    signal = env.Expression,
                    tolerance_pct = tol * 100.0,
                    run_count = env.RunCount,
                    axis = env.Axis,
                    min = env.Min,
                    max = env.Max,
                    mean = env.Mean,
                    plus3_sigma = env.Plus3Sigma,
                    minus3_sigma = env.Minus3Sigma
                });
                return;
            }

            if (method == "POST" && path == "/api/schematic/param-sweep")
            {
                var req = await ReadJsonAsync<SchematicParamSweepRequest>(ctx.Request);
                if (req?.Document is null || string.IsNullOrWhiteSpace(req.InstanceId) || string.IsNullOrWhiteSpace(req.Parameter))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "param-sweep requires document, instanceId, and parameter" });
                    return;
                }
                double start = req.Start ?? 0.0;
                double stop = req.Stop ?? 0.0;
                bool logScale = req.LogScale ?? false;
                if (!double.IsFinite(start) || !double.IsFinite(stop))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "param-sweep start and stop must be finite" });
                    return;
                }
                if (logScale && (start <= 0.0 || stop <= 0.0))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "log-scale param-sweep requires start > 0 and stop > 0" });
                    return;
                }
                var targetComp = req.Document.RootSheet.Components.FirstOrDefault(
                    c => string.Equals(c.InstanceId, req.InstanceId, StringComparison.OrdinalIgnoreCase));
                if (targetComp is null)
                {
                    await WriteJsonAsync(ctx.Response, 404, new { error = $"component '{req.InstanceId}' not found on root sheet" });
                    return;
                }

                int steps = Math.Clamp(req.Steps ?? 5, 2, 9);
                string mode = string.Equals(req.AnalysisMode, "ac", StringComparison.OrdinalIgnoreCase) ? "ac" : "tran";
                var analysis = mode == "ac" ? AnalysisKind.Ac : AnalysisKind.Transient;

                var stepValues = new double[steps];
                for (int i = 0; i < steps; i++)
                {
                    double frac = i / (double)(steps - 1);
                    stepValues[i] = logScale
                        ? start * Math.Pow(stop / start, frac)
                        : start + frac * (stop - start);
                }

                string baseNet = SchematicCompiler.ExportSpiceNetlist(req.Document, analysis, library: _library);
                Dictionary<string, double> numOpts;
                if (mode == "ac")
                {
                    numOpts = new Dictionary<string, double> { ["f_start_hz"] = 10.0, ["f_stop_hz"] = 1e6, ["points_per_decade"] = 20.0 };
                }
                else
                {
                    var auto = _backend.RecommendAutoTimestep(baseNet);
                    numOpts = new Dictionary<string, double> { ["step_s"] = auto.StepS, ["stop_s"] = auto.StopS, ["method"] = 2.0 };
                }

                var rawRuns = new List<(double StepValue, WaveformDataset Data)>(steps);
                for (int i = 0; i < steps; i++)
                {
                    double sv = stepValues[i];
                    var mutated = req.Document.RootSheet.Components.Select(comp =>
                    {
                        if (!string.Equals(comp.InstanceId, req.InstanceId, StringComparison.OrdinalIgnoreCase))
                            return comp;
                        var prms = new Dictionary<string, double>(comp.Parameters, StringComparer.OrdinalIgnoreCase)
                        {
                            [req.Parameter] = sv
                        };
                        return comp with { Parameters = prms };
                    }).ToList();
                    var sdoc = req.Document with { RootSheet = req.Document.RootSheet with { Components = mutated } };
                    string net = SchematicCompiler.ExportSpiceNetlist(sdoc, analysis, library: _library);
                    var r = await _backend.RunSpiceDeckAsync($"pswp_{i}", net, analysis,
                        new SpiceDeckExecutionOptions(NumericOptions: numOpts), ct);
                    rawRuns.Add((sv, _waveforms.Store(r)));
                }

                var refData = rawRuns[0].Data;
                string sig = !string.IsNullOrWhiteSpace(req.Signal)
                    ? req.Signal
                    : (refData.Series.Keys.FirstOrDefault(k => string.Equals(k, "v(out)", StringComparison.OrdinalIgnoreCase))
                       ?? refData.Series.Keys.FirstOrDefault(k => k.StartsWith("v(", StringComparison.OrdinalIgnoreCase))
                       ?? refData.Series.Keys.First());

                double[] baseAxis = refData.Axis;
                int outCount = Math.Min(baseAxis.Length, 240);
                var commonAxis = new double[outCount];
                for (int j = 0; j < outCount; j++)
                {
                    int srcIdx = outCount <= 1 ? 0 : (int)Math.Round(j * (baseAxis.Length - 1.0) / (outCount - 1.0));
                    commonAxis[j] = baseAxis[srcIdx];
                }

                static double[] ResampleLinear(double[] srcX, double[] srcY, double[] dstX)
                {
                    var outY = new double[dstX.Length];
                    if (srcX.Length == 0 || srcY.Length == 0) return outY;
                    int lo = 0;
                    for (int i = 0; i < dstX.Length; i++)
                    {
                        double tx = dstX[i];
                        if (tx <= srcX[0]) { outY[i] = srcY[0]; continue; }
                        if (tx >= srcX[^1]) { outY[i] = srcY[^1]; continue; }
                        while (lo + 1 < srcX.Length && srcX[lo + 1] < tx) lo++;
                        int hi = Math.Min(lo + 1, srcX.Length - 1);
                        double dx = srcX[hi] - srcX[lo];
                        double a = dx > 0.0 ? (tx - srcX[lo]) / dx : 0.0;
                        outY[i] = srcY[lo] + a * (srcY[hi] - srcY[lo]);
                    }
                    return outY;
                }

                var curves = new List<object>(steps);
                foreach (var (sv, data) in rawRuns)
                {
                    string matchKey = data.Series.Keys.FirstOrDefault(k => string.Equals(k, sig, StringComparison.OrdinalIgnoreCase))
                        ?? data.Series.Keys.First();
                    var vals = ResampleLinear(data.Axis, data.Series[matchKey], commonAxis);
                    double peak = vals.Length > 0 ? vals.Max(v => Math.Abs(v)) : 0.0;
                    double finalV = vals.Length > 0 ? vals[^1] : 0.0;
                    curves.Add(new
                    {
                        step_value = sv,
                        label = FormattableString.Invariant($"{req.InstanceId}.{req.Parameter}={sv:G4}"),
                        values = vals,
                        peak,
                        final_value = finalV
                    });
                }

                await WriteJsonAsync(ctx.Response, 200, new
                {
                    instance_id = req.InstanceId,
                    parameter = req.Parameter,
                    signal = sig,
                    analysis_mode = mode,
                    log_scale = logScale,
                    axis = commonAxis,
                    curves
                });
                return;
            }

            if (method == "POST" && path == "/api/schematic/bode-live")
            {
                var req = await ReadJsonAsync<SchematicBodeLiveRequest>(ctx.Request);
                if (req?.Document is null)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "bode-live requires document" });
                    return;
                }

                double fStart = req.FStart ?? 10.0;
                double fStop = req.FStop ?? 1e6;
                if (!double.IsFinite(fStart) || fStart <= 0.0) fStart = 10.0;
                if (!double.IsFinite(fStop) || fStop <= fStart) fStop = Math.Max(fStart * 100.0, 1e6);
                fStart = Math.Clamp(fStart, 1e-3, 1e9);
                fStop = Math.Clamp(fStop, fStart * 10.0, 1e11);
                int ptsPerDec = Math.Clamp(req.PointsPerDec ?? 24, 5, 100);

                string net = SchematicCompiler.ExportSpiceNetlist(req.Document, AnalysisKind.Ac, library: _library);
                if (!System.Text.RegularExpressions.Regex.IsMatch(
                        net,
                        @"^[VvIi]\S*\s+[^\r\n]*\b[Aa][Cc]\b",
                        System.Text.RegularExpressions.RegexOptions.Multiline))
                {
                    var lines = net.Split('\n');
                    for (int li = 0; li < lines.Length; li++)
                    {
                        string trimmed = lines[li].TrimStart();
                        if (trimmed.Length > 1 && (trimmed[0] == 'V' || trimmed[0] == 'v' || trimmed[0] == 'I' || trimmed[0] == 'i'))
                        {
                            lines[li] = lines[li].TrimEnd('\r') + " AC 1";
                            break;
                        }
                    }
                    net = string.Join('\n', lines);
                }

                var numOpts = new Dictionary<string, double>
                {
                    ["f_start_hz"] = fStart,
                    ["f_stop_hz"] = fStop,
                    ["points_per_decade"] = ptsPerDec,
                    ["z0_ohms"] = 50.0
                };
                var sim = await _backend.RunSpiceDeckAsync(
                    "bode_live",
                    net,
                    AnalysisKind.Ac,
                    new SpiceDeckExecutionOptions(NumericOptions: numOpts),
                    ct);
                var ds = _waveforms.Store(sim);
                var view = WaveformSessionEngine.SliceViewport(ds, maxBuckets: 2048);

                if (view.Axis.Length == 0 || view.Series.Count == 0)
                {
                    await WriteJsonAsync(ctx.Response, 422, new
                    {
                        ok = false,
                        error = sim.ErrorMessage ?? "AC sweep produced no frequency-response samples"
                    });
                    return;
                }

                string sig = !string.IsNullOrWhiteSpace(req.Signal)
                    ? (view.Series.Keys.FirstOrDefault(k => string.Equals(k, req.Signal, StringComparison.OrdinalIgnoreCase))
                       ?? view.Series.Keys.First())
                    : (view.Series.Keys.FirstOrDefault(k => string.Equals(k, "v(out)", StringComparison.OrdinalIgnoreCase))
                       ?? view.Series.Keys.FirstOrDefault(k => k.StartsWith("v(", StringComparison.OrdinalIgnoreCase))
                       ?? view.Series.Keys.First());

                double[] freqs = view.Axis;
                double[] magLin = view.Series[sig];
                double[] phaseDeg = (view.PhaseDeg is not null && view.PhaseDeg.TryGetValue(sig, out var pd)) ? pd : new double[freqs.Length];
                var magDb = new double[magLin.Length];
                for (int i = 0; i < magLin.Length; i++)
                {
                    magDb[i] = 20.0 * Math.Log10(Math.Max(1e-15, magLin[i]));
                }

                double dcGainDb = magDb.Length > 0 ? magDb[0] : 0.0;
                double peakGainDb = double.NegativeInfinity;
                double peakFreqHz = freqs.Length > 0 ? freqs[0] : fStart;
                for (int i = 0; i < magDb.Length && i < freqs.Length; i++)
                {
                    if (magDb[i] > peakGainDb)
                    {
                        peakGainDb = magDb[i];
                        peakFreqHz = freqs[i];
                    }
                }

                static double? InterpolateLogCrossing(double[] fx, double[] y, double target, bool fallingOnly, int startIdx = 0)
                {
                    int n = Math.Min(fx.Length, y.Length);
                    for (int i = Math.Max(1, startIdx); i < n; i++)
                    {
                        double y0 = y[i - 1], y1 = y[i];
                        bool hit = fallingOnly
                            ? (y0 >= target && y1 <= target && y0 != y1)
                            : ((y0 <= target && y1 >= target) || (y0 >= target && y1 <= target)) && y0 != y1;
                        if (hit && fx[i - 1] > 0.0 && fx[i] > 0.0)
                        {
                            double t = (target - y0) / (y1 - y0);
                            double lx = Math.Log10(fx[i - 1]) + t * (Math.Log10(fx[i]) - Math.Log10(fx[i - 1]));
                            return Math.Pow(10.0, lx);
                        }
                    }
                    return null;
                }

                static double InterpolateAtFreqLog(double[] fx, double[] y, double targetF)
                {
                    int n = Math.Min(fx.Length, y.Length);
                    if (n == 0) return 0.0;
                    if (targetF <= fx[0]) return y[0];
                    if (targetF >= fx[n - 1]) return y[n - 1];
                    double lt = Math.Log10(Math.Max(1e-30, targetF));
                    for (int i = 1; i < n; i++)
                    {
                        if (targetF <= fx[i])
                        {
                            double l0 = Math.Log10(Math.Max(1e-30, fx[i - 1]));
                            double l1 = Math.Log10(Math.Max(1e-30, fx[i]));
                            double a = (l1 > l0) ? (lt - l0) / (l1 - l0) : 0.0;
                            return y[i - 1] + a * (y[i] - y[i - 1]);
                        }
                    }
                    return y[n - 1];
                }

                double refGainDb = (peakGainDb > dcGainDb + 3.0) ? peakGainDb : dcGainDb;
                double? cutoff3dbHz = InterpolateLogCrossing(freqs, magDb, refGainDb - 3.0, fallingOnly: true);
                double? unityGainHz = InterpolateLogCrossing(freqs, magDb, 0.0, fallingOnly: true);
                double? phaseMarginDeg = unityGainHz.HasValue
                    ? (180.0 + InterpolateAtFreqLog(freqs, phaseDeg, unityGainHz.Value))
                    : null;
                double? neg180Hz = InterpolateLogCrossing(freqs, phaseDeg, -180.0, fallingOnly: true);
                double? gainMarginDb = neg180Hz.HasValue
                    ? (-InterpolateAtFreqLog(freqs, magDb, neg180Hz.Value))
                    : null;

                await WriteJsonAsync(ctx.Response, 200, new
                {
                    ok = true,
                    signal = sig,
                    frequencies_hz = freqs,
                    mag_db = magDb,
                    phase_deg = phaseDeg,
                    metrics = new
                    {
                        dc_gain_db = dcGainDb,
                        peak_gain_db = peakGainDb,
                        peak_freq_hz = peakFreqHz,
                        cutoff_3db_hz = cutoff3dbHz,
                        unity_gain_hz = unityGainHz,
                        phase_margin_deg = phaseMarginDeg,
                        gain_margin_db = gainMarginDb
                    }
                });
                return;
            }

            if (method == "POST" && path == "/api/schematic/curve-tracer")
            {
                var req = await ReadJsonAsync<SchematicCurveTracerRequest>(ctx.Request);
                if (req?.Document is null)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "curve-tracer requires document" });
                    return;
                }

                var sheet = req.Document.RootSheet;
                var targetComp = !string.IsNullOrWhiteSpace(req.TargetDeviceId)
                    ? sheet.Components.FirstOrDefault(c => string.Equals(c.InstanceId, req.TargetDeviceId, StringComparison.OrdinalIgnoreCase))
                    : sheet.Components.FirstOrDefault(c => c.DeviceKindId is "spice.mosfet" or "spice.bjt" or "spice.jfet" or "spice.vdmos" or "spice.mesfet" or "spice.diode");
                if (targetComp is null)
                {
                    await WriteJsonAsync(ctx.Response, 404, new { error = "no characterizable semiconductor device found on root sheet" });
                    return;
                }

                string kind = targetComp.DeviceKindId.ToLowerInvariant();
                bool isSemi = kind is "spice.mosfet" or "spice.bjt" or "spice.jfet" or "spice.vdmos" or "spice.mesfet" or "spice.diode";
                bool useIsolated = req.UseIsolatedBench ?? (isSemi && string.IsNullOrWhiteSpace(req.PrimarySourceId));

                double[] MakeLinSpace(double a, double b, int n)
                {
                    if (n <= 1) return [a];
                    var arr = new double[n];
                    for (int i = 0; i < n; i++) arr[i] = a + (b - a) * (i / (double)(n - 1));
                    return arr;
                }

                string xLabel = "V_DS (V)";
                string yLabel = "I_D (A)";
                string stepLabel = "V_GS";
                string stepUnit = "V";
                var curves = new List<object>();
                double[]? commonAxis = null;
                var curveArrays = new List<(double StepVal, double[] Values)>();

                if (useIsolated && isSemi)
                {
                    CustomComponentDefinition? customPart = null;
                    if (!string.IsNullOrWhiteSpace(targetComp.LibraryPartId))
                    {
                        customPart = req.Document.EmbeddedParts?.FirstOrDefault(p =>
                            string.Equals(p.Id, targetComp.LibraryPartId, StringComparison.OrdinalIgnoreCase));
                        if (customPart is null && _library.TryGet(targetComp.LibraryPartId, out var fromLib))
                            customPart = fromLib;
                    }
                    if (customPart is null && !string.IsNullOrWhiteSpace(targetComp.ModelName) &&
                        _library.TryFindByModelName(targetComp.ModelName, out var byMod))
                    {
                        customPart = byMod;
                    }

                    string modelCard = customPart?.AttachedModel?.SpiceText?.Trim() ?? "";
                    string modelName = !string.IsNullOrWhiteSpace(targetComp.ModelName)
                        ? targetComp.ModelName
                        : (customPart?.AttachedModel?.ModelName ?? $"MOD_{targetComp.InstanceId}");
                    if (string.IsNullOrWhiteSpace(modelCard))
                    {
                        modelCard = kind switch
                        {
                            "spice.bjt" => FormattableString.Invariant(
                                $".MODEL {modelName} NPN(BF={targetComp.Parameters.GetValueOrDefault("bf", 150.0):G9} IS={targetComp.Parameters.GetValueOrDefault("is_amps", 1.4e-14):G9})"),
                            "spice.mosfet" => FormattableString.Invariant(
                                $".MODEL {modelName} {(targetComp.Parameters.GetValueOrDefault("vth0_volts", 0.4) < 0 ? "PMOS" : "NMOS")}(LEVEL={(int)Math.Round(targetComp.Parameters.GetValueOrDefault("level", 1.0))} VTO={targetComp.Parameters.GetValueOrDefault("vth0_volts", 0.4):G9} VTH0={targetComp.Parameters.GetValueOrDefault("vth0_volts", 0.4):G9} KP={targetComp.Parameters.GetValueOrDefault("kp_a_per_v2", 2e-4):G9})"),
                            "spice.vdmos" => FormattableString.Invariant(
                                $".MODEL {modelName} VDMOS(VTO={targetComp.Parameters.GetValueOrDefault("vto_volts", 3.0):G9} KP={targetComp.Parameters.GetValueOrDefault("kp_a_per_v2", 5.0):G9} RD={targetComp.Parameters.GetValueOrDefault("rd_ohms", 0.05):G9} RS={targetComp.Parameters.GetValueOrDefault("rs_ohms", 0.02):G9})"),
                            "spice.jfet" => FormattableString.Invariant(
                                $".MODEL {modelName} NJF(VTO={targetComp.Parameters.GetValueOrDefault("vto_volts", -2.0):G9} BETA={targetComp.Parameters.GetValueOrDefault("beta_a_per_v2", 1e-3):G9})"),
                            "spice.mesfet" => FormattableString.Invariant(
                                $".MODEL {modelName} NMF(LEVEL={(int)Math.Round(targetComp.Parameters.GetValueOrDefault("level", 1.0))} VTO={targetComp.Parameters.GetValueOrDefault("vto_volts", -1.5):G9} BETA={targetComp.Parameters.GetValueOrDefault("beta_a_per_v2", 0.05):G9})"),
                            _ => FormattableString.Invariant(
                                $".MODEL {modelName} D(IS={targetComp.Parameters.GetValueOrDefault("is_amps", 2.52e-9):G9} N={targetComp.Parameters.GetValueOrDefault("n_emission", 1.752):G9})")
                        };
                    }

                    bool isShortChan = kind == "spice.mosfet" && targetComp.Parameters.GetValueOrDefault("l_m", 1e-6) < 0.2e-6;
                    bool isPmos = kind == "spice.mosfet" && targetComp.Parameters.GetValueOrDefault("vth0_volts", 0.4) < 0.0;
                    double pStart = req.PrimaryStart ?? 0.0;
                    double pStop = req.PrimaryStop ?? kind switch
                    {
                        "spice.bjt" => 10.0,
                        "spice.diode" => 1.2,
                        _ => isShortChan ? 1.2 : 5.0
                    };
                    if (!double.IsFinite(pStart)) pStart = 0.0;
                    if (!double.IsFinite(pStop) || Math.Abs(pStop - pStart) < 1e-6) pStop = pStart + 5.0;
                    int pPoints = Math.Clamp(req.PrimaryPoints ?? 41, 5, 121);
                    double pStep = Math.Max(1e-6, Math.Abs(pStop - pStart) / Math.Max(1, pPoints - 1));

                    double sStart = req.StepStart ?? kind switch
                    {
                        "spice.bjt" => 10e-6,
                        "spice.jfet" => -2.0,
                        "spice.diode" => 25.0,
                        _ => isShortChan ? (isPmos ? -0.4 : 0.4) : (isPmos ? -1.0 : 1.0)
                    };
                    double sStop = req.StepStop ?? kind switch
                    {
                        "spice.bjt" => 90e-6,
                        "spice.jfet" => 0.0,
                        "spice.diode" => 25.0,
                        _ => isShortChan ? (isPmos ? -1.2 : 1.2) : (isPmos ? -5.0 : 5.0)
                    };
                    int sCount = kind == "spice.diode" ? Math.Clamp(req.StepCount ?? 1, 1, 5) : Math.Clamp(req.StepCount ?? 5, 2, 9);
                    double[] stepVals = MakeLinSpace(sStart, sStop, sCount);

                    string primarySrc = kind switch { "spice.bjt" => "Vce", "spice.diode" => "Vd", _ => "Vds" };
                    if (kind == "spice.bjt") { xLabel = "V_CE (V)"; yLabel = "I_C (A)"; stepLabel = "I_B"; stepUnit = "A"; }
                    else if (kind == "spice.diode") { xLabel = "V_D (V)"; yLabel = "I_D (A)"; stepLabel = "T"; stepUnit = "°C"; }
                    else { xLabel = "V_DS (V)"; yLabel = "I_D (A)"; stepLabel = "V_GS"; stepUnit = "V"; }

                    for (int k = 0; k < stepVals.Length; k++)
                    {
                        double sv = stepVals[k];
                        string body = kind switch
                        {
                            "spice.bjt" => FormattableString.Invariant($"Vce c 0 0\nIb 0 b {sv:G17}\nQ1 c b 0 {modelName} {targetComp.Parameters.GetValueOrDefault("area", 1.0):G9}"),
                            "spice.mosfet" => FormattableString.Invariant($"Vds d 0 0\nVgs g 0 {sv:G17}\nM1 d g 0 0 {modelName} W={targetComp.Parameters.GetValueOrDefault("w_m", 10e-6):G9} L={targetComp.Parameters.GetValueOrDefault("l_m", 1e-6):G9}"),
                            "spice.vdmos" => FormattableString.Invariant($"Vds d 0 0\nVgs g 0 {sv:G17}\nM1 d g 0 {modelName}"),
                            "spice.jfet" => FormattableString.Invariant($"Vds d 0 0\nVgs g 0 {sv:G17}\nJ1 d g 0 {modelName} {targetComp.Parameters.GetValueOrDefault("area", 1.0):G9}"),
                            "spice.mesfet" => FormattableString.Invariant($"Vds d 0 0\nVgs g 0 {sv:G17}\nZ1 d g 0 {modelName} {targetComp.Parameters.GetValueOrDefault("area", 1.0):G9}"),
                            _ => $"Vd p 0 0\nD1 p 0 {modelName}\n.TEMP {sv:G6}"
                        };
                        string net = $"* Curve Tracer {targetComp.InstanceId}\n{modelCard}\n{body}\n.END\n";
                        var r = await _backend.RunSpiceDeckAsync(
                            $"ct_{k}",
                            net,
                            AnalysisKind.DcSweep,
                            new SpiceDeckExecutionOptions(
                                SweepSourceId: primarySrc,
                                NumericOptions: new Dictionary<string, double>
                                {
                                    ["start"] = Math.Min(pStart, pStop),
                                    ["stop"] = Math.Max(pStart, pStop),
                                    ["step"] = pStep
                                }),
                            ct);
                        var ds = _waveforms.Store(r);
                        if (ds.Axis.Length == 0)
                        {
                            await WriteJsonAsync(ctx.Response, 422, new { ok = false, error = r.ErrorMessage ?? "DC sweep failed" });
                            return;
                        }
                        commonAxis ??= ds.Axis;
                        string iKey = ds.Series.Keys.FirstOrDefault(s => string.Equals(s, $"i({primarySrc})", StringComparison.OrdinalIgnoreCase))
                            ?? ds.Series.Keys.First();
                        var vals = ds.Series[iKey].Select(v => -v).ToArray();
                        curveArrays.Add((sv, vals));
                        curves.Add(new
                        {
                            step_value = sv,
                            label = FormattableString.Invariant($"{stepLabel}={sv:G4} {stepUnit}"),
                            values = vals
                        });
                    }
                }
                else
                {
                    // In-circuit 2D .DC sweep
                    string? pSrc = req.PrimarySourceId ?? sheet.Components.FirstOrDefault(c => c.DeviceKindId == "spice.vsrc")?.InstanceId;
                    string? sSrc = req.StepSourceId ?? sheet.Components.LastOrDefault(c => c.DeviceKindId is "spice.vsrc" or "spice.isrc" && !string.Equals(c.InstanceId, pSrc, StringComparison.OrdinalIgnoreCase))?.InstanceId;
                    if (string.IsNullOrWhiteSpace(pSrc) || string.IsNullOrWhiteSpace(sSrc))
                    {
                        await WriteJsonAsync(ctx.Response, 400, new { error = "in-circuit curve-tracer requires primarySourceId and stepSourceId" });
                        return;
                    }
                    double pStart = req.PrimaryStart ?? 0.0;
                    double pStop = req.PrimaryStop ?? 5.0;
                    int pPoints = Math.Clamp(req.PrimaryPoints ?? 41, 5, 121);
                    double pStep = Math.Max(1e-6, Math.Abs(pStop - pStart) / Math.Max(1, pPoints - 1));
                    double sStart = req.StepStart ?? 1.0;
                    double sStop = req.StepStop ?? 5.0;
                    int sCount = Math.Clamp(req.StepCount ?? 5, 2, 9);
                    double[] stepVals = MakeLinSpace(sStart, sStop, sCount);
                    xLabel = $"{pSrc} (V)";
                    yLabel = $"-I({pSrc}) (A)";
                    stepLabel = sSrc;
                    stepUnit = "V";
                    for (int k = 0; k < stepVals.Length; k++)
                    {
                        double sv = stepVals[k];
                        var mutated = sheet.Components.Select(c =>
                        {
                            if (!string.Equals(c.InstanceId, sSrc, StringComparison.OrdinalIgnoreCase)) return c;
                            var pr = new Dictionary<string, double>(c.Parameters, StringComparer.OrdinalIgnoreCase);
                            if (c.DeviceKindId == "spice.isrc") { pr["dc_amps"] = sv; stepUnit = "A"; }
                            else pr["dc_volts"] = sv;
                            return c with { Parameters = pr };
                        }).ToList();
                        var sdoc = req.Document with { RootSheet = sheet with { Components = mutated } };
                        string net = SchematicCompiler.ExportSpiceNetlist(sdoc, AnalysisKind.DcSweep, library: _library);
                        var r = await _backend.RunSpiceDeckAsync(
                            $"ctic_{k}",
                            net,
                            AnalysisKind.DcSweep,
                            new SpiceDeckExecutionOptions(
                                SweepSourceId: pSrc,
                                NumericOptions: new Dictionary<string, double>
                                {
                                    ["start"] = Math.Min(pStart, pStop),
                                    ["stop"] = Math.Max(pStart, pStop),
                                    ["step"] = pStep
                                }),
                            ct);
                        var ds = _waveforms.Store(r);
                        if (ds.Axis.Length == 0)
                        {
                            await WriteJsonAsync(ctx.Response, 422, new { ok = false, error = r.ErrorMessage ?? "in-circuit DC sweep failed" });
                            return;
                        }
                        commonAxis ??= ds.Axis;
                        string iKey = ds.Series.Keys.FirstOrDefault(s => string.Equals(s, $"i({pSrc})", StringComparison.OrdinalIgnoreCase))
                            ?? ds.Series.Keys.First();
                        bool isCurrent = iKey.StartsWith("i(", StringComparison.OrdinalIgnoreCase);
                        var vals = ds.Series[iKey].Select(v => isCurrent ? -v : v).ToArray();
                        curveArrays.Add((sv, vals));
                        curves.Add(new
                        {
                            step_value = sv,
                            label = FormattableString.Invariant($"{stepLabel}={sv:G4} {stepUnit}"),
                            values = vals
                        });
                    }
                }

                double maxI = 0.0;
                double? gmOrBeta = null;
                double? rdsOn = null;
                if (curveArrays.Count > 0 && commonAxis is { Length: >= 2 })
                {
                    maxI = curveArrays.SelectMany(c => c.Values).Where(double.IsFinite).Select(Math.Abs).DefaultIfEmpty(0.0).Max();
                    var top = curveArrays[^1];
                    if (curveArrays.Count >= 2)
                    {
                        var prev = curveArrays[^2];
                        double dStep = top.StepVal - prev.StepVal;
                        if (Math.Abs(dStep) > 1e-18 && top.Values.Length > 0 && prev.Values.Length > 0)
                        {
                            gmOrBeta = (top.Values[^1] - prev.Values[^1]) / dStep;
                        }
                    }
                    int linIdx = Math.Clamp(commonAxis.Length / 10, 1, commonAxis.Length - 1);
                    if (Math.Abs(top.Values[linIdx] - top.Values[0]) > 1e-12)
                    {
                        double rEst = (commonAxis[linIdx] - commonAxis[0]) / (top.Values[linIdx] - top.Values[0]);
                        if (double.IsFinite(rEst) && rEst > 0.0 && rEst < 1e9) rdsOn = rEst;
                    }
                }

                await WriteJsonAsync(ctx.Response, 200, new
                {
                    ok = true,
                    device_id = targetComp.InstanceId,
                    device_kind = targetComp.DeviceKindId,
                    x_label = xLabel,
                    y_label = yLabel,
                    step_label = stepLabel,
                    step_unit = stepUnit,
                    axis = commonAxis ?? [],
                    curves,
                    metrics = new
                    {
                        max_current_a = maxI,
                        gm_or_beta_est = gmOrBeta,
                        rds_on_ohms = rdsOn
                    }
                });
                return;
            }

            if (method == "POST" && path == "/api/schematic/preflight")
            {
                var req = await ReadJsonAsync<PreflightHttpRequest>(ctx.Request);
                int nodes = req?.NodeCount ?? req?.Document?.RootSheet.Nets.Count ?? 4;
                int elems = req?.ElementCount ?? req?.Document?.RootSheet.Components.Count ?? 4;
                var est = CircuitVerificationRunner.EstimateTransientPreflight(
                    nodes, elems, req?.StepS ?? 1e-5, req?.StopS ?? 1e-3);
                await WriteJsonAsync(ctx.Response, 200, est);
                return;
            }

            if (method == "POST" && path == "/api/schematic/rf-vna")
            {
                var req = await ReadJsonAsync<SchematicRfVnaRequest>(ctx.Request);
                if (req?.Document is null)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "rf-vna requires document" });
                    return;
                }
                var compiled = SchematicCompiler.CompileToIr(req.Document, library: _library);
                if (!compiled.Succeeded || compiled.Circuit is null)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "schematic failed ERC", diagnostics = compiled.Diagnostics });
                    return;
                }

                var portDevs = compiled.Circuit.Devices
                    .Where(d => string.Equals(d.KindId, "spice.rf_port", StringComparison.OrdinalIgnoreCase))
                    .OrderBy(d => d.Parameters.GetValueOrDefault("port_num", 1.0))
                    .ThenBy(d => d.Id, StringComparer.OrdinalIgnoreCase)
                    .ToList();

                double defaultZ0 = (req.Z0Ohms.HasValue && double.IsFinite(req.Z0Ohms.Value) && req.Z0Ohms.Value > 0.0)
                    ? req.Z0Ohms.Value
                    : (portDevs.Count > 0 ? portDevs[0].Parameters.GetValueOrDefault("z0_ohms", 50.0) : 50.0);

                var portSpecs = new List<string>();
                if (portDevs.Count > 0)
                {
                    foreach (var pd in portDevs)
                    {
                        string np = pd.PinConnections.GetValueOrDefault("p", "in");
                        string nn = pd.PinConnections.GetValueOrDefault("n", "0");
                        double pz0 = pd.Parameters.GetValueOrDefault("z0_ohms", defaultZ0);
                        portSpecs.Add(string.Create(System.Globalization.CultureInfo.InvariantCulture, $"{np}:{nn}:{pz0}"));
                    }
                }
                else
                {
                    var nodeSet = new HashSet<string>(compiled.Circuit.Nodes, StringComparer.OrdinalIgnoreCase);
                    if (nodeSet.Contains("in")) portSpecs.Add(string.Create(System.Globalization.CultureInfo.InvariantCulture, $"in:0:{defaultZ0}"));
                    if (nodeSet.Contains("out")) portSpecs.Add(string.Create(System.Globalization.CultureInfo.InvariantCulture, $"out:0:{defaultZ0}"));
                    if (portSpecs.Count == 0)
                    {
                        foreach (var nd in compiled.Circuit.Nodes.Where(n => n != "0").Take(2))
                        {
                            portSpecs.Add(string.Create(System.Globalization.CultureInfo.InvariantCulture, $"{nd}:0:{defaultZ0}"));
                        }
                    }
                }

                if (portSpecs.Count == 0)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "rf-vna found no RF ports or non-ground nodes" });
                    return;
                }

                // Strip spice.rf_port instances before emitting the DUT deck so run_sp stamps
                // each port termination admittance y0 = 1/Z0 once without double-terminating.
                var dutCircuit = compiled.Circuit with
                {
                    Devices = compiled.Circuit.Devices
                        .Where(d => !string.Equals(d.KindId, "spice.rf_port", StringComparison.OrdinalIgnoreCase))
                        .ToList()
                };
                var dutDeck = SpiceNetlistEmitter.EmitNetlist(new SimulationRequestIr(
                    "rf-vna-dut",
                    dutCircuit,
                    AnalysisKind.OperatingPoint,
                    new Dictionary<string, double>()));

                double fStart = (req.FStartHz.HasValue && double.IsFinite(req.FStartHz.Value) && req.FStartHz.Value > 0.0)
                    ? req.FStartHz.Value : 1e6;
                double fStop = (req.FStopHz.HasValue && double.IsFinite(req.FStopHz.Value) && req.FStopHz.Value >= fStart)
                    ? req.FStopHz.Value : 2e9;
                int nPts = Math.Clamp(req.NumPoints ?? 101, 2, 512);
                bool logSweep = req.LogSweep ?? true;
                string portCsv = string.Join(",", portSpecs);

                try
                {
                    string spJson = _backend.RunSpJson(dutDeck, portCsv, fStart, fStop, nPts, logSweep, defaultZ0);
                    using var jdoc = JsonDocument.Parse(spJson);
                    await WriteJsonAsync(ctx.Response, 200, new
                    {
                        ok = true,
                        ports = portSpecs,
                        backend = jdoc.RootElement.GetProperty("backend").GetString(),
                        z0_ohms = jdoc.RootElement.GetProperty("z0_ohms").GetDouble(),
                        port_count = jdoc.RootElement.GetProperty("port_count").GetInt32(),
                        frequencies_hz = jdoc.RootElement.GetProperty("frequencies_hz").Clone(),
                        s11 = jdoc.RootElement.GetProperty("s11").Clone(),
                        s21 = jdoc.RootElement.TryGetProperty("s21", out var s21El) ? (JsonElement?)s21El.Clone() : null,
                        s12 = jdoc.RootElement.TryGetProperty("s12", out var s12El) ? (JsonElement?)s12El.Clone() : null,
                        s22 = jdoc.RootElement.TryGetProperty("s22", out var s22El) ? (JsonElement?)s22El.Clone() : null,
                        vswr = jdoc.RootElement.GetProperty("vswr").Clone(),
                        touchstone = jdoc.RootElement.GetProperty("touchstone").GetString()
                    });
                }
                catch (Exception ex)
                {
                    await WriteJsonAsync(ctx.Response, 500, new { ok = false, error = ex.Message });
                }
                return;
            }

            if (method == "POST" && path == "/api/schematic/harmonic-balance")
            {
                var req = await ReadJsonAsync<SchematicHbRequest>(ctx.Request);
                if (req?.Document is null)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "harmonic-balance requires document" });
                    return;
                }
                var compiled = SchematicCompiler.CompileToIr(req.Document, library: _library);
                if (!compiled.Succeeded || compiled.Circuit is null)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "schematic failed ERC", diagnostics = compiled.Diagnostics });
                    return;
                }
                double inferredFreq = 1e6;
                foreach (var dev in compiled.Circuit.Devices)
                {
                    if (string.Equals(dev.KindId, "spice.vsrc", StringComparison.OrdinalIgnoreCase) &&
                        dev.Parameters.TryGetValue("sin_freq_hz", out var sf) && sf > 0.0)
                    {
                        inferredFreq = sf;
                        break;
                    }
                }
                double fundHz = (req.FundamentalHz.HasValue && double.IsFinite(req.FundamentalHz.Value) && req.FundamentalHz.Value > 0.0)
                    ? req.FundamentalHz.Value : inferredFreq;
                int harms = Math.Clamp(req.Harmonics ?? 7, 1, 31);
                var hbDeck = SchematicCompiler.ExportSpiceNetlist(req.Document, AnalysisKind.OperatingPoint, library: _library);
                try
                {
                    string hbJson = _backend.RunHbJson(hbDeck, fundHz, harms, req.OutSignal);
                    using var jdoc = JsonDocument.Parse(hbJson);
                    await WriteJsonAsync(ctx.Response, 200, new
                    {
                        ok = true,
                        converged = jdoc.RootElement.GetProperty("converged").GetBoolean(),
                        iterations = jdoc.RootElement.GetProperty("iterations").GetInt32(),
                        fundamental_hz = jdoc.RootElement.GetProperty("fundamental_hz").GetDouble(),
                        harmonics = jdoc.RootElement.GetProperty("harmonics").GetInt32(),
                        signal = jdoc.RootElement.GetProperty("signal").GetString(),
                        thd_percent = jdoc.RootElement.GetProperty("thd_percent").GetDouble(),
                        spectrum = jdoc.RootElement.GetProperty("spectrum").Clone(),
                        waveform_t_s = jdoc.RootElement.GetProperty("waveform_t_s").Clone(),
                        waveform_v = jdoc.RootElement.GetProperty("waveform_v").Clone()
                    });
                }
                catch (Exception ex)
                {
                    await WriteJsonAsync(ctx.Response, 500, new { ok = false, error = ex.Message });
                }
                return;
            }

            if (method == "POST" && path == "/api/model-pack/verify")
            {
                var req = await ReadJsonAsync<ModelPackVerifyRequest>(ctx.Request);
                if (string.IsNullOrWhiteSpace(req?.PackDir) || string.IsNullOrWhiteSpace(req?.TrustedPubkeyHex))
                {
                    await WriteJsonAsync(ctx.Response, 400, new { ok = false, error = "verify requires packDir and trustedPubkeyHex" });
                    return;
                }
                var (valid, json) = _backend.VerifyModelPackJson(req.PackDir, req.TrustedPubkeyHex);
                using var jdoc = JsonDocument.Parse(json);
                await WriteJsonAsync(ctx.Response, 200, new
                {
                    ok = valid,
                    report = jdoc.RootElement.Clone()
                });
                return;
            }

            if (method == "POST" && path == "/api/schematic/monte-carlo")
            {
                var req = await ReadJsonAsync<SchematicMonteCarloRequest>(ctx.Request);
                if (req?.Document is null)
                {
                    await WriteJsonAsync(ctx.Response, 400, new { error = "monte-carlo requires document" });
                    return;
                }
                int runs = Math.Clamp(req.Runs ?? 20, 5, 50);
                double tolPct = Math.Clamp(req.TolerancePct ?? 5.0, 0.1, 50.0);
                int seed = req.Seed ?? 42;
                string modeStr = (req.AnalysisMode ?? "op").Trim().ToLowerInvariant();
                AnalysisKind kind = modeStr switch
                {
                    "tran" => AnalysisKind.Transient,
                    "ac" => AnalysisKind.Ac,
                    _ => AnalysisKind.OperatingPoint
                };
                string metric = (req.Metric ?? (kind == AnalysisKind.Ac ? "bandwidth_3db" : "final")).Trim().ToLowerInvariant();
                string requestedSig = (req.Signal ?? "v(out)").Trim();
                double sigma = (tolPct / 100.0) / 3.0;
                var rng = new Random(seed);
                double NextGaussian()
                {
                    double u1 = Math.Max(1e-12, rng.NextDouble());
                    double u2 = rng.NextDouble();
                    return Math.Sqrt(-2.0 * Math.Log(u1)) * Math.Cos(2.0 * Math.PI * u2);
                }

                var passiveKeys = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
                {
                    "ohms", "r_ohms", "farads", "c_farads", "henries", "l_henries"
                };
                var values = new List<double>(runs);
                string resolvedSig = requestedSig;
                for (int r = 0; r < runs; r++)
                {
                    var pComps = new List<PlacedComponent>(req.Document.RootSheet.Components.Count);
                    foreach (var comp in req.Document.RootSheet.Components)
                    {
                        bool isPassive = comp.DeviceKindId is "spice.resistor" or "spice.capacitor" or "spice.inductor";
                        if (!isPassive)
                        {
                            pComps.Add(comp);
                            continue;
                        }
                        var np = new Dictionary<string, double>(comp.Parameters, StringComparer.Ordinal);
                        foreach (var pk in comp.Parameters.Keys.ToList())
                        {
                            if (passiveKeys.Contains(pk))
                            {
                                double factor = Math.Max(0.1, 1.0 + sigma * NextGaussian());
                                np[pk] = Math.Max(1e-12, comp.Parameters[pk] * factor);
                            }
                        }
                        pComps.Add(comp with { Parameters = np });
                    }
                    var pDoc = req.Document with { RootSheet = req.Document.RootSheet with { Components = pComps } };
                    string net = SchematicCompiler.ExportSpiceNetlist(pDoc, kind, library: _library);
                    var numOpts = new Dictionary<string, double>();
                    if (kind == AnalysisKind.Transient)
                    {
                        numOpts["stop_time_s"] = Math.Max(1e-9, req.StopTimeSeconds ?? 1e-3);
                        numOpts["max_step_s"] = Math.Max(1e-11, req.MaxStepSeconds ?? (numOpts["stop_time_s"] / 100.0));
                    }
                    else if (kind == AnalysisKind.Ac)
                    {
                        if (!System.Text.RegularExpressions.Regex.IsMatch(
                                net, @"^[VvIi]\S*\s+[^\r\n]*\b[Aa][Cc]\b",
                                System.Text.RegularExpressions.RegexOptions.Multiline))
                        {
                            var lines = net.Split('\n');
                            for (int li = 0; li < lines.Length; li++)
                            {
                                string tr = lines[li].TrimStart();
                                if (tr.Length > 1 && (tr[0] == 'V' || tr[0] == 'v' || tr[0] == 'I' || tr[0] == 'i'))
                                {
                                    lines[li] = lines[li].TrimEnd('\r') + " AC 1";
                                    break;
                                }
                            }
                            net = string.Join('\n', lines);
                        }
                        numOpts["f_start_hz"] = Math.Max(1e-3, req.StartFreqHz ?? 10.0);
                        numOpts["f_stop_hz"] = Math.Max(numOpts["f_start_hz"] * 10.0, req.StopFreqHz ?? 1e6);
                        numOpts["points_per_decade"] = 20.0;
                    }
                    var sim = await _backend.RunSpiceDeckAsync(
                        $"mc_run_{r}", net, kind, new SpiceDeckExecutionOptions(NumericOptions: numOpts), ct);
                    var ds = _waveforms.Store(sim);
                    var view = WaveformSessionEngine.SliceViewport(ds, maxBuckets: 1024);
                    if (view.Series.Count == 0) continue;
                    string sigKey = view.Series.Keys.FirstOrDefault(k => string.Equals(k, requestedSig, StringComparison.OrdinalIgnoreCase))
                                    ?? view.Series.Keys.FirstOrDefault(k => k.StartsWith("v(", StringComparison.OrdinalIgnoreCase))
                                    ?? view.Series.Keys.First();
                    resolvedSig = sigKey;
                    var ys = view.Series[sigKey];
                    if (ys.Length == 0) continue;
                    double mv;
                    if (kind == AnalysisKind.Ac && metric == "bandwidth_3db")
                    {
                        var db = ys.Select(v => 20.0 * Math.Log10(Math.Max(1e-15, v))).ToArray();
                        double target = db[0] - 3.0;
                        mv = view.Axis.Length > 0 ? view.Axis[^1] : 0.0;
                        for (int i = 1; i < db.Length && i < view.Axis.Length; i++)
                        {
                            if (db[i - 1] >= target && db[i] <= target && db[i - 1] != db[i])
                            {
                                double t = (target - db[i - 1]) / (db[i] - db[i - 1]);
                                double lf = Math.Log10(Math.Max(1e-12, view.Axis[i - 1])) +
                                            t * (Math.Log10(Math.Max(1e-12, view.Axis[i])) - Math.Log10(Math.Max(1e-12, view.Axis[i - 1])));
                                mv = Math.Pow(10.0, lf);
                                break;
                            }
                        }
                    }
                    else if (kind == AnalysisKind.Ac && metric == "dc_gain_db")
                    {
                        mv = 20.0 * Math.Log10(Math.Max(1e-15, ys[0]));
                    }
                    else if (metric == "max") mv = ys.Max();
                    else if (metric == "min") mv = ys.Min();
                    else if (metric == "peak_to_peak") mv = ys.Max() - ys.Min();
                    else mv = ys[^1];
                    if (double.IsFinite(mv)) values.Add(mv);
                }

                if (values.Count == 0)
                {
                    await WriteJsonAsync(ctx.Response, 422, new { ok = false, error = "Monte Carlo produced zero finite samples" });
                    return;
                }
                var sorted = values.OrderBy(x => x).ToArray();
                double mean = values.Average();
                double variance = values.Count > 1 ? values.Sum(x => (x - mean) * (x - mean)) / (values.Count - 1) : 0.0;
                double stdDev = Math.Sqrt(Math.Max(0.0, variance));
                double vMin = sorted[0];
                double vMax = sorted[^1];
                double p5 = sorted[Math.Clamp((int)Math.Floor(0.05 * (sorted.Length - 1)), 0, sorted.Length - 1)];
                double p95 = sorted[Math.Clamp((int)Math.Ceiling(0.95 * (sorted.Length - 1)), 0, sorted.Length - 1)];
                const int nBins = 10;
                double span = Math.Max(1e-12, vMax - vMin);
                var counts = new int[nBins];
                foreach (var val in values)
                {
                    int b = (int)Math.Floor(((val - vMin) / span) * nBins);
                    counts[Math.Clamp(b, 0, nBins - 1)]++;
                }
                var bins = Enumerable.Range(0, nBins).Select(b => new
                {
                    low = vMin + span * (b / (double)nBins),
                    high = vMin + span * ((b + 1) / (double)nBins),
                    count = counts[b]
                }).ToArray();

                double lsl = req.LowerSpec ?? (mean - 3.0 * Math.Max(stdDev, 1e-12));
                double usl = req.UpperSpec ?? (mean + 3.0 * Math.Max(stdDev, 1e-12));
                int passCount = values.Count(v => v >= lsl && v <= usl);
                double yieldPct = (passCount * 100.0) / values.Count;
                double cp = stdDev > 1e-15 ? (usl - lsl) / (6.0 * stdDev) : 99.9;
                double cpk = stdDev > 1e-15 ? Math.Min(usl - mean, mean - lsl) / (3.0 * stdDev) : 99.9;

                await WriteJsonAsync(ctx.Response, 200, new
                {
                    ok = true,
                    runs = values.Count,
                    seed,
                    tolerance_pct = tolPct,
                    signal = resolvedSig,
                    metric,
                    values,
                    mean,
                    std_dev = stdDev,
                    min = vMin,
                    max = vMax,
                    p5,
                    p95,
                    lower_spec = lsl,
                    upper_spec = usl,
                    bins,
                    yield_pct = yieldPct,
                    cp,
                    cpk
                });
                return;
            }

            if (method == "POST" && path == "/api/verify/catalog")
            {
                var req = await ReadJsonAsync<VerifyCatalogHttpRequest>(ctx.Request);
                var summary = await CircuitVerificationRunner.RunAsync(
                    _backend, req?.Category, req?.CheckLive ?? true, req?.CheckNgspice ?? false, req?.MaxCircuits ?? 0, ct);
                await WriteJsonAsync(ctx.Response, 200, summary);
                return;
            }

            await WriteJsonAsync(ctx.Response, 404, new { error = $"unknown route {method} {path}" });
        }
        catch (Exception ex)
        {
            try
            {
                await WriteJsonAsync(ctx.Response, 500, new { error = ex.Message });
            }
            catch
            {
                // Client already disconnected.
            }
        }
    }

    private Task<ResultManifestIr> SolveSchematicAsync(
        SchematicDocument doc,
        CircuitIr circuit,
        AnalysisKind analysis,
        Dictionary<string, double> numOpts,
        string? sweepSource,
        CancellationToken ct,
        string? outNode = null)
    {
        bool needsFullDeckSolver =
            analysis == AnalysisKind.Noise ||
            (circuit.Models is { Count: > 0 }) ||
            (circuit.Directives is { Count: > 0 }) ||
            circuit.Devices.Any(d => d.KindId is "spice.mosfet" or "spice.vdmos" or "spice.bjt" or "spice.jfet" or "spice.mesfet" or "spice.igbt" or "spice.scr" or "spice.triac" or "spice.switch" or "spice.cswitch" or "spice.core" or "spice.subckt" or "spice.osdi");

        if (!needsFullDeckSolver)
        {
            return _backend.RunAsync(
                new SimulationRequestIr(doc.Name, circuit, analysis, numOpts, SweepSourceId: sweepSource), ct);
        }

        var deck = SchematicExporter.ExportNetlist(
            doc,
            new SchematicExportOptions(NetlistDialect.CanonicalSpice3f5, analysis == AnalysisKind.Noise ? AnalysisKind.OperatingPoint : analysis, numOpts, sweepSource),
            library: _library);

        string srcId = sweepSource ?? circuit.Devices.FirstOrDefault(d => d.KindId == "spice.vsrc")?.Id ?? "V1";
        string noiseOut = !string.IsNullOrWhiteSpace(outNode) ? outNode : (PickDefaultOutputNode(circuit) ?? "out");

        return _backend.RunSpiceDeckAsync(
            doc.Name,
            deck,
            analysis,
            new SpiceDeckExecutionOptions(
                SweepSourceId: srcId,
                NoiseOutPositive: noiseOut,
                NoiseInputSourceId: srcId,
                NumericOptions: numOpts),
            ct);
    }

    private static string? PickDefaultOutputNode(CircuitIr circuit)
    {
        var nonGround = circuit.Nodes
            .Where(n => !string.Equals(n, "0", StringComparison.OrdinalIgnoreCase) &&
                        !string.Equals(n, "gnd", StringComparison.OrdinalIgnoreCase))
            .ToList();
        var explicitOut = nonGround.FirstOrDefault(n =>
            n.Equals("out", StringComparison.OrdinalIgnoreCase) ||
            n.Equals("vout", StringComparison.OrdinalIgnoreCase) ||
            n.StartsWith("out", StringComparison.OrdinalIgnoreCase));
        if (explicitOut is not null) return explicitOut;
        var drivenByVsrc = new HashSet<string>(
            circuit.Devices.Where(d => d.KindId == "spice.vsrc").SelectMany(d => d.PinConnections.Values),
            StringComparer.OrdinalIgnoreCase);
        return nonGround.FirstOrDefault(n => !drivenByVsrc.Contains(n)) ?? nonGround.LastOrDefault();
    }

    private static Dictionary<string, double> BuildSchematicAnalysisOptions(
        AnalysisKind analysis,
        double? start,
        double? stop,
        double? step)
    {
        var numOpts = new Dictionary<string, double>();
        if (analysis == AnalysisKind.DcSweep)
        {
            numOpts["start"] = start ?? 0.0;
            numOpts["stop"] = stop ?? 5.0;
            numOpts["step"] = step ?? 0.1;
        }
        else if (analysis is AnalysisKind.Ac or AnalysisKind.Noise)
        {
            numOpts["f_start_hz"] = start ?? 10.0;
            numOpts["f_stop_hz"] = stop ?? (analysis == AnalysisKind.Noise ? 1e7 : 100_000.0);
            numOpts["points_per_decade"] = step ?? 10.0;
        }
        else if (analysis == AnalysisKind.Transient)
        {
            numOpts["step_s"] = step ?? 2e-5;
            numOpts["stop_s"] = stop ?? 5e-3;
            numOpts["uic"] = 1.0;
            numOpts["method"] = 2.0; // BDF2
        }
        return numOpts;
    }

    private static double? FiniteOrNull(double? v) =>
        v.HasValue && double.IsFinite(v.Value) ? v.Value : null;

    private static object FormatMeasurementJson(WaveformWindowMeasurement m) => new
    {
        expression = m.Expression,
        sample_count = m.SampleCount,
        x_start = FiniteOrNull(m.XStart),
        x_end = FiniteOrNull(m.XEnd),
        min = FiniteOrNull(m.Min),
        max = FiniteOrNull(m.Max),
        peak_to_peak = FiniteOrNull(m.PeakToPeak),
        mean = FiniteOrNull(m.Mean),
        rms = FiniteOrNull(m.Rms),
        stddev = FiniteOrNull(m.StdDev),
        integral = FiniteOrNull(m.Integral),
        cursor_a_x = FiniteOrNull(m.CursorAX),
        cursor_a_y = FiniteOrNull(m.CursorAY),
        cursor_b_x = FiniteOrNull(m.CursorBX),
        cursor_b_y = FiniteOrNull(m.CursorBY),
        delta_x = FiniteOrNull(m.DeltaX),
        inverse_delta_x = FiniteOrNull(m.InverseDeltaX),
        delta_y = FiniteOrNull(m.DeltaY),
        slope = FiniteOrNull(m.Slope),
        bode_metrics = m.BodeMetrics
    };

    private static AnalysisKind ParseAnalysis(string s) => s.ToLowerInvariant() switch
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

    private static NetlistDialect ParseDialect(string s) => s.ToLowerInvariant() switch
    {
        "ngspice" => NetlistDialect.Ngspice,
        "xyce" => NetlistDialect.Xyce,
        "ltspice" => NetlistDialect.Ltspice,
        "spectre" => NetlistDialect.Spectre,
        _ => NetlistDialect.CanonicalSpice3f5
    };

    private static async Task<T?> ReadJsonAsync<T>(HttpListenerRequest request)
    {
        using var sr = new StreamReader(request.InputStream, request.ContentEncoding);
        var body = await sr.ReadToEndAsync();
        return JsonSerializer.Deserialize<T>(body, JsonOpts);
    }

    private static async Task WriteJsonAsync(HttpListenerResponse response, int statusCode, object payload)
    {
        var json = JsonSerializer.Serialize(payload, JsonOpts);
        await WriteTextAsync(response, statusCode, "application/json; charset=utf-8", json);
    }

    private static async Task WriteTextAsync(HttpListenerResponse response, int statusCode, string contentType, string text)
    {
        var bytes = Encoding.UTF8.GetBytes(text);
        await WriteBytesAsync(response, statusCode, contentType, bytes);
    }

    private static async Task WriteBytesAsync(HttpListenerResponse response, int statusCode, string contentType, byte[] bytes)
    {
        response.StatusCode = statusCode;
        response.ContentType = contentType;
        response.ContentLength64 = bytes.Length;
        await response.OutputStream.WriteAsync(bytes);
        response.Close();
    }

    private sealed record SchematicSimRequest(
        SchematicDocument? Document,
        string? Analysis,
        double? Start,
        double? Stop,
        double? Step,
        string? Source = null,
        double? GridSize = null,
        bool? ShowGrid = null,
        bool? ShowOp = null,
        string? GridStyle = null,
        bool? LightTheme = null,
        string? ActiveSheetId = null,
        bool? ColorWiresByVoltage = null,
        string? OutNode = null);

    private sealed record SchematicInteractiveShareRequest(
        SchematicDocument? Document,
        string? Analysis = null,
        string? DatasetId = null,
        bool? LightTheme = null,
        string? GridStyle = null,
        string? ActiveSheetId = null,
        bool? ColorWiresByVoltage = null,
        string? Summary = null);

    private sealed record SchematicExportRequest(
        SchematicDocument? Document,
        string? Format,
        string? Analysis = null,
        string? Source = null,
        double? Start = null,
        double? Stop = null,
        double? Step = null,
        bool? IncludeComments = null,
        bool? IncludeProbes = null,
        bool? IncludeOp = null,
        double? GridSize = null,
        bool? ShowGrid = null,
        string? GridStyle = null,
        string? ActiveSheetId = null);

    private sealed record SchematicSaveRequest(
        SchematicDocument? Document,
        string? Author = null,
        string? Description = null);

    private sealed record SchematicLoadRequest(
        string? Content,
        bool? VerifyChecksum = null);

    private sealed record ImportSpiceRequest(
        string? SpiceText,
        string? Name = null);

    private sealed record ImportFlagshipNetlistRequest(
        string? Content,
        bool? VerifyHashes = null);

    private sealed record CameoRunRequest(
        string? Script,
        string? FileName = null,
        long? MaxSteps = null);

    private sealed record ImportSpiceLibraryRequest(
        string? SpiceText,
        string? DefaultCategory = null,
        bool? Overwrite = null,
        bool? DryRun = null);

    private sealed record ImportLibraryJsonRequest(
        string? Content);

    private sealed record CreatePartFromSchematicRequest(
        SchematicDocument? Document,
        string? PartId,
        string? Name,
        string? Category = null,
        string? Description = null);

    private sealed record DeckSimRequest(
        string? Deck,
        string? Analysis,
        string? Source,
        string? OutNode,
        double? Start,
        double? Stop,
        double? Step);

    private sealed record CampaignRequest(
        double? Vdd,
        double? R1,
        double[]? R2Values,
        string? Analysis = null,
        double? CapFarads = null,
        double? StopS = null,
        double? StepS = null);

    private sealed record WaveformSliceRequest(
        string? DatasetId,
        double? XMin = null,
        double? XMax = null,
        int? MaxBuckets = null,
        string[]? Signals = null,
        string[]? Expressions = null);

    private sealed record WaveformMeasureRequest(
        string? DatasetId,
        string? Signal,
        double? CursorAX = null,
        double? CursorBX = null);

    private sealed record WaveformMathRequest(
        string? DatasetId,
        string? Expression,
        double? XMin = null,
        double? XMax = null,
        int? MaxBuckets = null);

    private sealed record WaveformFftRequest(
        string? DatasetId,
        string? Signal,
        string? Window = null,
        double? TStart = null,
        double? TStop = null,
        int? MaxFftPoints = null);

    private sealed record WaveformEyeRequest(
        string? DatasetId,
        string? Signal,
        double? UnitIntervalS = null,
        double? TriggerOffsetS = null,
        int? UiSpan = null,
        int? SamplesPerTrace = null,
        int? MaxTraces = null);

    private sealed record WaveformDigitalRequest(
        string? DatasetId,
        string[]? Signals = null,
        double? ThresholdV = null,
        double? HysteresisV = null);

    private sealed record WaveformEnvelopeRequest(
        string[]? DatasetIds,
        string? Signal,
        int? GridPoints = null);

    private sealed record WaveformExportRequest(
        string? DatasetId,
        string? Format = null,
        bool? IncludeDigital = null,
        double? ThresholdV = null);

    private sealed record SurferWcpRequest(
        string? DatasetId = null,
        string? Host = null,
        int? Port = null,
        string? Command = null,
        ulong? Timestamp = null,
        string[]? Variables = null);

    private sealed record WaveformTimingRequest(
        string? DatasetId,
        string? Signal,
        string? ReferenceSignal = null,
        double? SettlingBandPercent = null);

    private sealed record WaveformDiffRequest(
        string? ReferenceDatasetId,
        string? CurrentDatasetId,
        string? Signal,
        double? AbsTolerance = null,
        double? RelTolerance = null,
        int? MaxPoints = null);

    private sealed record WaveformImportRequest(
        string? Format,
        string? Name = null,
        string? Content = null,
        string? Base64Bytes = null,
        string? AxisUnit = null);

    private sealed record WaveformStreamStartRequest(
        string? Name = null,
        string[]? Signals = null,
        string? AxisName = null,
        string? AxisUnit = null,
        string? Demo = null);

    private sealed record WaveformStreamAppendRequest(
        string? StreamId,
        double[]? Axis,
        Dictionary<string, double[]>? Series,
        bool? Completed = null);

    private sealed record CampaignHistogramRequest(
        string? MetricName = null,
        double[]? Samples = null,
        int? Trials = null,
        double? Vdd = null,
        double? R1 = null,
        double? R2 = null,
        double? RelSigma = null,
        int? Seed = null,
        int? Bins = null,
        double? LowerSpecLimit = null,
        double? UpperSpecLimit = null);

    private sealed record SchematicAutoConnectRequest(
        SchematicDocument? Document,
        string? ActiveSheetId = null,
        string? DroppedInstanceId = null,
        double? PinTouchTolerance = null,
        double? WireTapTolerance = null,
        bool? EnableInlineWireSplit = null,
        bool? MergeExistingNetsOnTouch = null,
        bool? ConnectGroundRolePins = null,
        bool? ConnectSheetPorts = null,
        bool? ConnectAlignedFloatingPins = null,
        double? AlignedFloatingMaxDistance = null,
        string? GridStyle = null);

    private sealed record SchematicGlossRequest(
        SchematicDocument? Document,
        string? ActiveSheetId = null,
        string? GridStyle = null);

    private sealed record AutoTimestepRequest(
        SchematicDocument? Document = null,
        string? Netlist = null);

    private sealed record ExternalImportRequest(
        string? FileName = null,
        string? Content = null);

    private sealed record PowerSoaRequest(
        SchematicDocument? Document = null,
        string? Netlist = null);

    private sealed record LiveStartRequest(
        SchematicDocument? Document = null,
        string? Netlist = null,
        int? Method = null,
        int? Startup = null);

    private sealed record LiveStepRequest(
        string? SessionId = null,
        double? DtS = null,
        int? Steps = null,
        SchematicDocument? Document = null);

    private sealed record LiveEditRequest(
        string? SessionId = null,
        SchematicDocument? Document = null,
        string? Netlist = null);

    private sealed record LiveStopRequest(string? SessionId = null);

    private sealed record LiveCheckpointSaveRequest(
        string? SessionId = null,
        string? Label = null,
        SchematicDocument? Document = null);

    private sealed record LiveCheckpointLoadRequest(
        string? SessionId = null,
        string? SnapshotId = null,
        string? CheckpointJson = null,
        bool? RestoreDocument = null,
        SchematicDocument? Document = null);

    private sealed record LiveResetRequest(
        string? SessionId = null,
        SchematicDocument? Document = null);

    private sealed record LiveSpectrumRequest(
        double[]? Axis = null,
        double[]? Values = null);

    private sealed record SchematicParamSweepRequest(
        SchematicDocument? Document = null,
        string? InstanceId = null,
        string? Parameter = null,
        double? Start = null,
        double? Stop = null,
        int? Steps = null,
        bool? LogScale = null,
        string? AnalysisMode = null,
        string? Signal = null);

    private sealed record SchematicAutoLayoutRequest(
        SchematicDocument? Document = null,
        string? Netlist = null,
        string? Name = null,
        bool? LightTheme = null,
        string? GridStyle = null);

    private sealed record LiveSnapshotRecord(
        string SnapshotId,
        string Label,
        double TimeS,
        string CheckpointJson,
        string Netlist,
        SchematicDocument? Document);

    private sealed record HtmlReportRequest(
        string? CircuitName = null,
        string? Summary = null,
        SchematicDocument? Document = null,
        string? Netlist = null,
        string? DatasetId = null,
        string? FftSignal = null,
        string? FftWindow = null,
        Dictionary<string, double>? OperatingPointVoltages = null,
        List<SpecCheckEntry>? Measurements = null,
        List<TornadoSensitivityEntry>? Tornado = null,
        double? MonteCarloYieldPct = null,
        double? MonteCarloCp = null,
        double? MonteCarloCpk = null,
        List<string>? Notes = null);

    private static PowerAndSoaReport ParsePowerAndSoa(string ledgerJson, SchematicDocument? doc)
    {
        using var jdoc = JsonDocument.Parse(ledgerJson);
        var root = jdoc.RootElement;
        double sourced = root.GetProperty("totalSourcedW").GetDouble();
        double diss = root.GetProperty("totalDissipatedW").GetDouble();
        double react = root.GetProperty("netReactiveW").GetDouble();
        double bal = root.GetProperty("balanceErrorW").GetDouble();
        double eff = root.GetProperty("efficiencyPct").GetDouble();

        var ratingsMap = new Dictionary<string, ComponentRatings>(StringComparer.OrdinalIgnoreCase);
        if (doc is not null)
        {
            foreach (var c in doc.RootSheet.Components)
            {
                if (c.Ratings is not null) ratingsMap[c.InstanceId] = c.Ratings;
            }
        }

        var items = new List<(string, string, double, double, double, double?, double?, double?)>();
        foreach (var el in root.GetProperty("components").EnumerateArray())
        {
            string id = el.GetProperty("id").GetString() ?? "";
            string kind = el.GetProperty("kind").GetString() ?? "";
            double v = el.GetProperty("voltageV").GetDouble();
            double i = el.GetProperty("currentA").GetDouble();
            double p = el.GetProperty("powerW").GetDouble();
            ratingsMap.TryGetValue(id, out var rat);
            items.Add((id, kind, v, i, p, rat?.MaxPowerW, rat?.MaxVoltageV, rat?.MaxCurrentA));
        }

        return EngineeringAnalytics.EvaluateSoa(sourced, diss, react, bal, eff, items);
    }

    private static object ComputeLivePhysicsTelemetry(SchematicDocument? doc, PowerAndSoaReport? powerSoa)
    {
        var compMeta = new Dictionary<string, PlacedComponent>(StringComparer.OrdinalIgnoreCase);
        if (doc is not null)
        {
            foreach (var c in doc.RootSheet.Components) compMeta[c.InstanceId] = c;
            if (doc.SubSheets is not null)
            {
                foreach (var sub in doc.SubSheets)
                {
                    foreach (var c in sub.Components)
                    {
                        compMeta.TryAdd(c.InstanceId, c);
                    }
                }
            }
        }

        double totalStoredEnergyJ = 0.0;
        var components = new Dictionary<string, object>(StringComparer.OrdinalIgnoreCase);
        if (powerSoa is not null)
        {
            foreach (var item in powerSoa.Components)
            {
                double energyJ = 0.0;
                double ledLum = 0.0;
                if (compMeta.TryGetValue(item.Id, out var pc))
                {
                    if (string.Equals(pc.DeviceKindId, "spice.capacitor", StringComparison.OrdinalIgnoreCase))
                    {
                        double capF = pc.Parameters.GetValueOrDefault("farads", 0.0);
                        energyJ = 0.5 * capF * item.VoltageV * item.VoltageV;
                    }
                    else if (string.Equals(pc.DeviceKindId, "spice.inductor", StringComparison.OrdinalIgnoreCase))
                    {
                        double indH = pc.Parameters.GetValueOrDefault("henries", 0.0);
                        energyJ = 0.5 * indH * item.CurrentA * item.CurrentA;
                    }
                    else
                    {
                        var (isLed, _) = SchematicCompiler.DetectLedStyle(pc);
                        if (isLed && item.CurrentA > 1e-4)
                        {
                            ledLum = Math.Clamp(Math.Pow(item.CurrentA / 0.02, 0.55), 0.06, 1.0);
                        }
                    }
                }
                if (!double.IsFinite(energyJ) || energyJ < 0.0) energyJ = 0.0;
                totalStoredEnergyJ += energyJ;
                double tempC = Math.Clamp(25.0 + Math.Abs(item.PowerW) * 65.0, 25.0, 300.0);
                components[item.Id] = new
                {
                    voltage_v = item.VoltageV,
                    current_a = item.CurrentA,
                    power_w = item.PowerW,
                    energy_j = energyJ,
                    temp_c = tempC,
                    led_luminance = ledLum,
                    overstressed = item.Overstressed
                };
            }

            // Map synthesized interactive switch/potentiometer resistor telemetry back to schematic component IDs
            foreach (var (cid, pc) in compMeta)
            {
                if (components.ContainsKey(cid)) continue;
                if (string.Equals(pc.DeviceKindId, "spice.toggle", StringComparison.OrdinalIgnoreCase) ||
                    string.Equals(pc.DeviceKindId, "spice.button", StringComparison.OrdinalIgnoreCase))
                {
                    string prefix = string.Equals(pc.DeviceKindId, "spice.button", StringComparison.OrdinalIgnoreCase)
                        ? "R__btn_"
                        : "R__sw_";
                    var sw = powerSoa.Components.FirstOrDefault(x =>
                        string.Equals(x.Id, $"{prefix}{cid}", StringComparison.OrdinalIgnoreCase));
                    if (sw is not null)
                    {
                        components[cid] = new
                        {
                            voltage_v = sw.VoltageV,
                            current_a = sw.CurrentA,
                            power_w = sw.PowerW,
                            energy_j = 0.0,
                            temp_c = Math.Clamp(25.0 + Math.Abs(sw.PowerW) * 65.0, 25.0, 300.0),
                            led_luminance = 0.0,
                            overstressed = sw.Overstressed
                        };
                    }
                }
                else if (string.Equals(pc.DeviceKindId, "spice.pot", StringComparison.OrdinalIgnoreCase))
                {
                    var pa = powerSoa.Components.FirstOrDefault(x =>
                        string.Equals(x.Id, $"R__pota_{cid}", StringComparison.OrdinalIgnoreCase));
                    var pb = powerSoa.Components.FirstOrDefault(x =>
                        string.Equals(x.Id, $"R__potb_{cid}", StringComparison.OrdinalIgnoreCase));
                    if (pa is not null || pb is not null)
                    {
                        double pw = (pa?.PowerW ?? 0.0) + (pb?.PowerW ?? 0.0);
                        double ia = Math.Abs(pa?.CurrentA ?? 0.0) >= Math.Abs(pb?.CurrentA ?? 0.0)
                            ? (pa?.CurrentA ?? 0.0)
                            : (pb?.CurrentA ?? 0.0);
                        components[cid] = new
                        {
                            voltage_v = (pa?.VoltageV ?? 0.0) + (pb?.VoltageV ?? 0.0),
                            current_a = ia,
                            power_w = pw,
                            energy_j = 0.0,
                            temp_c = Math.Clamp(25.0 + Math.Abs(pw) * 65.0, 25.0, 300.0),
                            led_luminance = 0.0,
                            overstressed = (pa?.Overstressed ?? false) || (pb?.Overstressed ?? false)
                        };
                    }
                }
                else if (string.Equals(pc.DeviceKindId, "spice.spdt", StringComparison.OrdinalIgnoreCase))
                {
                    var ta = powerSoa.Components.FirstOrDefault(x =>
                        string.Equals(x.Id, $"R__spdt_a_{cid}", StringComparison.OrdinalIgnoreCase));
                    var tb = powerSoa.Components.FirstOrDefault(x =>
                        string.Equals(x.Id, $"R__spdt_b_{cid}", StringComparison.OrdinalIgnoreCase));
                    if (ta is not null || tb is not null)
                    {
                        bool throwB = pc.Parameters.GetValueOrDefault("throw", 0.0) >= 0.5;
                        var active = throwB ? (tb ?? ta) : (ta ?? tb);
                        double pw = (ta?.PowerW ?? 0.0) + (tb?.PowerW ?? 0.0);
                        components[cid] = new
                        {
                            voltage_v = active?.VoltageV ?? 0.0,
                            current_a = active?.CurrentA ?? 0.0,
                            power_w = pw,
                            energy_j = 0.0,
                            temp_c = Math.Clamp(25.0 + Math.Abs(pw) * 65.0, 25.0, 300.0),
                            led_luminance = 0.0,
                            overstressed = (ta?.Overstressed ?? false) || (tb?.Overstressed ?? false)
                        };
                    }
                }
                else if (string.Equals(pc.DeviceKindId, "spice.relay", StringComparison.OrdinalIgnoreCase))
                {
                    var rCoil = powerSoa.Components.FirstOrDefault(x =>
                        string.Equals(x.Id, $"R__rly_coil_{cid}", StringComparison.OrdinalIgnoreCase));
                    var lCoil = powerSoa.Components.FirstOrDefault(x =>
                        string.Equals(x.Id, $"L__rly_coil_{cid}", StringComparison.OrdinalIgnoreCase));
                    var sNo = powerSoa.Components.FirstOrDefault(x =>
                        string.Equals(x.Id, $"S__rly_no_{cid}", StringComparison.OrdinalIgnoreCase));
                    var sNc = powerSoa.Components.FirstOrDefault(x =>
                        string.Equals(x.Id, $"S__rly_nc_{cid}", StringComparison.OrdinalIgnoreCase));
                    double coilV = (rCoil?.VoltageV ?? 0.0) + (lCoil?.VoltageV ?? 0.0);
                    double coilI = rCoil?.CurrentA ?? lCoil?.CurrentA ?? 0.0;
                    double coilH = Math.Max(1e-6, pc.Parameters.GetValueOrDefault("coil_henries", 5e-3));
                    double vPull = Math.Max(0.5, pc.Parameters.GetValueOrDefault("v_pull", 3.5));
                    bool energized = Math.Abs(coilV) >= vPull;
                    double energyJ = 0.5 * coilH * coilI * coilI;
                    if (!double.IsFinite(energyJ) || energyJ < 0.0) energyJ = 0.0;
                    totalStoredEnergyJ += energyJ;
                    double pw = (rCoil?.PowerW ?? 0.0) + (lCoil?.PowerW ?? 0.0) + (sNo?.PowerW ?? 0.0) + (sNc?.PowerW ?? 0.0);
                    components[cid] = new
                    {
                        voltage_v = coilV,
                        current_a = coilI,
                        coil_voltage_v = coilV,
                        coil_current_a = coilI,
                        energized,
                        power_w = pw,
                        energy_j = energyJ,
                        temp_c = Math.Clamp(25.0 + Math.Abs(pw) * 65.0, 25.0, 300.0),
                        led_luminance = 0.0,
                        overstressed = (rCoil?.Overstressed ?? false) || (sNo?.Overstressed ?? false) || (sNc?.Overstressed ?? false)
                    };
                }
                else if (string.Equals(pc.DeviceKindId, "spice.sevenseg", StringComparison.OrdinalIgnoreCase))
                {
                    var segNames = new[] { "a", "b", "c", "d", "e", "f", "g" };
                    var segLum = new Dictionary<string, double>(StringComparer.OrdinalIgnoreCase);
                    int mask = 0;
                    double totI = 0.0;
                    double totP = 0.0;
                    bool over = false;
                    for (int si = 0; si < segNames.Length; si++)
                    {
                        string s = segNames[si];
                        var dSeg = powerSoa.Components.FirstOrDefault(x =>
                            string.Equals(x.Id, $"D__7s_{s}_{cid}", StringComparison.OrdinalIgnoreCase));
                        var rSeg = powerSoa.Components.FirstOrDefault(x =>
                            string.Equals(x.Id, $"R__7s_{s}_{cid}", StringComparison.OrdinalIgnoreCase));
                        double curA = dSeg?.CurrentA ?? rSeg?.CurrentA ?? 0.0;
                        double lum = curA > 1e-4 ? Math.Clamp(Math.Pow(curA / 0.015, 0.55), 0.08, 1.0) : 0.0;
                        segLum[s] = lum;
                        if (lum >= 0.25) mask |= (1 << si);
                        totI += Math.Abs(curA);
                        totP += (dSeg?.PowerW ?? 0.0) + (rSeg?.PowerW ?? 0.0);
                        over |= (dSeg?.Overstressed ?? false) || (rSeg?.Overstressed ?? false);
                    }
                    string digit = mask switch
                    {
                        0x3F => "0", 0x06 => "1", 0x5B => "2", 0x4F => "3",
                        0x66 => "4", 0x6D => "5", 0x7D => "6", 0x07 => "7",
                        0x7F => "8", 0x6F => "9", 0x77 => "A", 0x7C => "b",
                        0x39 => "C", 0x5E => "d", 0x79 => "E", 0x71 => "F",
                        _ => ""
                    };
                    components[cid] = new
                    {
                        voltage_v = 0.0,
                        current_a = totI,
                        power_w = totP,
                        energy_j = 0.0,
                        temp_c = Math.Clamp(25.0 + Math.Abs(totP) * 65.0, 25.0, 300.0),
                        led_luminance = segLum.Values.Max(),
                        segments = segLum,
                        digit,
                        overstressed = over
                    };
                }
                else if (string.Equals(pc.DeviceKindId, "spice.fuse", StringComparison.OrdinalIgnoreCase))
                {
                    var rf = powerSoa.Components.FirstOrDefault(x =>
                        string.Equals(x.Id, $"R__fuse_{cid}", StringComparison.OrdinalIgnoreCase));
                    double curA = rf?.CurrentA ?? 0.0;
                    double iRating = Math.Max(1e-4, pc.Parameters.GetValueOrDefault("i_rating_amps", 0.05));
                    bool paramBlown = pc.Parameters.GetValueOrDefault("blown", 0.0) >= 0.5;
                    bool blown = paramBlown || Math.Abs(curA) > iRating;
                    double loadPct = Math.Min(999.0, (Math.Abs(curA) / iRating) * 100.0);
                    double pw = rf?.PowerW ?? 0.0;
                    components[cid] = new
                    {
                        voltage_v = rf?.VoltageV ?? 0.0,
                        current_a = curA,
                        i_rating_a = iRating,
                        blown,
                        load_pct = loadPct,
                        power_w = pw,
                        energy_j = 0.0,
                        temp_c = blown ? 300.0 : Math.Clamp(25.0 + Math.Pow(Math.Abs(curA) / iRating, 2.0) * 140.0, 25.0, 300.0),
                        led_luminance = 0.0,
                        overstressed = blown
                    };
                }
                else if (string.Equals(pc.DeviceKindId, "spice.logic_in", StringComparison.OrdinalIgnoreCase))
                {
                    var vl = powerSoa.Components.FirstOrDefault(x =>
                        string.Equals(x.Id, $"V__lin_{cid}", StringComparison.OrdinalIgnoreCase));
                    int state = pc.Parameters.GetValueOrDefault("state", 0.0) >= 0.5 ? 1 : 0;
                    double vHigh = Math.Max(0.1, pc.Parameters.GetValueOrDefault("v_high", 5.0));
                    double vOut = vl?.VoltageV ?? (state == 1 ? vHigh : 0.0);
                    components[cid] = new
                    {
                        state,
                        v_high = vHigh,
                        v_out = vOut,
                        voltage_v = vOut,
                        current_a = vl?.CurrentA ?? 0.0,
                        power_w = vl?.PowerW ?? 0.0,
                        energy_j = 0.0,
                        temp_c = 25.0,
                        led_luminance = state == 1 ? 1.0 : 0.0,
                        overstressed = false
                    };
                }
                else if (string.Equals(pc.DeviceKindId, "spice.logic_probe", StringComparison.OrdinalIgnoreCase))
                {
                    var rp = powerSoa.Components.FirstOrDefault(x =>
                        string.Equals(x.Id, $"R__lprb_{cid}", StringComparison.OrdinalIgnoreCase));
                    double vIn = rp?.VoltageV ?? 0.0;
                    double vTh = pc.Parameters.GetValueOrDefault("v_th", 2.5);
                    int logic = vIn >= vTh ? 1 : 0;
                    components[cid] = new
                    {
                        v_in = vIn,
                        v_th = vTh,
                        logic,
                        voltage_v = vIn,
                        current_a = rp?.CurrentA ?? 0.0,
                        power_w = rp?.PowerW ?? 0.0,
                        energy_j = 0.0,
                        temp_c = 25.0,
                        led_luminance = logic == 1 ? 1.0 : 0.0,
                        overstressed = false
                    };
                }
                else if (string.Equals(pc.DeviceKindId, "spice.gate", StringComparison.OrdinalIgnoreCase))
                {
                    int gType = (int)Math.Round(pc.Parameters.GetValueOrDefault("gate_type", 0.0));
                    double vdd = Math.Max(0.5, pc.Parameters.GetValueOrDefault("vdd", 5.0));
                    double vTh = pc.Parameters.GetValueOrDefault("v_th", 0.5 * vdd);
                    var ra = powerSoa.Components.FirstOrDefault(x =>
                        string.Equals(x.Id, $"R__gate_a_{cid}", StringComparison.OrdinalIgnoreCase));
                    var rb = powerSoa.Components.FirstOrDefault(x =>
                        string.Equals(x.Id, $"R__gate_b_{cid}", StringComparison.OrdinalIgnoreCase));
                    var bg = powerSoa.Components.FirstOrDefault(x =>
                        string.Equals(x.Id, $"B__gate_{cid}", StringComparison.OrdinalIgnoreCase));
                    double vA = ra?.VoltageV ?? 0.0;
                    double vB = rb?.VoltageV ?? 0.0;
                    bool aHi = vA >= vTh;
                    bool bHi = vB >= vTh;
                    bool expectedY = gType switch
                    {
                        1 => aHi || bHi,
                        2 => !(aHi && bHi),
                        3 => !(aHi || bHi),
                        4 => aHi ^ bHi,
                        5 => !(aHi ^ bHi),
                        6 => !aHi,
                        _ => aHi && bHi
                    };
                    double vY = bg?.VoltageV ?? (expectedY ? vdd : 0.0);
                    bool yHi = vY >= vTh;
                    components[cid] = new
                    {
                        gate_type = gType,
                        a_hi = aHi,
                        b_hi = bHi,
                        y_hi = yHi,
                        v_y = vY,
                        voltage_v = vY,
                        current_a = bg?.CurrentA ?? 0.0,
                        power_w = bg?.PowerW ?? 0.0,
                        energy_j = 0.0,
                        temp_c = 25.0,
                        led_luminance = yHi ? 0.9 : 0.0,
                        overstressed = false
                    };
                }
            }
        }

        return new
        {
            total_stored_energy_j = totalStoredEnergyJ,
            components
        };
    }

    private static (double TimeS, Dictionary<string, double> Signals) ParseCheckpointSummary(string checkpointJson)
    {
        double tPrev = 0.0;
        var sigMap = new Dictionary<string, double>(StringComparer.OrdinalIgnoreCase);
        using var jdoc = JsonDocument.Parse(checkpointJson);
        var root = jdoc.RootElement;
        if (root.TryGetProperty("t_prev", out var tp) && tp.TryGetDouble(out var td))
        {
            tPrev = td;
        }
        if (root.TryGetProperty("signals", out var sigArr) &&
            root.TryGetProperty("x_prev", out var xArr) &&
            sigArr.ValueKind == JsonValueKind.Array &&
            xArr.ValueKind == JsonValueKind.Array)
        {
            int count = Math.Min(sigArr.GetArrayLength(), xArr.GetArrayLength());
            for (int i = 0; i < count; ++i)
            {
                string? sName = sigArr[i].GetString();
                if (!string.IsNullOrWhiteSpace(sName) && xArr[i].TryGetDouble(out var val))
                {
                    sigMap[sName.ToLowerInvariant()] = val;
                }
            }
        }
        return (tPrev, sigMap);
    }

    private static Dictionary<string, double> ComputeNetCurrents(
        SchematicDocument? doc,
        PowerAndSoaReport? powerSoa,
        IReadOnlyDictionary<string, double>? branchCurrents,
        string? activeSheetId)
    {
        var result = new Dictionary<string, double>(StringComparer.OrdinalIgnoreCase);
        if (doc is null) return result;

        var compI = new Dictionary<string, double>(StringComparer.OrdinalIgnoreCase);
        if (branchCurrents is not null)
        {
            foreach (var kv in branchCurrents) compI[kv.Key] = kv.Value;
        }
        if (powerSoa is not null)
        {
            foreach (var c in powerSoa.Components)
            {
                if (double.IsFinite(c.CurrentA)) compI[c.Id] = c.CurrentA;
            }
        }
        if (compI.Count == 0) return result;

        SchematicSheet sheet = doc.RootSheet;
        if (!string.IsNullOrWhiteSpace(activeSheetId) && doc.SubSheets is not null)
        {
            var found = doc.SubSheets.FirstOrDefault(s => string.Equals(s.SheetId, activeSheetId, StringComparison.OrdinalIgnoreCase));
            if (found is not null) sheet = found;
        }

        foreach (var net in sheet.Nets)
        {
            double dominant = 0.0;
            foreach (var pin in net.ConnectedPins)
            {
                if (compI.TryGetValue(pin.InstanceId, out var cur) && Math.Abs(cur) > Math.Abs(dominant))
                {
                    // Pin 1 / p / a / d / c carries +I into component; pin 2 / n / k / s / e carries -I
                    string pn = (pin.PinName ?? "").Trim().ToLowerInvariant();
                    double sign = pn is "n" or "2" or "k" or "s" or "e" or "out" ? -1.0 : 1.0;
                    dominant = cur * sign;
                }
            }
            if (Math.Abs(dominant) > 1e-12)
            {
                result[net.NetName] = dominant;
            }
        }
        return result;
    }

    private sealed record PartWizardHttpRequest(
        string? DeviceFamily = null,
        string? ModelName = null,
        Dictionary<string, double>? DatasheetParams = null);

    private sealed record ModelCompareItemDto(string? ModelName = null, string? SpiceCard = null);

    private sealed record ModelCompareHttpRequest(
        string? DeviceFamily = null,
        List<ModelCompareItemDto>? Models = null);

    private sealed record McuBuckHttpRequest(
        double? VinVolts = null,
        double? TargetVoutVolts = null,
        double? InductanceH = null,
        double? CapacitanceF = null,
        double? LoadResistanceOhms = null,
        double? SampleRateHz = null,
        double? Kp = null,
        double? Ki = null,
        double? Kd = null,
        double? DurationS = null,
        double? LoadStepTimeS = null,
        double? LoadStepResistanceOhms = null);

    private sealed record ToleranceBandHttpRequest(
        SchematicDocument? Document = null,
        string? Signal = null,
        double? ToleranceFraction = null,
        int? Corners = null,
        int? Seed = null,
        double? StepS = null,
        double? StopS = null);

    private sealed record PreflightHttpRequest(
        SchematicDocument? Document = null,
        int? NodeCount = null,
        int? ElementCount = null,
        double? StepS = null,
        double? StopS = null);

    private sealed record VerifyCatalogHttpRequest(
        string? Category = null,
        bool? CheckLive = null,
        bool? CheckNgspice = null,
        int? MaxCircuits = null);

    private sealed record SchematicBodeLiveRequest(
        SchematicDocument? Document = null,
        string? Signal = null,
        double? FStart = null,
        double? FStop = null,
        int? PointsPerDec = null);

    private sealed record SchematicCurveTracerRequest(
        SchematicDocument? Document = null,
        string? TargetDeviceId = null,
        bool? UseIsolatedBench = null,
        string? PrimarySourceId = null,
        double? PrimaryStart = null,
        double? PrimaryStop = null,
        int? PrimaryPoints = null,
        string? StepSourceId = null,
        double? StepStart = null,
        double? StepStop = null,
        int? StepCount = null);

    private sealed record SchematicMonteCarloRequest(
        SchematicDocument? Document = null,
        string? AnalysisMode = null,
        string? Signal = null,
        string? Metric = null,
        int? Runs = null,
        double? TolerancePct = null,
        int? Seed = null,
        double? LowerSpec = null,
        double? UpperSpec = null,
        double? StopTimeSeconds = null,
        double? MaxStepSeconds = null,
        double? StartFreqHz = null,
        double? StopFreqHz = null);

    private sealed record SchematicRfVnaRequest(
        SchematicDocument? Document = null,
        double? FStartHz = null,
        double? FStopHz = null,
        int? NumPoints = null,
        bool? LogSweep = null,
        double? Z0Ohms = null);

    private sealed record SchematicHbRequest(
        SchematicDocument? Document = null,
        double? FundamentalHz = null,
        int? Harmonics = null,
        string? OutSignal = null);

    private sealed record ModelPackVerifyRequest(
        string? PackDir = null,
        string? TrustedPubkeyHex = null);
}
