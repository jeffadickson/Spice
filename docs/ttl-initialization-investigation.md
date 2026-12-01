# TTL initialization investigation — 2026-12-01

No new original passes and no production numerical changes were made in this
investigation. The frozen cohort remains 15/50 agreeing, with 35 remaining.

The unchanged production request reproduces source-continuation exhaustion near
scale 0.5889892578125. Private experiments changing reverse limiting, merit
weighting, limited-step acceptance and a critical-voltage threshold also failed.
A current-sensor projection experiment and a doubled startup-iteration diagnostic
timed out; neither establishes numerical failure or success after its deadline.
None of these experiments was adopted. Default, larger-initial and tiny-Gmin OP
diagnostics also failed. Do not repeat these variants as though untested.

A transformed **DC-only proxy** of the expanded resistor/source/diode/CCCS graph
produced 1530 finite native values. Pure storage was omitted only because its DC
residual is zero. This changes the analysis and reference model conventions and
is not original-deck qualification or a proof of model equivalence. Starting our
unchanged physical equations from that nearby point required two Newton updates
and reached residual infinity norm 2.93e-17. A separately calibrated proxy seed
also required two updates and reached 3.36e-17. No oracle seed was added to the
product; transient execution from those points remains unverified.

Tighter-reference and extremely small reference-Gmin proxy attempts produced no
fresh raw result despite ngspice process exit zero. Their output is unavailable,
not a passing comparison. An accidental stale-raw reread is explicitly excluded.
Always require a fresh, finite, correctly shaped reference artifact.

These results establish a feasible nominal DC point for our equations and narrow
the remaining work to cold initialization/globalization and conditioning; they
do not prove a unique cause. Pinned RSpice convergence code gives junction models
ownership of limited iterate voltages and avoids a second merit-driven shrink
when that limiter owns the step. Our current common MNA-vector limiter is a
different algorithm. The next bounded design should separate local evaluation
voltages, corrected affine tangents and physical residual acceptance. Preserve
all current observations and source constraints; do not silently remove sensors,
raise resource caps, weaken tolerances or accept a limited-model residual as a
physical solution. Native coupled-BJT representation is another reuse/design
candidate, with a measured cost advantage over the expanded graph, not a verified
migration decision.

Raw experiments and helper source remain under
`E:/Artifacts/Spice-ttl-globalization-20261201T055411Z`. Bounded outcomes are in
`evidence/ttl-initialization-investigation-20261201.json`. Existing production
coverage and Intel results remain historical; no new coverage or GPU claim is
made for these CPU-only diagnostics.

## Local-evaluation spike — 2026-12-01

A separate private snapshot tested the proposed distinction between physical MNA
values and local conduction-junction evaluation voltages. It used classical
junction limiting, corrected affine currents, full Newton updates and stage-local
limiter state. Acceptance still required the unmodified physical residual and
update gates with every conduction limiter inactive. Production code was not
changed. Two local limiter unit checks passed; this is not solver qualification.

The first executable exposed a separate boundary: charge-only junction validation
was evaluating the unrestricted physical trial during a DC tangent calculation.
The private variant deferred that check only inside the limited DC tangent,
retaining it at physical acceptance. With that adjustment, the unchanged TTL
request accepted source scales 0.125 and 0.375 (22 and 38 updates). It then failed
at scale 0.5 with a nonfinite residual in 3.137 seconds. A trace rebuild reproduced
full-state growth to about 3.86e241 while local limiting was active. Thus local
junction evaluation **alone is insufficient** for this expanded feedback graph;
this full-step prototype is rejected. Fast failure is not a speed improvement.

The next experiment needs a bounded feasibility/globalization policy compatible
with local model state, or a measured coupled-BJT representation. Neither is
implemented or qualified here. Do not repeat this full-step prototype as an
untested remedy or infer that physical convergence was obtained. The frozen
cohort remains 15 agreeing of 50. No new coverage, GPU, mutation or whole-corpus
qualification is claimed. Private source, failed builds and diagnostic logs are
preserved in the E: directory recorded in
`evidence/local-junction-spike-20261201.json`.