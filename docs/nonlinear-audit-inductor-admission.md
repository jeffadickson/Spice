# Nonlinear winding-audit and Meyer-admission checkpoint

Twenty-one further original raw MissedMutant identities are now caught in
isolated current-source replays. This checkpoint adds requirements/tests and
clarifies a coverage limitation; it changes no production equation, tolerance,
model-admission predicate or solver. Frozen results remain 3,660 caught / 684 missed /
12 timeout / 55 native Unviable / 0 pending. Disposition-index gaps fall from 276 to 255,
including zero remaining indexed audit_configured.rs identities. This is not a
full current-source mutation rerun or a claim that every audit is qualified.

## Independent winding evidence

The fixture integrates a linear endpoint-voltage ramp: mean differential voltage
is 1.5 V, so the ideal uncoupled winding's current change is 1.5h/L. A nonzero prior
current and unequal nonzero endpoint voltages distinguish subtraction, division,
scaling and mean-value mistakes. Independent Shockley endpoint currents keep the
circuit on the nonlinear audit path. Positive/negative terminal common mode and
signed source currents challenge wiring conventions without using the solver's
Jacobian or residual as an oracle.

The winding constraint must replace the DC zero-voltage constraint, retain one
identity and publish volt-valued discrepancy/bound data. Deliberately perturbing
the winding current while balancing both source currents preserves every node's
KCL, so voltage-law rejection cannot be masked by a different failing check.
Errors of 0.1 mV and 1 mV test opposite sides of the declared 0.31 mV scale bound.
The fixture explicitly uses 10 µV absolute voltage and 1e-4 relative AuditOptions;
production/default/reference tolerances are unchanged. The reported bound is
checked independently from the known physical magnitudes. General nonlinear
energy remains NotChecked.

Meyer admission has isolated zero-oxide, positive-oxide and mixed controls. The
supported zero-oxide case retains checked KCL; positive oxide returns only an
explicit unavailable physical-audit check with no invented numeric evidence.
Negative/nonfinite oxide fails validation. This discriminates original guard 168
via its Meyer arm; native-model parameter qualification does not follow.

These are constructed endpoint audit states, not a complete simulated trajectory
or initialization proof. No original-deck agreement or ngspice comparison is
added; the separate fifty-deck task remains two verified gains.

## Native identity and verification

Exactly 21 original identities were selected: admission guard 168 and winding/
metric edits at 191 through 197. All were raw MissedMutant, absent from the prior
disposition index. Each replay built successfully and failed relevant standalone
tests: 21 caught, zero missed/timeout/unviable/supplementary. Native replay diffs
match the intended selection. Spans, replacements, selected source lines and
changed diff lines agree with the frozen originals. One entire diff context
matches; 20 differ because an unselected named junction-charge arm gained Result
error propagation. No whole-function/prefix identity is claimed for this slice.

The fresh immutable qualification snapshot based on bfc65c3 plus these files
passed 63 library and 775 aggregate tests with 7 ignored, plus 4 focused tests. Suite
counts are separate executions, not unique counts to add together. Maintained
Proptest runs 64 cases, fixed seed 2026112909; broad environment seed 2026112924.
Unmutated library/aggregate/focused/CLI executables were copied and hash-bound
before subsequent coverage/cache cleaning. Mutable replay and immutable normal
qualification sources/targets remain separate; the owned package is refreshed
before each source-root/profile reuse. All scratch remains on E:.

Scoped coverage: 102/170 audit_configured.rs lines (60%); branches/main/vendor
unmeasured. This differs from earlier 93/170 and 73/170 test scopes and is not
cumulative coverage. Intel 15 routine circuit/provider/lifecycle tests and the
separate six-case UHD 630 FP64 SpMV probe pass; no whole nonlinear fixture GPU,
Linux or production qualification follows. No new long fuzz campaign or formal
IEEE/Dafny proof ran. Two process-tree observations supply point samples, not
peak or per-mutant binary evidence; no memory caps or interventions were used.

Real StrictDoc 0.30.4 parses 151 documents / 707 unique UIDs. Requirements remain Draft.
Frozen source/config/inventory/helper and all 293 input hashes revalidate unchanged.
Raw logs, diffs, source archives, observation samples, coverage and binaries:
`E:/Artifacts/Spice-audit-winding-admission-20261129T155406Z`.
`Verify.ps1` records exact commands, source pins, output paths and profiles;
`evidence/nonlinear-audit-inductor-admission.json` retains bounded causal hashes.
No CI, main merge or replacement epoch ran.

## Open mixed-coupling concern

Source inspection finds mutual-flux terms in the linear trapezoidal path, but
an uncoupled-only winding expression in the nonlinear arm. A candidate with
L1=L2=2 H, M=1 H, h=0.5 s and current changes of 0.5 A / 0.25 A require mean voltages of 2.5 V / 2 V;
self-only terms are 2 V / 1 V. This is a source/physical-arithmetic concern, not an
executed counterexample or a fixed defect. Execute a coupled-winding plus diode
positive witness and a contradictory-state negative before changing code.
MODEL-MUTUAL-001's commentary now makes mixed nonlinear coverage explicit;
the tests in this checkpoint qualify only uncoupled ideal windings.
