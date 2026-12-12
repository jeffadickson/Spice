# Cross-Target Co-Simulation & Behavioral Mock Library Examples (`Cameo.Cosim`)

These examples demonstrate how to declare behavioral mock models **once** in `Cameo.Netlist` (`.spicenet` or `.cameo`) and execute them identically across:

1. **Spice V2** — Live C++20 mixed-signal PDN rail-droop transient co-simulation via [`SpiceCosimBridge`](../../dotnet/Spice.Cameo/SpiceCosimBridge.cs).
2. **VeloSim** — RTL ingestion package (`ExportVeloSimNetlistJson` / `ImportVeloSimNetlistJson`) preserving all `mock` declarations and `analog_io` profiles.
3. **SharpTestBench** — Verilator, VeloSim, or IEEE 1800 VPI testbenches consuming [`Cameo.Cosim`](../../external/Cameo-script/src/Cameo.Cosim/CosimContracts.cs) with zero dependency on Spice internals.
4. **External Out-of-Process Tools** — Live newline-delimited JSON (NDJSON) streaming via `TcpCosimEventServer` (or `NdjsonStreamCosimListener`).

## Included Examples

- [`dram_pdn_cosim.spicenet`](./dram_pdn_cosim.spicenet) — Declarative flagship netlist defining a 1.8V RLC decoupling PDN alongside `U_DRAM` (`cameo.dram.sdram`) and `U_FLASH` (`cameo.flash.spi`).
- [`dram_pdn_cosim.cameo`](./dram_pdn_cosim.cameo) — Parametric `.cameo` script using ISO 80000 `SharpUnits` (`units.qty(...)`) to declare the same PDN, `U_DRAM`, and a custom Cameo-scripted watchdog mock (`cameo.mock.script`).
- [`SharpTestBenchCosimAdapter.cs`](./SharpTestBenchCosimAdapter.cs) — Ready-to-drop C# adapter showing how a `SharpTestBench` coroutine drives `CosimHub`, attaches an in-process violation/scoreboard listener, and exposes an external TCP NDJSON event server.

## Built-In Reusable Mock Library (`Cameo.Cosim.Models`)

| Kind ID | Class | Protocol / Behavior |
|---|---|---|
| `cameo.dram.sdram` / `cameo.dram.ddr` | `DramMockModel` | Multi-bank row hit/open/miss latency (`tRCD`, `tCAS`, `tRP`), periodic refresh timer (`dram_refresh_overdue`), bit-flip injection, dynamic `i_standby`/`i_active`/`i_refresh` current draw, binary checkpoint/rollback |
| `cameo.flash.spi` | `SpiFlashMockModel` | JEDEC ID (`0x9F`), WREN (`0x06`), RDSR (`0x05`), Read (`0x03`), Page Program (`0x02`), Sector Erase (`0x20`), 4-pin Mode 0 bit-banged `Evaluate`, write-without-WREN violation |
| `cameo.i2c.sensor` | `I2cSensorMockModel` | 7-bit addressable register-mapped peripheral with NACK / out-of-range detection and snapshot/restore |
| `cameo.axi4.ram` | `Axi4MemorySlaveMock` | Incremental burst read/write slave with `SLVERR` bounds checking and snapshot/restore |
| `cameo.mock.script` | `CameoScriptMockModel` | Hermetic `.cameo`-scripted custom peripheral (`Cameo.Netlist.Scripting`) with persistent registers, event emission, dynamic current draw, and binary checkpoint/rollback |

## Listening from an External Process

Attach `TcpCosimEventServer` to `CosimHub` and connect from any language or CLI tool:

```bash
nc 127.0.0.1 <port>
# Streams live NDJSON frames:
# {"timestampPs":15000,"sourceInstance":"U_DRAM","category":"DramBank","kind":"dram_row_open",...}
# {"timestampPs":200000,"sourceInstance":"SpiceCosimBridge","category":"PowerState","kind":"pdn_droop_summary",...}
```

## Verilator FST interchange

