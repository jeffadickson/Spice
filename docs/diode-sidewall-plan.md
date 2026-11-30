# Diode sidewall vertical slice - implementation plan

First deliver explicit typed junction-capacitance observables through the public
Rust/.NET request and result path, reusing the compiled physical charge evaluator.
The request uses optional experiment.observables with kind junction_capacitance,
id and distinct element IDs. Validate<=128probes,1..16same-oriented parallel
junction terms/probe, bounded UTF8names, supported models and finite sums.
No observation is computed or added when absent. AC publishes the operating
bias scalar, not a perturbation phasor. Preserve measurement behavior separately.

Then prepare the five frozen sidewall originals. Prefer exact decomposition into
existing bottom SPICE diode, sidewall current diode and pure JunctionStorage
behind the declared RS; never create an epsilon current for zero perimeter.
Use one physical terminal-current origin. The charge-only model's unused TT=0
current parameters may reuse the declared bottom model; do not invent physics.
Capacitance probes can sum the parallel self-derivatives natively without a second
managed semiconductor implementation. Generated syntax remains authoritative.
Whole-card refusal persists for unqualified transport/temperature/geometry.

Current JSW/NS and charge defaults must come from pinned ngspice/manual evidence,
including explicit omitted-NS behavior and NBV inactive-only semantics. The Xyce
Cd store is capacitance (dQ/dV), confirmed from its published charge-Jacobian
usage. ngspice exposes capacitance as @d1[cd] and current as @d1[id] or @d1[c]. The nonexistent @d1[cap] spelling produces a warning and must not be used.
No RSpice or GPL Xyce implementation source is copied; reuse existing licensed
SpiceSharp-derived native primitives and standard containers/Serde.

Red tests precede production. Run native analytical/negative/common-mode/AC
contracts, bounded Proptest with seed, client DTO/schema tests, relevant full
regressions, actual Intel circuits and FP64, scoped mutation/coverage, StrictDoc.
Preserve original inputs, bounds and every requested output in ngspice comparisons.
Count no original repair until complete; authored witnesses are separate evidence.
All raw outputs stay under E:/Artifacts/Spice-diode-sidewall-20261130T111000Z.
A bounded wake may leave an honest unfinished slice for the next wake.
