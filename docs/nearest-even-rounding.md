# Original rounding regression

The unchanged `tests/ngspice/regression/parser/xpressn-3.cir` now completes its
requested OP and original control program on Faer and LU. All87 mapped root
voltages agree with fresh ngspice at the existing1e-6 absolute/1e-4 relative
bounds. The original program reports zero failures across29 cases, with three
comparisons per case and its original1e-9 checks. RSpice's independent upstream
analysis comparator also reports zero mismatches. These comparison scopes differ.

The repair connects nearest-even rounding through the generated expression
compiler, typed managed/native wire model, bounded native evaluator and independent
physical audit. It reuses Rust `round_ties_even` and .NET `Math.Round(ToEven)`.
Pinned ngspice `PTnint` uses `nearbyint`; the pinned reference platform and RSpice's
behavioral derivative implement the same half-tie convention. The selected Newton
slope is zero, including jumps; this is a convention, not a derivative proof.
Pure-time rounding still refuses without a breakpoint contract.

Two additional shared reporting gaps were required: dotted numeric-loop node
templates and retained original subcircuit internal-node observables. Both terminal
and ordered reporting now expose those retained nodes, excluding synthetic
decomposition nodes. Templates remain bounded identifiers, with no shell or file
evaluation. Reporting nint handles real and complex components; floor/ceil are a
bounded real profile.

An authored small hierarchy runs on LU/Faer/actual Intel through both reporting
paths. The full original is qualified on CPU; it is not a whole-deck Intel claim.
Sixteen routine Intel tests and the independent FP64/corruption/shape gate pass.
OP rounding evidence does not establish transient jump accuracy or general AC
qualification of a discontinuous model.

Requirements remain Draft in `nearest-even-rounding.sdoc`. Bounded source,
command, test, coverage, mutation, replay and timing evidence is in
`../evidence/nearest-even-rounding-20261201.json`. Stable Rust line coverage is
scoped to expression_operators and supplies no branch metric. The two managed
coverage scopes overlap and must not be added. Native GPU/driver coverage is
unmeasured. No full SPICE, Linux, formal proof or production claim is made.
