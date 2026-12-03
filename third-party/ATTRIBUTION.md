# Third-party source attribution

| Repository path | Author/source | License and revision | Modifications/conditions |
| --- | --- | --- | --- |
| src/spice_diode.rs depletion/transport charge equations | Sven Boulanger / SpiceSharp Components/Semiconductors/Diodes/Dynamic.cs | MIT, SpiceSharp3.2.3 commit34484fa6c66d636f6983626a0a770f75c0484553 | Native Rust adaptation into immutable SI evaluation; existing Shockley conduction reused, stable expm1 integral, strict finite-domain validation, no simulator runtime. Retain third-party/SPICESHARP-LICENSE.txt in redistribution. |

Upstream source: https://github.com/SpiceSharp/SpiceSharp/blob/34484fa6c66d636f6983626a0a770f75c0484553/SpiceSharp/Components/Semiconductors/Diodes/Dynamic.cs

Bounded avalanche additions: `src/spice_diode.rs` reverse-current continuation
and `dotnet/Simulator.Frontend/SemiconductorPreparation.cs` effective BV/IBV
matching adapt SpiceSharp3.2.3 `Diodes/Biasing.cs` and `Diodes/Temperature.cs`
at the same MIT commit above. Modifications add explicit effective-parameter
validation, NBV thermal scaling, equal-emission sidewall preparation, refusal of
unqualified profiles and independent native audit/trial control. No SpiceSharp
solver/runtime is embedded. The retained MIT notice applies to these additions.
ngspice diode load/temperature sources are inspected for parameter semantics;
no ngspice, RSpice or Xyce implementation source is redistributed in this change.
Thevenin and Spice21 were inspected only; no source from either is redistributed here. Local downloaded experiments are qualification artifacts outside Git.

BJT profile/default source reference: SpiceSharp3.2.3 ModelParameters.cs and Dynamic.cs under Components/Semiconductors/Bipolars at the same MIT commit above. BjtPreparation.cs independently composes existing native primitives for the absent-GP-coupling Ebers-Moll subset; default values and charge conventions were checked against those files and the actual pinned ngspice oracle. No full Gummel-Poon implementation or clean-room claim is made.

## Bounded MOS1 channel and composition

- Files: `src/mos1.rs`, `dotnet/Simulator.Frontend/Mos1Preparation.cs` and additive compiler/stamping/client integration.
- Reference author/source: SpiceSharp contributors, SpiceSharp 3.2.3 commit `34484fa6c66d636f6983626a0a770f75c0484553`, `SpiceSharp/Components/Semiconductors/Mosfets/Level1/Biasing.cs`, Level1/Common model parameters and dynamics.
- License: MIT; full retained upstream notice in `SPICESHARP-LICENSE.txt`.
- Modifications: effective SI current-only Rust kernel with analytic terminal partials and explicit forward-body domain refusal; generated composition reuses native junction Q and overlap C. No upstream solver/runtime is embedded. Source-derived equations/defaults are attributed; no clean-room or complete model compatibility claim.
- Independent oracle/source check: installed ngspice MOS1 implementation, especially `mos1temp.c` TOX absent/zero oxide-capacitance semantics. ngspice source is inspected/reference-executed, not redistributed as implementation source.

## Evaluation-only BSIM4 candidate references

The evaluation/SpiceSharp.Bsim4Reuse project references SpiceSharp3.2.3 and SpiceSharpBSIM3.2.0 (NuGet metadata declares MIT, SvenBoulanger; source01110d6f7bb579af950fcdc6cf92d5b35263dbcf). It invokes public APIs; no package source/assets or binaries are copied into the product. The exact Berkeley4.8.2 archive was inspected under ECL2/copyright2020UC with NOTICE; no Berkeley source is redistributed in this checkpoint. VA-Models BSIM4 source header declares CC-BY-NC4.0; it is inspected only and not integrated. RSpice PersonalUse1.1 source is inspected and its external conformance binary executed; no code/equations copied. Exact source/archive hashes, executed scope and unresolved native-provider licensing/integration work are recorded in docs/bsim4-reuse-assessment.md and evidence/bsim4-reuse-20261130.json.

