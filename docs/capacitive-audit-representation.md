# Linear RC precision in physical audits

The minimized failure is one backward-Euler interval with R=1ohm, C=1F and a2V
initial capacitor bias. At h=1.953124999999785e-7s, the returned capacitor voltage
is2.0000000001907163V. Reconstructing current from its rounded voltage difference
gives0.0009764676178748398A; the independent resistor/source current is about
0.0009764669480607502A. Their6.69814e-10A discrepancy exceeds the unchanged
1.19529e-10A audit bound. Both adjacent representable endpoints are worse.
The translated zero-offset circuit passes. This diagnoses an unresolved returned
state representation floor, not evidence that the physical current was verified.

The bounded implementation covers only R, C and independent voltage/current
sources, and classifies only capacitor-incident KCL identities. A state value's
cell radius is half the larger finite-neighbor spacing, conservatively raised to
the minimum subnormal when necessary. Ground has no invented uncertainty. The
propagated envelope includes endpoint cells, current formation, midpoint
arithmetic for trapezoidal checks and the same KCL summation order. Parameters
and actual accepted h are fixed. Positive arithmetic rounds outward; alternative
associations avoid avoidable C*U/h intermediate overflow. An unavailable finite
bound is explicitly unsupported; actual nonfinite discrepancies remain failed.
This is not an error bound for integration, source libm or nonlinear device laws.

The original tolerance is never enlarged. An interval wholly inside it is passed;
one wholly outside it is failed; overlap is not_checked with the measured finite
residual, unchanged tolerance and finite uncertainty in its reason. Aggregation
keeps Failed above NotChecked above Passed. A warning diagnostic accompanies
retained representation limitations even if later intervals pass. Protocol
completion and native waveform agreement do not establish those checks passed.

The EXP source's explicit zero first delay is a separate semantic question:
pinned ngspice vsrcload.c217–219 substitutes CKTstep for TD1=0. The existing
frontend uses the authored1ms timestep, matching that oracle convention. No
source timing, integration control or comparison bound is changed by this fix.

The initial witness and temporal-loss tests failed before implementation; an
above-envelope corrupted-current negative remained failed. Qualified tests cover
zero offset, BE and TR, sign/scaled dyadic cases (96 Proptest seed202612020981),
subnormal/finite-extreme arithmetic, invalid intervals, JSON/diagnostic retention
and a real Intel run. Coverage, selected mutation outcomes, original comparisons
and remaining limitations are recorded separately in the bounded evidence.

Causal raw artifacts: E:/Artifacts/Spice-bug981-diagnostic-20261202T122626Z.
Qualification artifacts: E:/Artifacts/Spice-capacitive-audit-20261202T125020Z.
No compensated solver-state rewrite or physical tolerance relaxation is included.

The unchanged original now executes on both Faer and actual Intel, retaining two
representation-limited KCL identities. This is an execution repair, not a new
agreeing-original claim. The existing strict comparison still fails at four
forced observation times: native accepted source values match the independent
EXP law within1.78e-15V, but interpolation across native0.928/1.028ms produces
2.0994018795V at1ms instead of the exact2V source. That observation-contract issue
is separate and remains unresolved; no comparison points or bounds were changed.
