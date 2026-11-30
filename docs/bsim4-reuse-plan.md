# BSIM4 reuse and temperature-option implementation plan

Goal: identify a licensed, executable exact-model reuse path for nine original
BSIM4_v4p82 decks before committing to a kernel rewrite. No simulator migration,
simplified model, original-deck gain or full-model qualification is authorized by
a candidate screen. Native Rust analyses and replaceable providers remain the
product architecture.

1. Pin SpiceSharpBSIM3.2.0/SpiceSharp3.2.3 and inspect primary source/license;
   compare against Berkeley4.8.2C, VA-Models/OpenVAF and restricted RSpice source.
   Execute complete original DC grids in an isolated candidate worker. Retain
   framework endpoint/nesting differences separately from model differences.
2. Reuse generated syntax/catalog/evaluation for model, instance, source and
   analysis inputs. Reject unknown parameters, unresolved options and missing
   signals. Run ordinary grids and explicitly labeled native-grid diagnostics.
3. A discovered shared preparation gap is ordinary `.options temp=<literal>`;
   existing generated metadata accepts only DEVICE TEMP and `.temp`. Add a red
   independent temperature/resistance test, then whole-card alias extraction.
   Preserve ambiguity, scope, companion-option and semiconductor refusals.
4. Verify malformed/negative cases, seeded properties, scoped mutation and
   line/branch coverage; parse StrictDoc and compare affected original paths.
   Record exact sources and unavailable AC/transient/kernel-only evidence.
5. Review and commit/push coherent verified checkpoints, updating issue69.

Files: evaluation/SpiceSharp.Bsim4Reuse (candidate-only worker),
scripts/Run-Bsim4ReuseScreen.ps1 (generated catalog adapter and bounded children),
DeclarationExtraction.cs (temperature spelling), BehavioralTemperatureTests.cs,
StrictDoc/model reuse evidence and engineering assessment. No legacy runtime
enters the production dependency graph. Candidate packages are isolated to the
evaluation project; downloaded source/binaries and all build/log output stayE:.

## Exact C kernel checkpoint

The next bounded slice is an evaluation-only fixed-bias executable, not a product
provider. Producers are upstream metadata and setup/temperature routines; adapters
allocate every requested internal voltage and matrix entry. Consumers extract DC
F = G*V - RHS, small-signal G/C at angular frequency1 and separately named intrinsic
and terminal-history charge. The private compatibility circuit is not exported.
No Newton, sparse solver, time integrator, command interpreter or analysis loop
is linked. NIintegrate explicitly fails if reached. One model lives in one child
process; reentrancy, repeated library initialization and lifecycle ownership remain
open. NQS is refused in this first slice.

Verification: independent ngspice default/reverse/PMOS operating points; seeded
central differences of F and terminal-history Q against full G/C; charge/KCL
identities; preservation of a separate gate-resistance unknown; malformed and
unsupported parameter refusal; unchanged existing output. Instrument the owned
facade and exact third-party C separately with LLVM line/branch coverage. Do not
transfer finite checks to original-deck, product AC/transient, temperature, Linux
or GPU closure. Native integration must first carry the new internal-node topology
through preparation, MNA compilation, audits, Newton and history/rollback.

## DC ABI execution slice

Implement a versioned opaque C boundary over the exact kernel. The host selects
the trusted module and a fresh absolute diagnostic path outside deck data. Each
handle owns its model, instance, geometry allocations, node catalog, matrix and
scratch states. Scalar input metadata uses upstream types; unsupported vectors,
versions and NQS refuse. Setup freezes parameters; admission errors preserve
constructing/ready state, while failed upstream setup/evaluation faults the handle.
Calls are serialized by the host; no reentrancy or concurrent-call claim.

The caller supplies every local-node voltage, including independent gate/body and
series terminals. Seed all normalized history differences from that entire vector,
refuse any actual upstream limiting, and publish finite F/G only after checking
the complete stamp. No circuit solve or integration occurs in the provider. Geometry
knots omitted by upstream destroy must be freed by their owning context. Preserve
the old one-shot probe as a separate regression consumer of the same exact model.

Tests: typed metadata/size refusals, frozen lifecycle, unchanged error outputs,
fresh diagnostic failure, repeated interleaved handles, independently varied
five-node gate bias and eleven-node NMOS/PMOS Jacobians, current conservation,
common-mode invariance, and independent ngspice terminal currents. Add targeted
fault reversions for topology truncation and internal-node collapse. Collect
actual LLVM line/branch coverage and retain failed attempts. This slice ends at
the native ABI; Rust ownership/binding, graph preparation/MNA/audits/Newton and
original-deck execution remain the next required integration work.

## Implemented DC vertical slice checkpoint

The opaque kernel now feeds the native Rust graph/Newton/current audit and typed
frontend. The full selected50 replay yields five new original-default agreements;
see bsim482-rust-20261130.json. Next: diagnose the remaining NMOS gate/drain current
coordinates against exact model-version/dialect source behavior, then qualify
additional topologies before AC/charge/history. Do not replace failed values with
zero, omit gate signals, or claim all50complete. Failed-trial recovery and direct
public audit guards have independent red/green regressions.

## Geometry and VERSION admission verified

See evidence/model-binning-20261130.json: the latest complete50 replay reports
15execute/10agree/5unqualified/35refused,40remaining. The binning original gains
one agreement. Nine previous BSIM4 originals retain complete requested-grid
agreement. Actual instance frames and explicit SI windows are mandatory;
WNFLAG and ambiguous bins refuse. VERSION4.8/4.82/4.83 remain spelling aliases
with explicit compiled lineage, not a new exact-model equivalence claim.
