# Bounded linear RC output resolution

The original BUG981 default-ngspice projection exposed a different error after
its representation-aware physical audit and exact native observation adapter
were repaired. Accepted engine source samples followed EXP exactly, but linear
interpolation between them missed source curvature by 1.099 mV at a native
reference coordinate. The associated resistor/source current inherited that
error. Endpoint coarse/fine storage agreement could not detect it.

The runtime now adds a separate solved-midpoint chord-departure estimate to the
existing state LTE. It uses the actual floating-point midpoint fraction and
actual first-half duration, with half the existing SI node-voltage/branch-current
scale reserved for curvature. No source, storage or published value is replaced
with an analytic formula, and the native oracle grid never drives engine steps.
Rejected trials retain the previous accepted storage and output history.

Eligibility is intentionally narrow: operating-point initialization, only R/C
and independent voltage/current elements, R/V conductive paths to ground for
every node, and no capacitor voltage constrained through an ideal-voltage-source
path. Explicit initial states, nonlinear/flux/distributed models, current-only
storage islands and unqualified discontinuous sources keep the previous policy.
Constant, strictly increasing PWL, SIN and EXP sources are admitted; pulse edges
must have positive durations unless the waveform is constant. The report's
optional `linear_rc_interpolation_control` is distinct from the old memoryless
flag. Client metadata preserves the existing constructor/deconstruction shape;
older payloads do not invent missing evidence.

This is a local estimate, not a proof of all off-grid or derived-observable
accuracy. Independent EXP/RC convolution tests check source voltage, capacitor
voltage and measured source-branch current at three off-grid fractions per
interval, on dense/Faer and actual Intel. Seeded step ceilings, method startup,
source/authored corners and explicit exclusions challenge the bounded policy.

The unchanged original now agrees on Faer: all 375 checks (71 native accepted
coordinates plus four authored outputs, five signals) pass. It retains 10,379
samples, 5,189 accepted macro steps and 12 rejected trials. Existing physical
precision limitations remain explicitly NotChecked. This is default-ngspice
compatibility on imported Xyce source, not Xyce source-dialect conformance.

Cost is material: the selected coordinator took 4.238 s on Faer. The ordinary
Intel run reached its unchanged 30-second child deadline without a comparison;
that incomplete result is not a numerical mismatch. The smaller Intel analytic
fixture passes. Separate one-warmup/one-measured child timings are recorded for
ours, ngspice and cached RSpice, with different parsing, dialect and point-count
scopes; no fair solver speed ratio or RSpice numerical agreement is inferred.

Evidence: `evidence/linear-rc-output-resolution-20261202.json`. Requirement
`REQ-TRANSIENT-LINEAR-RC-OUTPUT-001` remains Draft. The selected result adds one
CPU agreement to the previous cohort; a fresh whole-cohort run is separate.
