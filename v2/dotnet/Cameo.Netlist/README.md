# Cameo.Netlist, Cameo.Cosim & Cameo.Netlist.Scripting

Standalone, `.NET 11` libraries implementing the **Cameo Flagship Netlist & Cross-Target Co-Simulation** ecosystem:

- **`Cameo.Netlist`** *(zero dependencies — pure .NET 11 BCL)*
  - Topology-first, Git-diffable hierarchical `.spicenet` (`spice.netlist.v3`) parser, canonical formatter, and elaborator (`module`, `use`, `$param`, `chain`, `model`, `rtl`, `bridge`, `mock`, `layout`, `pcb`, `verify`).
  - Independent dual SHA-256 provenance hashes: `electrical_sha256` (strictly invariant across schematic/PCB layout edits) and `layout_sha256` (schematic placements + PCB geometry).
  - Deterministic left-to-right signal-flow auto-placer + polyglot `.spice.svg` codec.
  - Mixed-signal **`velosim.netlist.v1` + `velosim.rtl.v1`** export & fail-closed importer (4 MiB / JSON depth 64 / pinned model SHA-256 verification).
  - Derived **`tscircuit` / `FieldworkPCB`**-aligned **Circuit JSON** emitter (`pcb_board`, `pcb_component`, `pcb_smtpad`, `pcb_plated_hole`, `pcb_trace`, `pcb_via`, `pcb_ratsnest`) + deterministic `FlagshipNetlist.CheckPcbDrc(...)`.
- **`Cameo.Cosim`** *(zero `Spice.*` / zero `SharpTestBench` dependencies — references only `Cameo.Netlist`)*
  - Target-agnostic `ICosimModel`, `CosimHub`, `MockModelRegistry`, atomic binary checkpoint/rollback, in-process filtered `ICosimListener`, and out-of-process `TcpCosimEventServer` / `NdjsonStreamCosimListener`.
  - Built-in behavioral mock library: `DramMockModel` (`cameo.dram.sdram`/`ddr`), `SpiFlashMockModel` (`cameo.flash.spi`), `I2cSensorMockModel` (`cameo.i2c.sensor`), and `Axi4MemorySlaveMock` (`cameo.axi4.ram`).
- **`Cameo.Netlist.Scripting`** *(zero `Spice.*` dependencies)*
  - Hermetic [`Cameo-script`](https://github.com/jeffadickson/Cameo-script) (`CameoEngine.CreateHermetic`) + ISO 80000 **`SharpUnits`** (`Cameo.Units`) scripting host (`net.*`, including `net.mock*`) and `CameoScriptMockModel` (`cameo.mock.script`) for custom behavioral peripherals written directly in `.cameo`.

## Cross-Repo Consumption (`VeloSim`, `SharpTestBench`, `FieldworkPCB`, etc.)

### Option A: Pack Local NuGet Packages (`.nupkg`)

```bash
dotnet pack v2/dotnet/Cameo.Netlist.slnx -c Release -o ./nupkgs
```

Then reference `Cameo.Netlist`, `Cameo.Cosim`, and/or `Cameo.Netlist.Scripting` in `VeloSim`, `SharpTestBench`, or any `.NET 11` host:

```xml
<PackageReference Include="Cameo.Netlist" Version="0.1.0" />
<PackageReference Include="Cameo.Cosim" Version="0.1.0" />
<PackageReference Include="Cameo.Netlist.Scripting" Version="0.1.0" />
```

### Option B: Direct Project Reference via Git Submodule

```xml
<ProjectReference Include="../external/Spice/v2/dotnet/Cameo.Netlist/Cameo.Netlist.csproj" />
<ProjectReference Include="../external/Spice/v2/dotnet/Cameo.Cosim/Cameo.Cosim.csproj" />
<ProjectReference Include="../external/Spice/v2/dotnet/Cameo.Netlist.Scripting/Cameo.Netlist.Scripting.csproj" />
```

### Option C: Browser / TypeScript (`FieldworkPCB`)

Export derived `Circuit JSON` via `VeloSimIngestion.ExportCircuitJson(doc)` or `spice-app cameo design.cameo --circuit-json board.circuit.json` to consume `pcb_board`, `pcb_component`, `pcb_smtpad`, `pcb_plated_hole`, `pcb_trace`, `pcb_via`, and `pcb_ratsnest` directly in TypeScript/Web tooling.
