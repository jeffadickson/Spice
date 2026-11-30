# MOS1 process defaults: qualified CPU slice

Model preparation now supports UO, NSUB, NSS, TPG and nonnegative LD for the bounded nominal 27 C LEVEL=1 profile. It reuses our existing Rust MOS1 channel and Meyer storage; no new parser, solver kernel or product dependency was introduced.

| Input | Implemented effect |
|---|---|
| UO (cm2/V/s) and authored positive TOX | Derive missing KP using oxide capacitance and SI mobility |
| NSUB (cm-3), positive TOX | Derive missing PHI and GAMMA, rejecting doping at/below intrinsic density |
| TPG (dimensionless -1/0/1), NSS (cm-2) | Derive missing VTO using gate work function and surface-state charge |
| LD (m) | Use positive effective length L-2LD consistently for beta, intrinsic Cox area and gate-bulk overlap |
| Explicit KP, PHI, GAMMA, VTO | Override derived defaults |

Without positive authored oxide thickness, mobility/doping do not replace the historical electrical defaults. Invalid input or derived overflow refuses atomically. Negative LD and nonzero sheet resistance remain outside this bounded implementation. Finite inherited NFS, VMAX, XJ, DELTA, THETA, ETA and KAPPA are recognized as inactive LEVEL=1 fields; this enables no MOS2/3 equations. Unknown fields and unsupported levels still refuse.

The producer is the existing generated assignment tree and scoped evaluator; `Mos1ProcessPreparation` supplies effective parameters to `Mos1Preparation`, the typed client model and the existing Rust runtime/results. CLI/model-library consumers using this path inherit it. No browser/MCP interaction was exercised here.

The preprocessing design follows [ngspice MOS1 preprocessing](https://github.com/ngspice/ngspice/blob/master/src/spicelib/devices/mos1/mos1temp.c) and the pinned [RSpice construction implementation](https://github.com/JaimeHW/RSpice/blob/29c28a022625fd7cc2c56ead1cce2d3066663074/crates/rspice-core-devices/src/device/mosfet/classic/construction.rs). These were guides, not copied product source. Exact numerical expectations come from actual ngspice47+ model-parameter queries, with executable/input hashes in the embedded golden fixture.

## Executed evidence

Six authored NMOS/PMOS x TPG profiles execute DC, AC and explicitly requested first-order Gear (backward Euler) transient on LU and Faer. All 18 analyses per CPU backend agree with ngspice: 2,688 mapped observable points and every one of 648 native transient coordinates per backend. The map covers root voltages and supported source currents, not every internal/four-terminal quantity. The six examples are new authored witnesses, **not six repaired original decks**.

RSpice's pinned upstream comparator passes all six DC/AC/transient reporting projections at relative 1e-4/absolute 1e-9. These projections add PRINT cards only; physical models, analyses and numerical controls are unchanged, and both source hashes are retained. The initial no-PRINT upstream runs had no comparable AC tables and are unavailable comparisons, not simulator failures or passes.

Intel agrees on all six DC and AC analyses. Two complete profiles also agree in transient; four transient requests hit the coordinator's unchanged 30-second deadline. One identical timed-out request completed in 49.42 seconds with a diagnostic 120-second deadline and agreed at every native coordinate using the same comparator. Thus at least that timeout is slow completion, not an established hang; the other three were not extended. The original 30-second cohort remains **2/6 complete**, and no fallback or numerical tolerance was changed. The routine 16-test Intel gate and separate FP64 probe pass on the unchanged trusted 58891553 provider. This supplies no GPU speed advantage or universal GPU qualification.

A temporary frontend Meyer-TRAP admission experiment reached the native unsupported guard. It was reverted: both frontend and native refusal remain. The independent Meyer trapezoidal charge audit is also missing. Supporting this method requires that audit and verified integration, not simply deleting a guard. Implicit-default transient attempts that selected TRAP remain failed diagnostics; the checked-in examples explicitly request supported first-order Gear.

## Original-deck status and next blockers

The frozen selected fifty remain **1 agreeing / 49 preparation refusals**, zero new original agreements this checkpoint. The full 202-deck regression retains 52 agreements, 44 executed-but-unqualified, two execution failures and 104 preparation refusals.

A separate unchanged-original stock-ngspice admission check found 14 zero exits with RAW output, 35 nonzero exits and one time limit. RAW presence alone is not requested-analysis agreement. These are mixed Xyce/ngspice samples; reference failures must be diagnosed before spending implementation effort expecting a stock-ngspice match. Four partial RAW files from failed processes do not count. The 13 still-blocked, native-admitted candidates are recorded locally for prioritization. They include GP BJT, capacitor multiplicity/IC, current-source power and Meyer transient paths. No failed reference is silently removed from the fifty.

## Tests, coverage and mutation limits

The final managed run passed 1,291 tests, skipped 45. FsCheck uses 32 cases with replay 3841,2026113007. Six independently queried model goldens challenge work-function, surface-state, polarity and unit conversions. Direct helper negatives isolate final validity guards from downstream validation. The initial invalid even FsCheck gamma crashed the test host; it was corrected before the valid red/green runs and is not a solver failure.

Coverlet measured the new helper at 31/31 lines and 100% branch coverage in this managed scope. This is not global physical qualification. Rust/native-provider coverage, Linux and UI/MCP execution of the new preparation are unmeasured; Rust production equations were unchanged.

Targeted Stryker testing improved from 42 killed/39 survived to **80 killed/one native Survived**, with three ignored and no helper-scope compile errors/timeouts/uncovered candidates. The remaining multiplication-to-division sign candidate is scoped-equivalent under the retained TPG domain: four nonzero binary64 cases are bit-identical; zero takes a separate branch. Its native Survived status is preserved. This is neither a kill nor a universal/formal proof. These are new-helper identities; frozen 4,411-mutant totals and the 475/209 review ledger are unchanged.

Three-way timings used one warmup and three repetitions per profile under concurrent verification load. Per-profile median ranges: ours 264.57–667.53 ms (three prepared JSON processes), ngspice 238.74–529.56 ms (one original-SPICE/RAW process), cached RSpice 195.82–470.80 ms (one process; optimized glue/debug core). Different boundaries and profiles preclude a pure-solver ranking or faster-than-RSpice claim. Full SPICE preparation/reporting is excluded from our timing.

A first corpus attempt stopped on an access-denied checkpoint replacement. Its partial report is excluded; ownership/cause was not established. Fresh completed runs have valid source/runtime end gates. Source, normal runtime, coverage and mutation artifacts remain separate. Main and CI are unchanged.

Requirements: `mos1-process.sdoc`; bounded evidence: `../evidence/mos1-process.json`; raw logs, failed attempts, exact inputs/commands/tools/runtime hashes and reporting projections: `E:/Artifacts/Spice-mos1-process-20261130T060909Z`. Reproduce with the existing requested-corpus coordinator, managed coverage settings, `Measure-OriginalDeckTimings.ps1`, Intel circuit/probe scripts and pinned external references, using fresh E: outputs.

Artifact correction: ngspice's SOI parameter checker wrote a 127-byte hardcoded
relative `b4soiv1check.log` in the J: source root during the original-reference
admission check. It was moved to the raw E: directory with matching SHA256.
Future direct native diagnostic launches must set the actual process working
directory to E:; PowerShell location alone is insufficient for the existing
ProcessProbe helper. No C: bulk output was introduced or unknown files removed.