ARCH-QUAL-012 covers recorded waveforms. The fixture exercises a
timed SystemVerilog module with a child scope, aliased data and parity,
two case-distinct pins and a real-valued voltage. A file contains no
feedback loop. This check does not exercise live analog synchronization,
VPI, four-state logic, arbitrary-width integers or Verilog-AMS.

From the V2 root in PowerShell, with .NET 11 and the existing restored
build described in [qualification progress](../../docs/qualification-progress.md),
set $o to the checked build root used there. The WSL distribution needs
Verilator with FST support, g++, make, zlib headers and fst2vcd.

~~~powershell
if(!(Test-Path -LiteralPath $o -PathType Container)){throw $o}
foreach($dir in 'scripts','dotnet/Spice.Tests',"$o/b","$o/net"){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
$run=Join-Path $o ("rtl-"+[guid]::NewGuid().ToString("N"))
if(Test-Path -LiteralPath $run){throw $run}
New-Item -ItemType Directory -Path $run | Out-Null
if(!(Test-Path -LiteralPath $run -PathType Container)){throw $run}
$env:TEMP=$env:TMP=$run
& ./scripts/New-VerilatorWave.ps1 -Output $run -Distribution Ubuntu-24.04
$env:SPICE_VERILATOR_FST=Join-Path $run 'wave.fst'
$env:PATH="$o/b;"+$env:PATH
dotnet test ./dotnet/Spice.Tests/Spice.Tests.csproj --no-restore --artifacts-path "$o/net" --results-directory "$run/results" -m:2 --filter FullyQualifiedName~VerilatorWaveTests
if($LASTEXITCODE){throw 'Waveform compatibility test failed'}
~~~

Without SPICE_VERILATOR_FST the two external tests explicitly skip.
The local tests for duplicate paths and case sensitivity remain enabled.
The importer uses the existing Cameo.Fst reader and an ordinal path
comparer through materialization and viewport extraction. The native
SPICE lookup stays case-insensitive. The numeric viewer represents buses
as doubles. Only the demonstrated 8-bit unsigned bus and two-state logic
are qualified here. Do not use this check as evidence of X/Z preservation
or lossless conversion beyond the integer precision of a double.
Inspect independent.vcd for the following values. The 1,750 ps finish
event has no signal change and adds no sample.

| Time (ps) | data | ready | Ready | parity | volts |
|---:|---:|---:|---:|---:|---:|
| 0 | 128 | 0 | 1 | 1 | 0.125 |
| 250 | 3 | 1 | 1 | 0 | 0.125 |
| 1,000 | 254 | 1 | 0 | 1 | −0.75 |
| 1,500 | 0 | 0 | 0 | 0 | 1.25 |

### Local evidence on 2026-12-12

Verilator 5.020 (Debian 5.020-1) under Ubuntu 24.04 WSL produced
wave.fst SHA-256 AC5BACE8DC40EA4F7957A86B1C66FD8CE37C5001ED6CC895EE78F5DEBC150D1D
in E:/Artifacts/Spice-gates-1797101399296/verilator-2. The generated
header contains the run date. Make warned of clock skew on the external
drive. The fresh build reached $finish and fst2vcd confirmed both
child aliases and the values above.

At 04c87e0 the importer returned six of seven paths. The revised import
and viewport preserve all seven. The HTTP tests checked recovery after
invalid base64, a three-byte file and a truncated header. A targeted
case-insensitive viewport mutation failed three of four fixture tests.
The production SDK was rebuilt and its SHA-256 matched the tested copy.
The .NET 11 suite passed 142/142 with zero skips including the external
tests. Coverlet under results-verilator-final measured 17,614/19,993
lines and 5,866/8,582 branches across the managed Spice scope. No RTL
coverage or broad mutation campaign was measured.

After trimming the fixture's trailing blank line, Verilator lint passed.
The focused run with SPICE_VERILATOR_FST set passed all four tests.
With the variable unset, two ran and two explicitly skipped. The tests
exercise the HTTP server and dataset API. Browser rendering is unmeasured.
