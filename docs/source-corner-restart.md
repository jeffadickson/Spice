# Intrinsic MOS1 source-corner restart

The bounded intrinsic-Meyer adaptive TRAP profile now caps the next physical
step after an accepted source breakpoint at0.005 of the accepted approach
interval, respecting the authored minimum step. BE, fixed grids, explicit grids,
linear storage and zero-intrinsic MOS1 profiles retain their established policy.
No comparator, native grid, authored numerical control or tolerance is changed.
The existing BE-history establishment, Newton/residual guards, error control,
source clipping and rollback remain authoritative. A structured tracing debug
event records the limited outgoing proposal.

This is an integration restart fix, not a general discontinuous dense-output
implementation. The first outgoing microinterval can still straddle a current
jump under ordinary linear interpolation. A large authored minimum step can
prevent the desired resolution; it is honored rather than silently weakened.
NUM-DISCONTINUOUS-CURRENT-OUTPUT-001 remains open.

The existing controller/model/kernel are reused, with no new dependency or
solver. RSpice29c28a022625fd7cc2c56ead1cce2d3066663074 has a conservative scale
0.005 in core-base/numerics/integration/breakpoint.rs (line37 and316+).
Upstream selects that guard for SOI/transmission-line/HFET profiles; this is a
behavioral guide, not a claim that its MOS1 takes the same branch or copied code.
Our different bounded MOS1 policy is challenged by independent analytical tests.
A real-arithmetic proof of min/max would not prove floating-point progress or
waveform accuracy; no formal/global proof is claimed.

An authored constant-Cox PWL witness expects source current -500uA at1.01ns;
the previous accepted-history interpolation returned -10uA despite zero
endpoint coarse/fine LTE. It fails before the change and passes afterward on
LU and Faer. Twelve focused CPU tests cover both source corners, actual outgoing
accepted endpoint (not merely its published midpoint), floor preservation,
BE/fixed policies and excluded model profiles. Eight dyadic time/charge and
NMOS/PMOS cases use seed2026113011. Existing clock/history witnesses remain.

A fresh-context read-only agent review requested the physical-endpoint assertion
and linear-profile scope clarification. Both were addressed. The initial broad
storage gate regressed mosmem to a Newton line-search failure; that attempt is
preserved, and admission was narrowed to nonzero intrinsic MOS1 charge. Final
source-hashed corpus results, not the rejected broad attempt, determine counts.

## Original-deck evidence and remaining failure

The three target originals still fail strict full-root numerical comparison:
bug440, lead_nmos1_trap and power_nmos1_trap. No new original agreement is
claimed. Node voltages and drain-source monitor currents agree after the fix;
source/gate/bulk currents retain smaller failures. In power_nmos1_trap, worst
gate-current error falls from5.878398393770461mA to0.7151975819378806uA;
bulk-current error remains up to1.2978499279604067uA. Full failure counts and
native coordinates are retained; no startup/corner samples are removed.

At1.65063453836605ns, stock ngspice reports gate voltage0.6506345383660502V,
VON1.043V, Cgb2.000761094325915pF, and bulk monitor current
-0.002001381258196488A. Our current is-0.002000761099335915A, versus an unchanged
bound2.011381258196488e-7A. A separate constant-bias diagnostic at the same gate
voltage also reports Cgb about2.00076pF. These observations narrow the next
question to transient companion/charge-history semantics through weak inversion;
they do not establish that either simulator's complete dynamic model is wrong.
The diagnostic changes input bias or adds SAVE columns and is not a deck gain.
An attempted '.option bypass=0' diagnostic leaves the measured errors unchanged;
its effect on the installed oracle's bypass setting is unverified.

RSpice's own original-deck runner reports power_nmos1_trap passing. bug440 has
an unreadable native RAW reference after ngspice 'Cannot compute substitute';
lead_nmos1_trap is refused because FAILVALUE needs Xyce mode. Those are missing
upstream comparison evidence, not two passes or proof of numerical disagreement.
Our electrical-analysis projections and complete root mappings remain distinct
from literal end-to-end execution of every reporting directive.