## Model-only ngspice BSIM4 compatibility lineage

- Build inputs: ngspice commit e8285746c73a8229cf922487c8ccfcf6bea61bce,
  src/spicelib/devices/bsim4 b4set/temp/ld/geo/check/mpar/par/table and headers,
  src/spicelib/devices/devsup.c and selected ngspice headers. Model files retain
  Copyright2025 University of California and ECL2 statements. Support/header
  notices and the upstream mixed-license inventory are retained in
  NGSPICE-COPYING.txt and every generated source snapshot.
- Source: https://github.com/ngspice/ngspice/tree/e8285746c73a8229cf922487c8ccfcf6bea61bce
- Repository glue: evaluation/Bsim482.Kernel/ngspice_glue.c string duplication
  and diagnostic-word-list ownership adapt the small interfaces/algorithms in
  ngspice src/misc/string.c and wlist.c (Regents of the University of California;
  wlist author Wayne A.Christopher). Retain NGSPICE-COPYING.txt with redistribution.
  Other glue uses standard C facilities and explicit fixed SI/session defaults.
- Changes: standalone full-node DC context, source-lineage ABI, VERSION numeric
  spelling bridge, fatal callback bindings and diagnostic-list-owner cleanup.
  No model equation, VERSION dispatch, foreign analysis/Newton/integration or
  sparse-solver implementation is copied into our Rust solver.
- Upstream model sources/binaries stay in E: build artifacts, outside Git.
  Build manifests record original and compiled hashes and the cleanup patch.
  The exact Berkeley4.8.2 archive lineage remains separately selectable.
# VBIC model-only evaluation build inputs

- Pinned source: ngspice commit e8285746c73a8229cf922487c8ccfcf6bea61bce,
  src/spicelib/devices/vbic and devices/devsup.c. Model authors/notices include
  Colin McAndrew, Dietmar Warning and Regents of the University of California.
  Exact source headers and root COPYING are preserved in each generated build.
- Source: https://github.com/ngspice/ngspice/tree/e8285746c73a8229cf922487c8ccfcf6bea61bce/src/spicelib/devices/vbic
- Build inputs remain outside Git. scripts/Build-VbicProvider.ps1 copies only
  selected model files into E: and records original hashes and license text.
  Model equations are unchanged; owned facade/glue reuse the existing local
  BSIM4 ownership implementation and standalone headers. This is a model-only
  DC evaluation, with no foreign Newton/integration/sparse solver linked.
  Retain generated NGSPICE-COPYING.txt and original headers with redistribution.

## Grounded TXL model-only evaluation

- Repository: `evaluation/Txl.Kernel`, owned boundary, test and build helpers.
- Build-time model source: ngspice commit
  `e8285746c73a8229cf922487c8ccfcf6bea61bce`,
  `src/spicelib/devices/txl/{txlsetup.c,txlload.c,txldefs.h,txlext.h}`.
- Authors/notices: Regents of the University of California (1992), Charles Hough,
  and ngspice contributors; pinned file notices and Modified BSD root COPYING.
  Source: https://github.com/ngspice/ngspice/tree/e8285746c73a8229cf922487c8ccfcf6bea61bce/src/spicelib/devices/txl
- No vendor source or binaries are copied into Git. Build scripts preserve native
  headers/notices and copy root COPYING into generated E: outputs. Redistribution
  must retain those notices and `NGSPICE-COPYING.txt`.
- Changes: owned serialized arena, checked ABI/topology/clock/resource boundary,
  explicit DC voltage-row normalization, atomic COO/RHS publication and separate
  fault-hook proof build. Native constitutive equations are included unchanged;
  no foreign circuit parser, integration controller, Newton or linear solver.
- Fixtures and observation readers are project-authored; retained numerical
  headers come from those fixtures and the pinned native oracle. Restricted
  RSpice source is inspected only and is not copied into this packet.
- Model-only tests do not establish original-deck agreement or public support.