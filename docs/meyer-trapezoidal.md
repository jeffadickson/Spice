# MOS1 Meyer trapezoidal execution checkpoint

This checkpoint implements bounded MOS1 intrinsic-charge trapezoidal execution
and independent physical KCL assembly. It does not establish full SPICE or
nonlinear energy qualification. Requirements remain Draft outside the measured
profiles in the accompanying evidence.

The production step preserves the old committed conduction and storage-current
history and stamps average endpoint Meyer capacitance against the complete
physical gate-to-terminal voltage change. The independent audit now evaluates
those endpoint branch voltages rather than their midpoint. Native BSIM charge
profiles retain their explicit refusal. Requested `method=trap` reaches this
shared path without substituting backward Euler.

Reuse: the existing MOS1 capacitance law, nonlinear linearization and adaptive
integrator are retained. Pinned RSpice source
`29c28a022625fd7cc2c56ead1cce2d3066663074`,
`crates/rspice-core-devices/src/device/mosfet/classic/meyer.rs` and its
continuation/stamping code provided an implementation comparison. Meyer
capacitance is path dependent; no global stored-energy potential is claimed.
The physical audit shares the device capacitance law but independently assembles
KCL without production residuals or a linear solver. Analytical dyadic and
rational witnesses challenge the shared law, signs and history.

Six focused tests cover NMOS/PMOS accumulation with moving bulk and gate,
nonzero previous storage current, unequal triode gs/gd capacitances, deliberate
corrupt currents, clock-origin translation, LU/Faer public execution and retained adaptive midpoints.
The randomized witness uses seed 2026113008, 16 cases. Fresh-context read-only
review found no production defect and requested the unequal-capacitance
witness; that test was added and passed. The stationary audit and direct
admission tests were updated because their earlier explicit-refusal policy is
intentionally superseded. These are not new kills of historical frozen mutants.

Raw evidence: `E:/Artifacts/Spice-meyer-trap-20261130T070720Z`.
Exact counts, hashes and measured coverage are in
`evidence/meyer-trapezoidal.json`. Large artifacts remain local on E:.

## Original corpus limitation

The frozen fifty are still **1 agreeing / 49 open**. Three previously refused
original decks now execute: bug440, lead_nmos1_trap and power_nmos1_trap. All
mapped node voltages agree, but source/terminal currents disagree; these are
**zero additional agreeing original decks**. No startup samples were excluded
and no tolerance or numerical control was weakened.

A concrete first mismatch for bug440 is retained in
`first-native-current-mismatch.json`: at native time
1.005123106601308e-9 s, i(VGS) is -0.006001381257519922 A; interpolation
between our accepted states at 1e-9 s (0 A) and 1.25e-9 s
(-0.006001381257519873 A) yields -0.00012298286374946187 A.
The error is 0.005878398393770461 A versus the unchanged bound
6.011381257519922e-7 A. This identifies a discontinuous-current output
interpolation problem at a source corner; it does not establish that every
remaining mismatch has the same cause. A side-aware physical dense-output
contract is required before counting these decks as agreeing. Never move the
native grid onto ours or drop these coordinates to obtain a pass.

Six new authored smooth-source MOS1 profiles independently check NMOS/PMOS and
TPG -1/0/1 in OP, AC and transient against ngspice. These exercise implemented
physics but are not original corpus gains. Their original files omit PRINT;
the upstream RSpice table-based oracle therefore reports unavailable AC tables.
A disclosed PRINT-only projection supplies AC complex voltage/source current
and transient voltage/source current columns; all six projected RSpice runs
agree. This comparison does not turn the projection into an unchanged original.

Timing boundaries differ: our three prepared JSON processes exclude netlist
preparation, ngspice is one original-input/RAW process, and the cached RSpice
probe uses its debug core with optimized glue. Concurrent verification load is
also present. Timings are observations, not a solver speed ranking or GPU
benefit claim.

The bounded native mutation campaign selected 60 function candidates and was
checkpointed after 20 minutes: 15 completed (14 caught, one survivor), 45 not
completed. The survivor changes physical element voltage from p-minus-n to
p-plus-n in the older explicit-capacitor/inductor branch. The focused Meyer
fixture does not exercise that branch; adding a clock-translation witness
did not kill this mutant. An exact replay adds the existing common-mode
inductor admission tests instead. See the evidence for its actual result.
Neither initial result is relabeled, and no frozen 4,411-epoch identities
were changed. The separate new clock-origin witness passes unmutated; it
is not a kill of this different expression.

Scoped Rust line coverage used the first five focused tests before the clock
witness was added. Stable Rust branch coverage is unavailable. Full managed
Coverlet scope, skips, and raw numerator/denominator values are recorded
separately. No new standalone fuzz campaign or .NET Stryker run is claimed.

Intel's routine 16 circuit/provider tests and the independent FP64 probe pass.
The authored cohort yielded six AC and five OP agreements; six transient
requests and one OP request reached the unchanged 30-second child deadline.
An identical NMOS transient request, retried separately with a disclosed
120-second diagnostic budget, completed in 63.0574555 seconds and agreed
against all 108 native transient coordinates. That is separate evidence,
not a reclassification of the original seven timeouts. No GPU speed benefit
is established.

The exact physical-voltage mutant was subsequently caught by three existing
winding tests when those tests were included in the native replay harness.
The unmutated replay passed all 60 library, six Meyer and four winding tests.
The seeded winding counterexample minimized to (1,0,0), seed 2026112909.
This is a test-selection correction, not a new production-law fix. Initial
campaign and clock-only survivor logs remain unchanged. The other 45 selected
candidates are still incomplete.

Final broad Rust run: 60 library passed; 805 aggregate passed, seven ignored.
That aggregate preceded the added clock witness, which ran in the separate
exact unmutated/native replay. Final frontend: 1293 passed, 45 skipped. Real
StrictDoc parsing and duplicate-UID checks: 161 documents, 725 unique UIDs.
Full 202 regression: 52 agree, 44 execute without full qualification, two fail
execution, 104 preparation refusals; source hashes stayed valid. The original
frozen fifty remain 1 agree / 3 executed current disagreements / 46 refused.

Subsequent bounded source-corner restart checkpoint:
[docs/source-corner-restart.md](source-corner-restart.md). One authored depletion
ramp improves from ten failed mapped points to full stock-ngspice agreement on
both CPUs; it does not change the original-cohort count. Legacy power-current
error is much smaller but still outside unchanged bounds. The general
NUM-DISCONTINUOUS-CURRENT-OUTPUT-001 contract remains open.
