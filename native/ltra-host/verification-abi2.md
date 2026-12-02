# ABI2 model-boundary verification — 2026-12-02

This is model-only evidence. It does not establish runtime/controller/original-deck
agreement, distributed stored energy, Linux support or a speed benefit.

Final DLL: `E:/Artifacts/Spice-ltra-transient-20261202T071718Z/abi2/build-v5/code/spice_ltra_history.dll`.
Its build manifest binds the pinned ngspice source, compiler and copied native inputs.
The module uses exact ABI 0x00020000, with no ABI1 fallback. Native policy follows
pinned `ltratrun.c`, not the stale `ltra.c` STEPLIMIT caption. `limits` runs only
LTRAtemp; trials replay accepted histories and never accept the candidate.

Executed checks:

- C proof: 2,657 assertions, LC/RLC accepted prefixes through 300 records,
  bitwise repeat/rejected-trial checks, matched LC analytic delay, native invalid
  controls/history, independent-common-mode 5V equilibrium, crossed events and
  R=1000 compact-relative-tolerance tightening of maximum step.
- Rust: 3/3 native tests passed, including 300-record ownership, repeated and
  nonfinite history, excessive step, invalid controls, missing module, and the
  explicitly supplied historical ABI1 DLL rejected as ErrorKind::Abi.
- Independent C# ABI2 layout and terminated-port solve: stock-v5 native-grid replay
  agrees for both 214-point families and all three requested maps (1,284 scalar
  comparisons).
  Fixed 0.1ns diagnostic retains six corner disagreements (2 LC, 4 RLC).
  REL1 ABS1 STEPLIMIT COMPACTREL1e-3 COMPACTABS1e-12 are explicit on both sides.
- Existing Pester malformed reference/launcher checks: 7 passed, 0 failed/skipped.
- Two disposable native mutants are causally caught: restoring after-trial event
  floor fails the crossed-corner assertion; omitting maximum-safe-step caps fails
  the strict/loose compact-limit assertion. Raw exit codes/assertions are retained.
  These are two scoped controls, not a general mutation score or fuzz campaign.

Causal fixture correction: with REL1 ABS1 the pinned native test D>=D+1 is false
for the exact flat-after-ramp corner. The isolated event witness therefore uses
explicit ABS0. Its earliest event after the 2ns accepted prefix is the launch at
5ns, not 6ns. After explicitly accepting 5ns, the next event is 6ns. Both are
inside the candidate7ns and both are checked. Defaults ABS1 remain unchanged.
The historical ABI1 fixture returned infinity and was observed failing before the
provider fix. Parent review was informed of this specification correction.

Coverage, separate scopes:

- Rust owner excluding cfg(test): 150/165 executable lines (90.91%), extracted
  from llvm-cov annotated final source. Branch coverage unavailable. Including
  tests gives 282/298 lines (94.63%); these scopes are not interchangeable.
- Native provider and upstream reused-model coverage are separate per-file rows
  in `abi2/coverage-c-final-v5/report.txt`; the proof links the exact provider source.
  Earlier provider result was43/45lines95.56%,107/178branches60.11%; use final report
  for the latest proof scope. No whole-runtime or cross-language cumulative rate.
- C# helpers' line/branch coverage unavailable. Finite sinusoidal/native-grid
  histories are scenarios, not randomized/property framework or fuzz evidence.

Reproduction uses repository `Build.ps1`, standalone crate cargo test with
`SPICE_LTRA_HOST` and `SPICE_LTRA_ABI1_CONTROL`, and `scripts/Test-LtraHistory.ps1`.
Raw evidence including failed RED/setup attempts, instrumented source/build outputs,
LLVM reports, mutant source/executable hashes and independent comparisons remains
under the unique `E:/Artifacts/Spice-ltra-transient-20261202T071718Z/abi2` root.
See its `source-verification.json` for tested source hashes, commands and tools.
No restricted RSpice code was copied. No commit or push was made by this owner.
