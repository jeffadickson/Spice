# Ground-tied SPICE junctions and padded generated expressions

Original fourbitadder instantiates a NAND with an input tied to ground. Its
D1clamp therefore has both physical terminals at reference node0. The existing
frontend and native validation reject it before circuit execution. Reuse the
existing validated SPICE diode and charge laws; preserve the element, model,
original identity and observable channels. Permit this named profile only at
node0. All matrix/RHS stamps already omit reference-node unknowns. Nonground
self-connections remain refused: cancelling very large conductances in an
existing row needs separate numerical qualification. Ideal-source and other
shorted-device refusal must remain. A zero connection must not bypass model,
terminal-index, element-cardinality or analysis validation.

Producer/consumer trace: generated model binding validates parameters before
terminal lowering; native Circuit validates the same named profile; topology,
compiler/Newton/charge paths retain the device; current/charge/audit consumers
still evaluate its law at the known0V reference. Verify RC storage invariance while preserving its linear numerical route, and
separately challenge both active diode and other nonlinear routes. Compare DC, complex AC and
trapezoidal ramp transient, zero conduction observations, malformed parameters,
stiff but finite grounded derivatives and seeded changing model scales.

A second shared preparation blocker is surrounding expression whitespace.
Generated-parser wrappers currently compare AST token endpoints to the entire
untrimmed body. Keep the original body unchanged for physical ranges, but require
that all text outside the parsed expression is whitespace. Share this endpoint
validation across affine voltage/current and bilinear adapters; retain rejection
of unconsumed nonwhite tokens. No second expression parser or lexer is introduced.
A small potential proof candidate is endpoint containment and whitespace-only
coverage; generated token correctness remains an external assumption. This slice
uses executable range/negative/property checks rather than claiming a Dafny proof.

Acceptance: unchanged originals must execute all requested analyses and retain
complete mapped physical/reference comparisons and reporting checks. Reaching a
later blocker is progress in diagnosis, not a new agreeing deck. Keep artifacts
on unique E: paths; ordinary Windows memory/paging remains unmanaged by custom
caps. Record actual native/managed coverage limitations and independent Intel
scope rather than inferring GPU qualification from CPU admission.

After ground-diode admission the unchanged TTL original reaches element_budget,
then node_budget after the independently guarded2048element expansion. Its full
transient is still unqualified. The expression original advances from padded
expressions and constant conditionals to unsupported_expression. These are later
blockers, not new agreeing originals. Bounded evidence is in
[evidence](../evidence/grounded-junctions-20261201.json).
