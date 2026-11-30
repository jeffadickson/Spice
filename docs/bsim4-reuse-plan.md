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
