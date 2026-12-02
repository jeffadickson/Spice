# Qualified RC absolute reconstruction recovery

An ordinary zero-offset sinusoidal RC failed on the imposed source row near a
zero crossing. A verified increment added to the old voltage reconstructed
-2.445960101127298e-16 V instead of the explicit representable source value
-2.4492935982947064e-16 V. Its componentwise error was 0.000680965, above the
unchanged 1e-10 guard. The same original matrix/RHS solved directly on LU and
Faer passed every row with zero measured backward error. A single BE step
reproduces the mechanism independently of a long trajectory or adaptive policy.
Historical causal inputs, instrumented traces and independent binary64 row
replay are retained under E:/Artifacts/Spice-zero-bias-rc-diagnostic-20261202T153644Z.

The configured runtime enables the existing bounded same-provider absolute
retry only for OP-initialized R/C/independent V/I circuits whose nodes have R/V
conductive paths to ground and whose capacitor voltages are not fixed through
ideal voltage sources. This eligibility is separate from waveform output
resolution, so the ordinary frontend DampedSine descriptor can benefit without
claiming its interpolation policy is qualified.

The initial increment must pass before any retry. A retry solves the identical
original A/b on the same provider and must pass every original row; the recovered
state minus the old state must additionally pass the original increment form.
An unrepresentable or inconsistent required form fails. Nothing snaps tiny
values to zero, weakens a tolerance or changes a physical/source/history law.
Independent physical audits still decide whether an accepted trajectory is
consistent, with their existing explicit unavailable statuses retained.

Count flow is intentional. Ordinary RC Steppers count their nominal solve and
a shared RC cell counts each extra absolute attempt; configured linear_solves
adds that cell once, including rejected trials. LTRA local Steppers keep their
historical recovery policy, and their trial-provider wrapper already counts
extra calls, so the RC cell is zero and never added for that topology. Prepared
factor counters still describe prepared cache entries, not unprepared retry
factorizations or internal GPU iterations. The optional client
LinearRcAbsoluteRecoveries field retains missing evidence as unknown and does
not alter the existing fourteen-argument constructor/deconstruction ABI.

Verification includes exact nonzero source, BE storage and source current on
LU/Faer/actual Intel; poisoned initial increment and absolute retry; a candidate
that passes original rows but fails the smaller recovered-increment form;
external provider call counts across rejected trials; public API physical
checks; and 32 seeded signed/power-of-two source-unit cases. Existing linear
TRAP startup, RC output-resolution and LTRA recovery contracts remain separate.

All eight archived SIN/SINE zero-DC requests now execute on LU/Faer. Four
reference-grid physics replays agree on all 3,036 checks each, retaining every
coordinate and mapped signal. Four ordinary requested replays still disagree
at two current coordinates each; those failures remain visible and are not
turned into reference-grid or original-corpus gains. The separate demonstrated
runtime Sine full-cycle alias and T/8 inflection interpolation failures are
OPEN follow-up work. This recovery does not change that controller.

Requirements remain Draft. Evidence: evidence/rc-absolute-recovery-20261202.json.
