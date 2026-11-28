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
