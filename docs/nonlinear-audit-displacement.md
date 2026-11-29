# Nonlinear trapezoidal displacement-current audit

Seventeen mapped original raw survivors are now caught by independent physical
endpoint tests. This checkpoint adds tests and requirements; it changes no
production physics, tolerance, model predicate or source-continuation policy.
The frozen epoch remains 3,660 caught / 684 missed / 12 timeout / 55 native
Unviable, with no pending execution. Current-source dispositions do not rewrite
those outcomes or establish a complete current-source rerun.

The former tests did not discriminate differential terminal voltage at nonzero
common mode and separate versus diode-integrated constant capacitance. The new
fixture constructs endpoint currents from Q=Cv and the Shockley law, independently
of the production residual/Jacobian. Positive and negative common-mode offsets,
signed return currents, exact node identities and a deliberate source-current
corruption challenge the audit. Explicit capacitors and integrated capacitance
are isolated so one storage path cannot hide deletion of the other. These are
constructed physical endpoint states, not a claim that a new complete transient
deck or its initialization was simulated.

## Native identity and causal evidence

The selected operators are at original lines184/185/187/188: differential terminal
bias, the two storage arms, and displacement-current arithmetic. Each was a
native MissedMutant in the original epoch. All17 mapped replays built and failed
the standalone relevant tests:17caught, zero missed/timeout/unviable, with no
supplementary candidates. Original guards at168 and remaining model admission
predicates are still open.

The frozen and current selected prefix through line188 is identical after LF
normalization (SHA256840b326f9ee7751af6c89e5c9637df0304b073c9631de7619bb4a0307db37650).
Exact spans, replacement text, target lines and changed diff lines agree. Entire
native diff contexts differ because an unselected lower charge arm gained Result
error propagation; that broader context is not claimed identical. The bounded
evidence retains all17 original/replay log and diff hashes and failed-test names.

## Verification and limits

The original isolated verification on base7fd8d74 passed59 library and768 aggregate
tests with7ignored. After intervening deck work, a fresh source snapshot based on
e42db9e plus only these pending test/requirement files passed63 library and771
aggregate tests with7ignored, plus the3focused tests. The latter counts include
current Intel-enabled circuit/lifecycle checks; they are separate executions,
not counts to add to the original baseline. Retained executable copies and
SHA256 data bind the current baseline before any subsequent cache cleaning.

The maintained Proptest fixture executes64 cases with fixed seed2026112908;
current broad regression environment seed is2026112923. Malformed physical
current evidence is rejected. Nonlinear energy remains explicitly NotChecked
even when charge/KCL passes. No general stored-energy proof, formal IEEE/Dafny
proof, native/Meyer-model qualification or new long fuzz campaign follows.

Focused coverage measures93/170lines of audit_configured.rs (54.71%). Branches,
main and vendor internals are unmeasured. This differs from the earlier interval
fixture's73/170scope and is not a cumulative coverage increase. Original Intel
routine15tests and the separate UHD630FP64 probe passed with the trusted provider;
current Intel aggregate checks also pass. These do not qualify this whole
nonlinear fixture on GPU, Linux or production platforms. No new ngspice/default-
deck agreement or simulator speed claim is made here; the fifty-deck task stays
at two verified gains.

StrictDoc0.30.4 parses150 documents/705 unique UIDs in the current source tree;
these bounded requirements remain Draft. Frozen source/configuration/inventory/
helper and all293 input hashes revalidate unchanged. The reviewed-name gap falls
from293 to276 (21 configured-audit identities); that is an index of dispositions,
not a newly measured current-source survivor total.

## Reproduction

Raw replay, original baseline, exact selection/mapping and scoped coverage:
`E:/Artifacts/Spice-nonlinear-audit-charge-20261129T123148Z`.
Current source archive, baseline binaries, causal review and frozen validation:
`E:/Artifacts/Spice-nonlinear-audit-review-20261129T145227Z`.

The historical Verify.ps1 records the maintained cargo-mutants27.1.0 command:
exact escaped original names, `--profile mutants --baseline run`, selected
`--cargo-arg=--test --cargo-arg=nonlinear_audit_displacement`, separate mutation
and qualification roots, and an owned-package refresh before each invocation.
The current Review.ps1 records the fresh aggregate revalidation command:
`cargo test --locked --offline --features mutation-suite,intel-opencl --lib --test mutation_suite --test nonlinear_audit_displacement`.
All scratch, build output and retained evidence stays on E:. Review source and
output directories before reuse. No replacement epoch, CI or main merge ran.