All three LU attempts fail a retained numerical/audit guard. The identical
power request also fails the prior e8b4963 executable at its LU componentwise
backward-error guard. The new run reports independent KCL discrepancy about
2.374e-10A versus1.4e-10A. No guard is relaxed and no CPU fallback is used.
The analytical LU tests pass; original-deck LU qualification remains unavailable.

## Mutation, coverage and preservation

Two new cap/scope mutants have native baseline and causal test failures in a
private source snapshot after owned-package invalidation. The older audit-voltage
mutant is also replayed after a fresh invalidation. A full-library unmutated
baseline first fails an unrelated logging-capture assertion (59pass/1fail);
that failed attempt is retained. The isolated two-integration-test replay has a
clean rebuilt baseline and catches the physical-voltage mutant. It does not fix
or close the parallel logging-capture problem. Earlier native result files are
not rewritten, and terminal4411 epoch/review accounting are unchanged.

Coverage, final broad tests, Intel routine/actual-circuit diagnostics, exact
source/executable hashes, timings and StrictDoc results are recorded in
[evidence/source-corner-restart.json](../evidence/source-corner-restart.json).
Rust branch coverage and global accuracy remain unavailable. No new managed or
standalone fuzz campaign is claimed. Raw output stays under
E:/Artifacts/Spice-corner-output-20261130T080801Z. Source/main, CI and unrelated
projects remain unchanged.

## Positive end-to-end fixture and final verification

The smaller authored depletion-ramp fixture
`examples/mos1-depletion-charge-diagnostic.cir` agrees with stock ngspice on
both LU and Faer: OP plus transient, eight root signals,414 native transient
coordinates and3320 mapped observable points/backend. The identical input on
the prior e8b4963 engine has ten failed coordinate/signal pairs (gate/source/
bulk currents, up to1.1050060159009666uA). RSpice's own runner also passes this
unchanged authored input. This is a verified new authored fixture, not one of
the fifty original-deck gains.

Thus the remaining large-overlap legacy mismatch is not evidence that the
entire depletion Meyer law is missing. A reference-only tighter-tolerance
experiment (RELTOL1e-6, ABSTOL1e-14, VNTOL1e-10) produces many larger current
differences rather than a quietly converged oracle. Preserve those results as
reference-sensitivity diagnostics; neither weaken bounds nor emulate apparent
reference artifacts without independent physical/source evidence.

Final serial broad tests:60library and812aggregate pass,7ignored. The earlier
parallel full-library mutants baseline logging failure remains unresolved;
serialization is a verification condition, not a product logging fix. Twelve
focused CPU tests pass; eight new randomized cases use seed2026113011.
Scoped owned-library coverage: configured286/429lines, audit126/175,
Newton534/1169; Rust branch coverage unavailable. The source-corner function
mutations both catch after an owned-package clean and fresh baseline. Real
StrictDoc parsing/duplicate checks pass162documents/726UIDs.

Intel routine16 tests and independent FP64 checks pass. The actual source-corner
circuit test also passes its analytical outgoing-current check on Intel,9.81s
test execution (28.20s including compilation/startup). This is a bounded circuit
check with one provider lifetime, not GPU qualification of the original decks.
No fallback or relaxed numerical guard is introduced.

The final full202 regression restores52agree/44executed-unqualified/2execution
failures/104preparation refusals after narrowing the rejected broad gate. The
frozen fifty remain1agree/3current disagreements/46preparation refusals.

Three-sample process-wall medians for power_nmos1_trap are2278.11ms ours,
1064.63ms ngspice and3462.05ms cached RSpice probe. Ours excludes SPICE
preparation; the probe uses a debug core and does not serialize the same output.
The original remains numerically unqualified, and concurrent verification load
exists. These numbers establish no solver speed ranking or GPU benefit. Literal
ngspice executions of bug440/lead fail reporting, so their missing timings are
not faster completed simulations.
