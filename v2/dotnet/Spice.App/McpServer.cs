using System.Globalization;
using System.Text.Json;
using System.Text.Json.Nodes;
using Spice.Ir;
using Spice.Schematic;
using Spice.Sdk;

namespace Spice.App;

/// <summary>
/// Clean-room Model Context Protocol (MCP) JSON-RPC 2.0 server over stdio (and testable in-process)
/// exposing live Spice V2 C++26 simulation, schematic editing, LTspice/KiCad importing,
/// FFT/SOA/Power analytics, and HTML engineering report generation to AI agents.
/// </summary>
public sealed class SpiceMcpServer : IDisposable
{
    private static readonly JsonSerializerOptions JsonOpts = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        WriteIndented = false
    };

    private readonly NativeCppBackend _backend;
    private readonly ComponentLibraryStore _library;
    private readonly WaveformDatasetStore _waveforms = new(capacity: 8);
    private SchematicDocument? _activeDoc;
    private string? _activeNetlist;
    private ResultManifestIr? _lastResult;
    private WaveformDataset? _lastDataset;
    private NativeLiveSession? _liveSession;
    private PowerAndSoaReport? _lastPowerSoa;

    public SpiceMcpServer(bool enableAudits = false)
    {
        _backend = new NativeCppBackend(enableAudits: enableAudits);
        _library = new ComponentLibraryStore(ComponentLibraryStore.GetDefaultLibraryPath());
    }

    public async Task RunStdioAsync(TextReader input, TextWriter output, CancellationToken ct = default)
    {
        while (!ct.IsCancellationRequested)
        {
            string? line = await input.ReadLineAsync(ct);
            if (line is null) break;
            if (string.IsNullOrWhiteSpace(line)) continue;

            string? response = await HandleRequestJsonAsync(line);
            if (response is not null)
            {
                await output.WriteLineAsync(response);
                await output.FlushAsync(ct);
            }
        }
    }

    /// <summary>
    /// Processes a single JSON-RPC 2.0 MCP request line and returns the serialized JSON-RPC response
    /// (or <c>null</c> for JSON-RPC notifications without an <c>id</c>).
    /// </summary>
    public async Task<string?> HandleRequestJsonAsync(string requestJson)
    {
        JsonNode? idNode = null;
        try
        {
            var root = JsonNode.Parse(requestJson)?.AsObject();
            if (root is null)
            {
                return SerializeError(null, -32700, "Invalid JSON payload.");
            }
            idNode = root["id"]?.DeepClone();
            string method = root["method"]?.GetValue<string>() ?? "";
            var @params = root["params"] as JsonObject ?? new JsonObject();

            if (method == "notifications/initialized")
            {
                return null;
            }
            if (method == "ping")
            {
                return SerializeResult(idNode, new JsonObject());
            }
            if (method == "initialize")
            {
                var init = new JsonObject
                {
                    ["protocolVersion"] = "2024-11-05",
                    ["serverInfo"] = new JsonObject
                    {
                        ["name"] = "spice-v2-mcp",
                        ["version"] = "2.2.0"
                    },
                    ["capabilities"] = new JsonObject
                    {
                        ["tools"] = new JsonObject()
                    }
                };
                return SerializeResult(idNode, init);
            }
            if (method == "tools/list")
            {
                return SerializeResult(idNode, new JsonObject { ["tools"] = BuildToolList() });
            }
            if (method == "tools/call")
            {
                string toolName = @params["name"]?.GetValue<string>() ?? "";
                var args = @params["arguments"] as JsonObject ?? new JsonObject();
                var toolPayload = await DispatchToolAsync(toolName, args);
                var resultObj = new JsonObject
                {
                    ["content"] = new JsonArray
                    {
                        new JsonObject
                        {
                            ["type"] = "text",
                            ["text"] = toolPayload.ToJsonString(JsonOpts)
                        }
                    },
                    ["structuredContent"] = toolPayload,
                    ["isError"] = false
                };
                return SerializeResult(idNode, resultObj);
            }

            return SerializeError(idNode, -32601, $"Unknown MCP method '{method}'.");
        }
        catch (Exception ex)
        {
            if (idNode is null) return null;
            return SerializeResult(idNode, new JsonObject
            {
                ["content"] = new JsonArray
                {
                    new JsonObject { ["type"] = "text", ["text"] = ex.Message }
                },
                ["isError"] = true
            });
        }
    }

    private async Task<JsonNode> DispatchToolAsync(string toolName, JsonObject args)
    {
        switch (toolName)
        {
            case "open_circuit":
                return HandleOpenCircuit(args);
            case "import_schematic":
                return HandleImportSchematic(args);
            case "get_circuit":
                return HandleGetCircuit();
            case "set_param":
                return HandleSetParam(args);
            case "bypass_part":
                return HandleBypassPart(args);
            case "auto_timestep":
                return HandleAutoTimestep(args);
            case "run_analysis":
                return await HandleRunAnalysisAsync(args);
            case "live_start":
                return HandleLiveStart(args);
            case "live_step":
                return HandleLiveStep(args);
            case "live_edit":
                return HandleLiveEdit(args);
            case "get_measurements":
                return HandleGetMeasurements(args);
            case "get_fft":
                return HandleGetFft(args);
            case "get_power_and_soa":
                return HandleGetPowerAndSoa();
            case "generate_report":
                return HandleGenerateReport(args);
            case "list_examples":
                return HandleListExamples(args);
            case "open_example":
                return HandleOpenExample(args);
            case "part_wizard":
                return HandlePartWizard(args);
            case "model_compare":
                return await HandleModelCompareAsync(args);
            case "simulate_mcu":
                return HandleSimulateMcu(args);
            case "verify_catalog":
                return await HandleVerifyCatalogAsync(args);
            default:
                throw new InvalidOperationException($"Unknown Spice V2 MCP tool '{toolName}'.");
        }
    }

    private JsonNode HandleOpenCircuit(JsonObject args)
    {
        string? netlist = args["netlist"]?.GetValue<string>();
        string? path = args["path"]?.GetValue<string>();
        string? schematicJson = args["schematicJson"]?.GetValue<string>();

        if (!string.IsNullOrWhiteSpace(path))
        {
            string ext = Path.GetExtension(path).ToLowerInvariant();
            string content = File.ReadAllText(path);
            if (ext is ".asc" or ".kicad_sch")
            {
                var imported = ExternalSchematicImporters.ImportAuto(path, content);
                _activeDoc = imported.Document;
                _activeNetlist = SchematicCompiler.ExportSpiceNetlist(_activeDoc, AnalysisKind.OperatingPoint, library: _library);
                return JsonSerializer.SerializeToNode(new
                {
                    status = "ok",
                    format = imported.SourceFormat,
                    name = _activeDoc.Name,
                    components = _activeDoc.RootSheet.Components.Count,
                    nets = _activeDoc.RootSheet.Nets.Count
                }, JsonOpts)!;
            }
            if (ext == ".json" || content.TrimStart().StartsWith('{'))
            {
                schematicJson = content;
            }
            else
            {
                netlist = content;
            }
        }

        if (!string.IsNullOrWhiteSpace(schematicJson))
        {
            _activeDoc = SchematicCompiler.DeserializeJson(schematicJson);
            _activeNetlist = SchematicCompiler.ExportSpiceNetlist(_activeDoc, AnalysisKind.OperatingPoint, library: _library);
            return JsonSerializer.SerializeToNode(new
            {
                status = "ok",
                format = "spice.schematic.v2",
                name = _activeDoc.Name,
                components = _activeDoc.RootSheet.Components.Count,
                nets = _activeDoc.RootSheet.Nets.Count
            }, JsonOpts)!;
        }

        if (!string.IsNullOrWhiteSpace(netlist))
        {
            _activeDoc = null;
            _activeNetlist = netlist;
            return JsonSerializer.SerializeToNode(new
            {
                status = "ok",
                format = "spice.netlist",
                lineCount = netlist.Split('\n').Length
            }, JsonOpts)!;
        }

        throw new ArgumentException("open_circuit requires 'netlist', 'schematicJson', or 'path'.");
    }

    private JsonNode HandleImportSchematic(JsonObject args)
    {
        string fileName = args["fileName"]?.GetValue<string>() ?? "";
        string? content = args["content"]?.GetValue<string>();
        string? path = args["path"]?.GetValue<string>();

        if (string.IsNullOrWhiteSpace(content) && !string.IsNullOrWhiteSpace(path))
        {
            content = File.ReadAllText(path);
            if (string.IsNullOrWhiteSpace(fileName)) fileName = Path.GetFileName(path);
        }
        if (string.IsNullOrWhiteSpace(content))
            throw new ArgumentException("import_schematic requires 'content' or 'path'.");

        var res = ExternalSchematicImporters.ImportAuto(fileName, content);
        _activeDoc = res.Document;
        _activeNetlist = SchematicCompiler.ExportSpiceNetlist(_activeDoc, AnalysisKind.OperatingPoint, library: _library);
        return JsonSerializer.SerializeToNode(new
        {
            res.SourceFormat,
            name = res.Document.Name,
            res.MappedComponentCount,
            res.NetCount,
            res.DirectiveCount,
            res.UnmappedSymbols,
            res.Warnings
        }, JsonOpts)!;
    }

    private JsonNode HandleGetCircuit()
    {
        string netlist = ResolveCurrentNetlist();
        return JsonSerializer.SerializeToNode(new
        {
            hasSchematic = _activeDoc is not null,
            name = _activeDoc?.Name ?? "Netlist",
            components = _activeDoc?.RootSheet.Components.Select(c => new
            {
                c.InstanceId,
                c.DeviceKindId,
                c.Parameters,
                bypassMode = c.BypassMode ?? "normal",
                c.Ratings
            }),
            nets = _activeDoc?.RootSheet.Nets.Select(n => new { n.NetName, pinCount = n.ConnectedPins.Count }),
            netlist
        }, JsonOpts)!;
    }

    private JsonNode HandleSetParam(JsonObject args)
    {
        if (_activeDoc is null)
            throw new InvalidOperationException("No SchematicDocument is open. Open or import a schematic first.");
        string id = args["id"]?.GetValue<string>() ?? throw new ArgumentException("'id' is required.");
        string key = args["key"]?.GetValue<string>() ?? throw new ArgumentException("'key' is required.");
        double value = args["value"]?.GetValue<double>() ?? throw new ArgumentException("Numeric 'value' is required.");

        var updatedComps = new List<PlacedComponent>(_activeDoc.RootSheet.Components.Count);
        bool found = false;
        foreach (var c in _activeDoc.RootSheet.Components)
        {
            if (string.Equals(c.InstanceId, id, StringComparison.OrdinalIgnoreCase))
            {
                found = true;
                var prms = new Dictionary<string, double>(c.Parameters, StringComparer.OrdinalIgnoreCase)
                {
                    [key] = value
                };
                updatedComps.Add(c with { Parameters = prms });
            }
            else
            {
                updatedComps.Add(c);
            }
        }
        if (!found) throw new KeyNotFoundException($"Component '{id}' not found on active schematic.");

        _activeDoc = _activeDoc with { RootSheet = _activeDoc.RootSheet with { Components = updatedComps } };
        _activeNetlist = SchematicCompiler.ExportSpiceNetlist(_activeDoc, AnalysisKind.OperatingPoint, library: _library);

        LiveHotSwapInfo? hotSwap = null;
        if (_liveSession is not null)
        {
            hotSwap = _liveSession.UpdateNetlist(_activeNetlist);
        }
        return JsonSerializer.SerializeToNode(new { status = "ok", id, key, value, hotSwap }, JsonOpts)!;
    }

    private JsonNode HandleBypassPart(JsonObject args)
    {
        if (_activeDoc is null)
            throw new InvalidOperationException("No SchematicDocument is open.");
        string id = args["id"]?.GetValue<string>() ?? throw new ArgumentException("'id' is required.");
        string mode = (args["mode"]?.GetValue<string>() ?? "open").Trim().ToLowerInvariant();
        if (mode is not ("normal" or "open" or "short"))
            throw new ArgumentException("mode must be 'normal', 'open', or 'short'.");

        var updatedComps = new List<PlacedComponent>(_activeDoc.RootSheet.Components.Count);
        bool found = false;
        foreach (var c in _activeDoc.RootSheet.Components)
        {
            if (string.Equals(c.InstanceId, id, StringComparison.OrdinalIgnoreCase))
            {
                found = true;
                updatedComps.Add(c with { BypassMode = mode == "normal" ? null : mode });
            }
            else updatedComps.Add(c);
        }
        if (!found) throw new KeyNotFoundException($"Component '{id}' not found on active schematic.");

        _activeDoc = _activeDoc with { RootSheet = _activeDoc.RootSheet with { Components = updatedComps } };
        _activeNetlist = SchematicCompiler.ExportSpiceNetlist(_activeDoc, AnalysisKind.OperatingPoint, library: _library);

        LiveHotSwapInfo? hotSwap = null;
        if (_liveSession is not null) hotSwap = _liveSession.UpdateNetlist(_activeNetlist);
        return JsonSerializer.SerializeToNode(new { status = "ok", id, mode, hotSwap }, JsonOpts)!;
    }

    private JsonNode HandleAutoTimestep(JsonObject args)
    {
        string netlist = args["netlist"]?.GetValue<string>() ?? ResolveCurrentNetlist();
        var rec = _backend.RecommendAutoTimestep(netlist);
        return JsonSerializer.SerializeToNode(rec, JsonOpts)!;
    }

    private async Task<JsonNode> HandleRunAnalysisAsync(JsonObject args)
    {
        string kindStr = (args["analysis"]?.GetValue<string>() ?? "op").Trim().ToLowerInvariant();
        string netlist = args["netlist"]?.GetValue<string>() ?? ResolveCurrentNetlist();

        var kind = kindStr switch
        {
            "op" => AnalysisKind.OperatingPoint,
            "dc" => AnalysisKind.DcSweep,
            "ac" => AnalysisKind.Ac,
            "tran" or "transient" => AnalysisKind.Transient,
            "noise" => AnalysisKind.Noise,
            "hb" => AnalysisKind.HarmonicBalance,
            "pss" => AnalysisKind.PeriodicSteadyState,
            _ => throw new ArgumentException($"Unsupported analysis '{kindStr}'.")
        };

        var numOpts = new Dictionary<string, double>(StringComparer.OrdinalIgnoreCase);
        if (args["stepS"] is not null) numOpts["step_s"] = args["stepS"]!.GetValue<double>();
        if (args["stopS"] is not null) numOpts["stop_s"] = args["stopS"]!.GetValue<double>();
        if (args["start"] is not null) numOpts["start"] = args["start"]!.GetValue<double>();
        if (args["stop"] is not null) numOpts["stop"] = args["stop"]!.GetValue<double>();
        if (args["step"] is not null) numOpts["step"] = args["step"]!.GetValue<double>();
        if (args["fstart"] is not null) numOpts["fstart_hz"] = args["fstart"]!.GetValue<double>();
        if (args["fstop"] is not null) numOpts["fstop_hz"] = args["fstop"]!.GetValue<double>();
        if (args["pointsPerDecade"] is not null) numOpts["points_per_decade"] = args["pointsPerDecade"]!.GetValue<double>();

        if (kind == AnalysisKind.Transient && (!numOpts.ContainsKey("step_s") || !numOpts.ContainsKey("stop_s")))
        {
            var auto = _backend.RecommendAutoTimestep(netlist);
            numOpts.TryAdd("step_s", auto.StepS);
            numOpts.TryAdd("stop_s", auto.StopS);
        }

        var deckOpts = new SpiceDeckExecutionOptions(
            SweepSourceId: args["source"]?.GetValue<string>(),
            NoiseOutPositive: args["outP"]?.GetValue<string>(),
            NoiseInputSourceId: args["inputSource"]?.GetValue<string>(),
            NumericOptions: numOpts);

        _lastResult = await _backend.RunSpiceDeckAsync("mcp_run", netlist, kind, deckOpts);
        _lastDataset = _waveforms.Store(_lastResult);

        return JsonSerializer.SerializeToNode(new
        {
            status = _lastResult.Status.ToString(),
            analysis = kind.ToString(),
            signalCount = _lastResult.Signals.Count,
            sampleCount = _lastDataset.Axis.Length,
            signals = _lastResult.Signals.Select(s => s.Id).ToArray()
        }, JsonOpts)!;
    }

    private JsonNode HandleLiveStart(JsonObject args)
    {
        string netlist = args["netlist"]?.GetValue<string>() ?? ResolveCurrentNetlist();
        _liveSession?.Dispose();
        int method = args["method"]?.GetValue<int>() ?? 1;
        int startup = args["startup"]?.GetValue<int>() ?? 0;
        _liveSession = _backend.CreateLiveSession(netlist, method: method, startup: startup);
        _lastPowerSoa = ParseAndAuditLedger(_liveSession.GetPowerLedgerJson());
        return JsonSerializer.SerializeToNode(new
        {
            status = "running",
            powerAndSoa = _lastPowerSoa
        }, JsonOpts)!;
    }

    private JsonNode HandleLiveStep(JsonObject args)
    {
        if (_liveSession is null)
            throw new InvalidOperationException("No live session is active. Call live_start first.");
        double dtS = args["dtS"]?.GetValue<double>() ?? 1e-5;
        int steps = args["steps"]?.GetValue<int>() ?? 20;

        _lastResult = _liveSession.Step(dtS, steps, "mcp_live");
        _lastDataset = _waveforms.Store(_lastResult);
        _lastPowerSoa = ParseAndAuditLedger(_liveSession.GetPowerLedgerJson());

        var latest = new Dictionary<string, double>(StringComparer.OrdinalIgnoreCase);
        if (_lastResult.RealData is not null && _lastResult.RealData.AxisValues.Count > 0)
        {
            int lastIdx = _lastResult.RealData.AxisValues.Count - 1;
            foreach (var kv in _lastResult.RealData.SignalValues)
            {
                if (lastIdx < kv.Value.Count) latest[kv.Key] = kv.Value[lastIdx];
            }
        }

        return JsonSerializer.SerializeToNode(new
        {
            currentTimeS = _lastDataset.Axis.Length > 0 ? _lastDataset.Axis[^1] : 0.0,
            sampleCount = _lastDataset.Axis.Length,
            latestSignals = latest,
            powerAndSoa = _lastPowerSoa
        }, JsonOpts)!;
    }

    private JsonNode HandleLiveEdit(JsonObject args)
    {
        if (_liveSession is null)
            throw new InvalidOperationException("No live session is active. Call live_start first.");
        string netlist = args["netlist"]?.GetValue<string>() ?? ResolveCurrentNetlist();
        _activeNetlist = netlist;
        var swap = _liveSession.UpdateNetlist(netlist);
        return JsonSerializer.SerializeToNode(new
        {
            status = "swapped",
            swap.PreservedNodes,
            swap.PreservedBranches
        }, JsonOpts)!;
    }

    private JsonNode HandleGetMeasurements(JsonObject args)
    {
        if (_lastDataset is null)
            throw new InvalidOperationException("No simulation result available. Call run_analysis or live_step first.");
        var reqNames = args["names"] is JsonArray arr
            ? arr.Select(n => n?.GetValue<string>() ?? "").Where(s => !string.IsNullOrWhiteSpace(s)).ToArray()
            : _lastDataset.Series.Keys.ToArray();

        var summary = new Dictionary<string, object>(StringComparer.OrdinalIgnoreCase);
        foreach (var name in reqNames)
        {
            if (!_lastDataset.Series.TryGetValue(name, out var vals) || vals.Length == 0) continue;
            double min = double.PositiveInfinity, max = double.NegativeInfinity, sum = 0.0, sumSq = 0.0;
            for (int i = 0; i < vals.Length; ++i)
            {
                double v = vals[i];
                if (v < min) min = v;
                if (v > max) max = v;
                sum += v;
                sumSq += v * v;
            }
            summary[name] = new
            {
                min,
                max,
                peakToPeak = max - min,
                mean = sum / vals.Length,
                rms = Math.Sqrt(sumSq / vals.Length),
                final = vals[^1]
            };
        }
        return JsonSerializer.SerializeToNode(summary, JsonOpts)!;
    }

    private JsonNode HandleGetFft(JsonObject args)
    {
        if (_lastDataset is null)
            throw new InvalidOperationException("No transient dataset available. Run a transient analysis first.");
        string expr = args["signal"]?.GetValue<string>() ?? _lastDataset.Series.Keys.FirstOrDefault()
            ?? throw new InvalidOperationException("Dataset has no signals.");
        string window = args["window"]?.GetValue<string>() ?? "hann";
        var fft = WaveformSessionEngine.ComputeFftSpectrum(_lastDataset, expr, window);
        return JsonSerializer.SerializeToNode(new
        {
            fft.Expression,
            fft.Window,
            fft.FftSize,
            fft.SampleRateHz,
            fft.FundamentalHz,
            fft.FundamentalPeak,
            fft.FundamentalDb,
            fft.ThdPercent,
            fft.ThdDb,
            fft.SnrDb,
            fft.SinadDb,
            fft.SfdrDb,
            fft.EnobBits,
            fft.NoiseFloorDb,
            fft.Harmonics
        }, JsonOpts)!;
    }

    private JsonNode HandleGetPowerAndSoa()
    {
        if (_lastPowerSoa is not null)
        {
            return JsonSerializer.SerializeToNode(_lastPowerSoa, JsonOpts)!;
        }
        string netlist = ResolveCurrentNetlist();
        using var tmp = _backend.CreateLiveSession(netlist);
        _lastPowerSoa = ParseAndAuditLedger(tmp.GetPowerLedgerJson());
        return JsonSerializer.SerializeToNode(_lastPowerSoa, JsonOpts)!;
    }

    private JsonNode HandleGenerateReport(JsonObject args)
    {
        string name = args["title"]?.GetValue<string>() ?? _activeDoc?.Name ?? "Spice V2 Circuit";
        string? outputPath = args["outputPath"]?.GetValue<string>();

        Dictionary<string, double>? opMap = null;
        if (_lastDataset is not null && _lastDataset.Axis.Length > 0)
        {
            opMap = new Dictionary<string, double>(StringComparer.OrdinalIgnoreCase);
            foreach (var kv in _lastDataset.Series)
            {
                if (kv.Value.Length > 0) opMap[kv.Key] = kv.Value[^1];
            }
        }

        if (_lastPowerSoa is null && !string.IsNullOrWhiteSpace(_activeNetlist))
        {
            using var tmp = _backend.CreateLiveSession(_activeNetlist);
            _lastPowerSoa = ParseAndAuditLedger(tmp.GetPowerLedgerJson());
        }

        var specs = new List<SpecCheckEntry>();
        if (args["specs"] is JsonArray sArr)
        {
            foreach (var item in sArr)
            {
                if (item is not JsonObject so) continue;
                specs.Add(new SpecCheckEntry(
                    so["name"]?.GetValue<string>() ?? "Spec",
                    so["measured"]?.GetValue<double>() ?? 0.0,
                    so["unit"]?.GetValue<string>() ?? "",
                    so["min"]?.GetValue<double>(),
                    so["max"]?.GetValue<double>()));
            }
        }

        var html = EngineeringAnalytics.GenerateEngineeringReportHtml(new EngineeringReportRequest(
            CircuitName: name,
            Summary: args["summary"]?.GetValue<string>(),
            OperatingPointVoltages: opMap,
            PowerAndSoa: _lastPowerSoa,
            Measurements: specs.Count > 0 ? specs : null));

        if (!string.IsNullOrWhiteSpace(outputPath))
        {
            File.WriteAllText(outputPath, html);
            return JsonSerializer.SerializeToNode(new { status = "written", outputPath, bytes = html.Length }, JsonOpts)!;
        }
        return JsonSerializer.SerializeToNode(new { status = "ok", htmlBytes = html.Length, html }, JsonOpts)!;
    }

    private JsonNode HandleListExamples(JsonObject args)
    {
        string? category = args["category"]?.GetValue<string>();
        string? search = args["search"]?.GetValue<string>();
        var items = CuratedExampleCatalog.Query(category, search);
        return JsonSerializer.SerializeToNode(new
        {
            totalCount = items.Count,
            catalogTotal = CuratedExampleCatalog.All.Count,
            categories = CuratedExampleCatalog.Categories,
            categoryCounts = CuratedExampleCatalog.CategoryCounts,
            examples = items.Select(e => new { e.Id, e.Category, e.Family, e.Name, e.Description, e.Notes, analysis = e.Analysis.ToString() })
        }, JsonOpts)!;
    }

    private JsonNode HandleOpenExample(JsonObject args)
    {
        string id = args["id"]?.GetValue<string>() ?? throw new ArgumentException("'id' is required.");
        var ex = CuratedExampleCatalog.FindById(id) ?? throw new KeyNotFoundException($"Example '{id}' not found.");
        _activeDoc = null;
        _activeNetlist = ex.Netlist;
        return JsonSerializer.SerializeToNode(new
        {
            status = "ok",
            ex.Id,
            ex.Category,
            ex.Family,
            ex.Name,
            ex.Description,
            ex.Notes,
            analysis = ex.Analysis.ToString(),
            netlist = ex.Netlist
        }, JsonOpts)!;
    }

    private static JsonNode HandlePartWizard(JsonObject args)
    {
        string family = args["family"]?.GetValue<string>() ?? "diode";
        string modelName = args["modelName"]?.GetValue<string>() ?? $"WIZ_{family.ToUpperInvariant()}";
        var prms = new Dictionary<string, double>(StringComparer.OrdinalIgnoreCase);
        if (args["params"] is JsonObject pObj)
        {
            foreach (var kv in pObj)
            {
                if (kv.Value is not null) prms[kv.Key] = kv.Value.GetValue<double>();
            }
        }
        var res = PartWizard.Synthesize(new PartWizardRequest(family, modelName, prms));
        return JsonSerializer.SerializeToNode(res, JsonOpts)!;
    }

    private async Task<JsonNode> HandleModelCompareAsync(JsonObject args)
    {
        string family = args["family"]?.GetValue<string>() ?? "diode";
        var list = new List<(string ModelName, string SpiceCard)>();
        if (args["models"] is JsonArray arr)
        {
            foreach (var item in arr)
            {
                if (item is JsonObject mo)
                {
                    list.Add((mo["modelName"]?.GetValue<string>() ?? "M", mo["spiceCard"]?.GetValue<string>() ?? ""));
                }
            }
        }
        var res = await ModelCompareEngine.CompareAsync(_backend, family, list);
        return JsonSerializer.SerializeToNode(res, JsonOpts)!;
    }

    private JsonNode HandleSimulateMcu(JsonObject args)
    {
        var cfg = new LiveMcuBuckConfig(
            VinVolts: args["vinVolts"]?.GetValue<double>() ?? 12.0,
            TargetVoutVolts: args["targetVoutVolts"]?.GetValue<double>() ?? 5.0,
            InductanceH: args["inductanceH"]?.GetValue<double>() ?? 100e-6,
            CapacitanceF: args["capacitanceF"]?.GetValue<double>() ?? 47e-6,
            LoadResistanceOhms: args["loadResistanceOhms"]?.GetValue<double>() ?? 10.0,
            SampleRateHz: args["sampleRateHz"]?.GetValue<double>() ?? 20_000.0,
            Kp: args["kp"]?.GetValue<double>() ?? 0.06,
            Ki: args["ki"]?.GetValue<double>() ?? 140.0,
            Kd: args["kd"]?.GetValue<double>() ?? 3.0e-5,
            DurationS: args["durationS"]?.GetValue<double>() ?? 6e-3);
        var res = LiveMcuCosimEngine.RunDigitalBuck(_backend, cfg);
        return JsonSerializer.SerializeToNode(new
        {
            res.FinalVoutVolts,
            res.FinalDutyPercent,
            res.SteadyStateErrorMv,
            res.OvershootPercent,
            res.SettlingTimeMs,
            res.ControllerSummary,
            sampleCount = res.TimeS.Length
        }, JsonOpts)!;
    }

    private async Task<JsonNode> HandleVerifyCatalogAsync(JsonObject args)
    {
        string? category = args["category"]?.GetValue<string>();
        bool checkLive = args["checkLive"]?.GetValue<bool>() ?? true;
        bool checkNgspice = args["checkNgspice"]?.GetValue<bool>() ?? false;
        int maxCircuits = args["maxCircuits"]?.GetValue<int>() ?? 0;
        var summary = await CircuitVerificationRunner.RunAsync(_backend, category, checkLive, checkNgspice, maxCircuits);
        return JsonSerializer.SerializeToNode(new
        {
            summary.TotalCircuits,
            summary.PassedCircuits,
            summary.FailedCircuits,
            summary.LiveChecksPassed,
            summary.LiveChecksTotal,
            summary.NgspiceChecksPassed,
            summary.NgspiceChecksTotal,
            summary.TotalElapsedMs,
            failures = summary.Items.Where(i => !i.Passed).ToArray()
        }, JsonOpts)!;
    }

    private PowerAndSoaReport ParseAndAuditLedger(string ledgerJson)
    {
        using var doc = JsonDocument.Parse(ledgerJson);
        var root = doc.RootElement;
        double sourced = root.GetProperty("totalSourcedW").GetDouble();
        double diss = root.GetProperty("totalDissipatedW").GetDouble();
        double react = root.GetProperty("netReactiveW").GetDouble();
        double bal = root.GetProperty("balanceErrorW").GetDouble();
        double eff = root.GetProperty("efficiencyPct").GetDouble();

        var ratingsMap = new Dictionary<string, ComponentRatings>(StringComparer.OrdinalIgnoreCase);
        if (_activeDoc is not null)
        {
            foreach (var c in _activeDoc.RootSheet.Components)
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

    private string ResolveCurrentNetlist()
    {
        if (!string.IsNullOrWhiteSpace(_activeNetlist)) return _activeNetlist;
        if (_activeDoc is not null)
        {
            _activeNetlist = SchematicCompiler.ExportSpiceNetlist(_activeDoc, AnalysisKind.OperatingPoint, library: _library);
            return _activeNetlist;
        }
        throw new InvalidOperationException("No circuit is currently loaded. Call open_circuit or import_schematic first.");
    }

    private static JsonArray BuildToolList()
    {
        static JsonObject Tool(string name, string desc, JsonObject props, params string[] req)
        {
            var reqArr = new JsonArray();
            foreach (var r in req) reqArr.Add(r);
            return new JsonObject
            {
                ["name"] = name,
                ["description"] = desc,
                ["inputSchema"] = new JsonObject
                {
                    ["type"] = "object",
                    ["properties"] = props,
                    ["required"] = reqArr
                }
            };
        }

        return new JsonArray
        {
            Tool("open_circuit", "Load a SPICE netlist, .spice.json, .asc, .kicad_sch, or .esch file into the active MCP session.",
                new JsonObject { ["netlist"] = new JsonObject { ["type"] = "string" }, ["path"] = new JsonObject { ["type"] = "string" }, ["schematicJson"] = new JsonObject { ["type"] = "string" } }),
            Tool("import_schematic", "Import an LTspice (.asc), KiCad (.kicad_sch), or EasyEDA Pro (.esch) schematic into a native Spice V2 document.",
                new JsonObject { ["fileName"] = new JsonObject { ["type"] = "string" }, ["content"] = new JsonObject { ["type"] = "string" }, ["path"] = new JsonObject { ["type"] = "string" } }),
            Tool("get_circuit", "Inspect the active circuit's components, nets, bypass modes, ratings, and compiled SPICE netlist.", new JsonObject()),
            Tool("set_param", "Set a numeric SI parameter on a schematic component (hot-swaps live session if running).",
                new JsonObject { ["id"] = new JsonObject { ["type"] = "string" }, ["key"] = new JsonObject { ["type"] = "string" }, ["value"] = new JsonObject { ["type"] = "number" } }, "id", "key", "value"),
            Tool("bypass_part", "Non-destructively set a part's bypass mode to 'normal', 'open', or 'short' without deleting wires.",
                new JsonObject { ["id"] = new JsonObject { ["type"] = "string" }, ["mode"] = new JsonObject { ["type"] = "string" } }, "id", "mode"),
            Tool("auto_timestep", "Recommend optimal transient dt and stop time with rationale and symmetric-oscillator kick hint.",
                new JsonObject { ["netlist"] = new JsonObject { ["type"] = "string" } }),
            Tool("run_analysis", "Run op, dc, ac, tran, noise, hb, or pss in-process on the native C++26 engine.",
                new JsonObject { ["analysis"] = new JsonObject { ["type"] = "string" }, ["stepS"] = new JsonObject { ["type"] = "number" }, ["stopS"] = new JsonObject { ["type"] = "number" }, ["netlist"] = new JsonObject { ["type"] = "string" } }),
            Tool("live_start", "Start a state-preserving C++26 interactive live simulation session.",
                new JsonObject { ["netlist"] = new JsonObject { ["type"] = "string" }, ["method"] = new JsonObject { ["type"] = "integer" }, ["startup"] = new JsonObject { ["type"] = "integer" } }),
            Tool("live_step", "Advance the active live simulation by N steps of dtS seconds and return waveforms + power/SOA ledger.",
                new JsonObject { ["dtS"] = new JsonObject { ["type"] = "number" }, ["steps"] = new JsonObject { ["type"] = "integer" } }),
            Tool("live_edit", "Hot-swap an edited SPICE netlist into the running live session while preserving capacitor voltages and inductor currents.",
                new JsonObject { ["netlist"] = new JsonObject { ["type"] = "string" } }, "netlist"),
            Tool("get_measurements", "Compute min, max, peak-to-peak, mean, RMS, and final values for signals in the last run.",
                new JsonObject { ["names"] = new JsonObject { ["type"] = "array" } }),
            Tool("get_fft", "Compute FFT spectrum and IEEE 1241 distortion/noise metrics (THD, SNR, SINAD, SFDR, ENOB, harmonics).",
                new JsonObject { ["signal"] = new JsonObject { ["type"] = "string" }, ["window"] = new JsonObject { ["type"] = "string" } }),
            Tool("get_power_and_soa", "Compute balanced circuit power/energy flow ledger and SOA overstress warnings.", new JsonObject()),
            Tool("generate_report", "Generate a standalone printable HTML Engineering Report with OP, power ledger, SOA, measurements, and notes.",
                new JsonObject { ["title"] = new JsonObject { ["type"] = "string" }, ["outputPath"] = new JsonObject { ["type"] = "string" } }),
            Tool("list_examples", "Browse the 120 curated Spice V2 example circuits filtered by category or search query.",
                new JsonObject { ["category"] = new JsonObject { ["type"] = "string" }, ["search"] = new JsonObject { ["type"] = "string" } }),
            Tool("open_example", "Load a curated example circuit by ID into the active MCP session.",
                new JsonObject { ["id"] = new JsonObject { ["type"] = "string" } }, "id"),
            Tool("part_wizard", "Synthesize a calibrated SPICE .MODEL or .SUBCKT from datasheet numbers (diode, led, zener, schottky, npn, pnp, nmos, pmos, opamp, ldo, njf, pjf).",
                new JsonObject { ["family"] = new JsonObject { ["type"] = "string" }, ["modelName"] = new JsonObject { ["type"] = "string" }, ["params"] = new JsonObject { ["type"] = "object" } }, "family"),
            Tool("model_compare", "Run native C++26 I-V / transfer / AC Bode comparison benches across 2-3 SPICE models side-by-side.",
                new JsonObject { ["family"] = new JsonObject { ["type"] = "string" }, ["models"] = new JsonObject { ["type"] = "array" } }, "family", "models"),
            Tool("simulate_mcu", "Run closed-loop programmable MCU PI/PID digital buck converter co-simulation coupled to C++26 LiveSession.",
                new JsonObject { ["vinVolts"] = new JsonObject { ["type"] = "number" }, ["targetVoutVolts"] = new JsonObject { ["type"] = "number" }, ["kp"] = new JsonObject { ["type"] = "number" }, ["ki"] = new JsonObject { ["type"] = "number" } }),
            Tool("verify_catalog", "Execute automated verification over the curated catalog (bounds + live-vs-batch + optional ngspice differential checks).",
                new JsonObject { ["category"] = new JsonObject { ["type"] = "string" }, ["checkLive"] = new JsonObject { ["type"] = "boolean" }, ["checkNgspice"] = new JsonObject { ["type"] = "boolean" }, ["maxCircuits"] = new JsonObject { ["type"] = "integer" } })
        };
    }

    private static string SerializeResult(JsonNode? id, JsonNode result) =>
        new JsonObject
        {
            ["jsonrpc"] = "2.0",
            ["id"] = id,
            ["result"] = result
        }.ToJsonString(JsonOpts);

    private static string SerializeError(JsonNode? id, int code, string message) =>
        new JsonObject
        {
            ["jsonrpc"] = "2.0",
            ["id"] = id,
            ["error"] = new JsonObject { ["code"] = code, ["message"] = message }
        }.ToJsonString(JsonOpts);

    public void Dispose()
    {
        _liveSession?.Dispose();
        _backend.Dispose();
    }
}
