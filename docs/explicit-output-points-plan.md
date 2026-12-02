# Explicit transient output points

Implement the unchanged BUG_981 outputtimepoints deck as a vertical slice.
The Xyce 7.6 Reference Guide, section OPTIONS OUTPUT, specifies that the selected
points are integration breakpoints and are computed, not interpolated:
https://xyce.sandia.gov/files/xyce/Xyce_Reference_Guide_7.6.pdf#page=108

Reuse decision: keep generated ANTLR contexts and the existing integrator's
source-breakpoint endpoint/restart mechanism. An explicit accepted-time replay
would replace adaptive integration and is therefore unsuitable. No parser,
solver library or production legacy runtime is added. Existing ngspice and
RSpice remain external oracles; their full default output is retained. This is
an incremental scheduling adapter, not a new integration algorithm. ERROPTION
and its nonlinear iteration controller are separate and remain refused.

Trace syntax (whole known root OUTPUT card) to evaluated finite strictly
increasing seconds, requested plan, typed client BreakpointsS, native config
validation and accepted event endpoints. Preserve adaptive control, method,
rejected work and original stop/max-step/work ceilings. Reporting selects exact
retained samples only; it must fail on missing/duplicate points and must never
interpolate or change raw results. Capture output times in qualification data.

1. Add public preparation and native JSON/endpoint witnesses; reproduce failures.
2. Retain the generated comma-list syntax and reject unknown companion options.
3. Add bounded native authored breakpoints, merged with waveform events, with
   explicit-grid conflict checking. Test finite/range/order/count failures,
   exact knots, rejected/adaptive work, and unchanged source event behavior.
4. Bind requested OUTPUTTIMEPOINTS only in root transient programs and within
   each reporting window. Add exact reported-manifest selection and missing
   sample rejection; do not change the full raw native-reference grid checks.
5. Run the unchanged original against stock ngspice, independently check its
   selected exponential source values, and inspect pinned RSpice behavior.
6. Run meaningful managed/native regression, seeded properties, focused mutation,
   line/branch coverage and actual Intel gates. Rebuild the owned numerical
   binary, freeze source, rerun the fifty, parse StrictDoc and build docs.
7. Record actual gains/limits/timings and update evidence/burndown/handoff; commit
   and push only verified code. No syntax-only or relaxed-reference gain.

Requirements remain Draft; no general Xyce controller, arbitrary output option,
model or GPU-deck qualification follows from this bounded slice. No new Dafny
candidate: the key property crosses floating-point solver and retained-result
boundaries; existing independent finite witnesses are the appropriate evidence.

## Findings retained during implementation

Whole-card admission and actual endpoint scheduling now expose a second blocker
in the unchanged 1F/2V BUG_981 circuit. Absolute history solves at a tiny first
interval manufacture a 1.4043e-8A KCL discrepancy. An independent steady-bias
native witness reproduces that exact failure. Capacitive-only increment
coordinates fix the steady case while verifying both forms of the same equation.
An existing coupled-coil test rejects unconditional use of increment coordinates;
flux profiles therefore retain their original absolute formulation.

The original moving exponential still fails the independent physical audit at
1.0397e-9A against a 1.3905e-10A bound. That bound remains unchanged and this
original remains unqualified. A separate authored 1k/1u RC verifies the bounded
output feature; it must never be counted as an original-deck gain. No state,
current, output or oracle samples are dropped to hide the original failure.

Pinned ngspice47 vsrcload.c EXP semantics replace zero TD1 with TSTEP, so the
original begins its rise at 1ms, not zero. No production waveform behavior was changed.
https://github.com/imr/ngspice/blob/ngspice-47/src/spicelib/devices/vsrc/vsrcload.c

The first authored EXP/1k/1u diagnostic executed but disagreed with the stock
oracle's full trajectory and interpolated corner values; its failed evidence
remains local. It is not a repaired deck. The verified feature witness is a
separate driven parallel 1k/1u RC with a linear PWL source: both voltage and
source current have independent affine-in-time formulas. The same complete
fixture runs on Faer and actual Intel, with exact selected rows and all mapped
ngspice observations checked. It supplies zero original-deck gains.

Read-only review caught signed-zero event membership (fixed with +/-zero
witnesses). Its suspected null-sample dereference was withdrawn after tracing
ReadManifest's existing shape guard. Additional explicit malformed/missing and
duplicate reporting tests retain that contract. Review is source inspection,
distinct from executed numerical qualification.

## Authored native observation checkpoint (2026-12-02)

The historical moving-EXP KCL refusal above was resolved by commit 6b89ecd
with explicit representation-limited NotChecked evidence, preserving measured
residuals and tolerances. Execution is not proof that those KCL identities passed.

The qualification adapter independently parses the original generated output
list, rejects mismatched operation metadata and appends a collision-safe,
identically-zero ground-to-ground PWL current source at only those authored
knots. Native ISRCaccept schedules coefficient times independently of amplitude;
ISRC has neither setup-created unknowns nor a branch unknown. The zero observer
changes breakpoints, not physical equations. Constant-zero control RAW is byte
identical; the PWL-observed finite-step trajectory is not claimed identical.
The manifest is persisted on the actual coordinator operation row. Exact native
requested rows are required; interpolation cannot stand in for a missing row.
No-output projections retain their prior coordinate policy.

BUG981 selected Faer and Intel still disagree after the observer. All 71 native
accepted coordinates plus four authored output checks are retained. The source
law is exact at all 159 engine samples; native source errors are at most
1.78e-15 V. At 1.35 ms engine interpolation between 1.325894456 and
1.375894456 ms introduces -1.099067 mV, while capacitor error is 1.55004 uV.
The current discrepancy follows the same interpolated resistor identity.
This isolates output-resolution error; no analytic replacement or new original
agreement is claimed. A separate qualified RC midpoint-resolution controller
requires independent storage/current validation before implementation.

This cohort measures default-ngspice compatibility on imported Xyce samples,
not Xyce conformance. Ngspice replaces explicit EXP TD1=0 with TSTEP; Xyce710
preserves zero. Pinned RSpice BUG981 relational expectations follow the latter.
The observer manifest explicitly records source dialect conformance unverified.
The official Xyce discrete OUTPUTTIMEPOINTS contract requires computed integration
breakpoints, unlike interval output interpolation:
https://xyce.sandia.gov/files/xyce/Xyce_Reference_Guide_7.6.pdf#page=108

Bounded evidence: evidence/authored-output-observation-20261202.json. Requirements
remain Draft. No corpus counts change at this checkpoint.
