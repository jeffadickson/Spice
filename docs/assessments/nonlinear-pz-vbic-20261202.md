# Nonlinear VBIC pole-zero prerequisite assessment

Read-only source assessment, 2026-12-02; no implementation or numerical execution.
Checkout HEAD observed: `036b3d81a75032c8b7dd488debb209e6faf04eb6` with pre-existing
local changes. References below describe inspected file contents, not a clean-HEAD
execution. This assessment adds only this document and the companion Draft requirements.

## Finding

Shared converged-bias G/C assembly is necessary, but does not by itself execute
the original CEamp PZ analysis. No `src/pz.rs` was present in the inspected checkout.
The current PZ implementation is managed, bounded topology factorization, not a
general finite complex-root solver. Do not weaken admission or count an original
gain merely by recognizing the directive.

## Primary sources and exact gaps

- Frozen RSpice pin `29c28a022625fd7cc2c56ead1cce2d3066663074`,
  `tests/ngspice/vbic/CEamp.cir:13`: original AC plus `.pz 1 0 4 0 cur pz`
  and `.print pz all`. AC reports `db(i(vmeas))` and `ph(i(vmeas))`;
  PZ requests V(4)/Iinput, a different transfer observable. The model includes TD.
  Its checked-in `CEamp.out:1081` onward historically shows seven poles and six
  zeros, complex conjugate pairs and a positive real zero. These rounded historical
  values are not fresh stock-ngspice comparison evidence or acceptance tolerances.
- `dotnet/Simulator.Frontend/PoleZeroSelection.cs:8` stores real double arrays;
  line 67 starts topology-specific analysis. Its port/topology restrictions cannot
  express this complete nonlinear transfer. `RequestedAnalysis.cs:216` computes
  roots during preparation and line 446 dispatches the managed operation again.
  Numerical PZ needs a typed engine request, bias ownership and complex result path.
- `dotnet/Simulator.RequestedQualification/PoleZeroQualification.cs:44` rejects
  indices above four and nontrivial imaginary parts. Complete complex root maps,
  multiplicity, conjugacy and order-independent comparison are missing adapters.
- `src/newton.rs:81` and `:135` expose shared bias conductance/charge assembly,
  but `:173` refuses VBIC charge. `src/compile.rs:173` refuses VBIC dynamic
  capability. `evaluation/Vbic.Kernel/provider.c:215` exposes DC residual/G only;
  line 233 uses MODEDCOP|MODEINITFLOAT. Current BSIM4 full-node ownership is useful
  topology/validation scaffolding, not an already qualified charge producer.
- Pinned ngspice `e8285746c73a8229cf922487c8ccfcf6bea61bce`,
  `src/spicelib/analysis/pzan.c:40` converges OP, then `:47` loads MODEINITSMSIG.
  `src/spicelib/devices/vbic/vbicpzld.c:410` reads saved charge derivatives and
  stamps G+sC, including cross derivatives, overlap and substrate terms;
  `:528` stamps xf1/xf2 excess-phase storage. Omitting these TD states changes
  roots. `:536` handles active self-heating separately; the present four-terminal
  ambient reference must not silently become an active thermal port.
- The same pinned ngspice `src/spicelib/analysis/cktpzset.c:53` distinguishes
  current-input denominator from transfer-zero setup. Port signs, independent
  source suppression and voltage-source algebraic branches must match this
  contract, rather than treating AC source values as the PZ transfer definition.

The frozen source inventory contained no tracked file named `allanalyses`;
this assessment inspected CEamp's literal requested analysis program instead.

## Bounded next contracts and verification needed

Version a model-only small-signal ABI returning full local G/C at immutable bias,
with node roles, polarity, temperature, multiplicity, Gmin and atomic publication.
Preserve xf1/xf2 normalization. Reuse that producer for AC and eventual PZ;
small-signal derivatives do not establish transient accepted-history capability.

A general root backend still needs explicit singular-C/algebraic handling,
finite versus infinite roots, complex/RHP roots and multiplicity. Research/reuse
and a bounded executable proof of concept must precede substantial new solver
work. Avoid ill-conditioned determinant-polynomial expansion over the historical
root range; define scaling and residual/backward-error evidence before acceptance.

Required future evidence: compare native G+sC to pinned VBICpzLoad at multiple
complex s; challenge cross derivatives and TD-on/off state storage; test malformed
bias/capacity/state and unchanged output buffers; exercise analytical RC/RLC,
complex/RHP roots, algebraic constraints and multiplicities; reconstruct transfer
responses off roots; then run unchanged CEamp with all AC observations and all
complex roots against fresh stock ngspice. Keep authored primitives, stock-default
original results and refined-stopping diagnostics separate. No tests, coverage,
mutation results or original execution gains are claimed here.

Existing requirements checked: VBIC-PROVIDER-001/002, VBIC-RUNTIME-001/002,
REQ-CONTROL-PZ-DISPATCH-001 and the bounded PZ requirements in
`docs/requested-corpus-qualification.sdoc` and `docs/pole-zero-ac-resistance.sdoc`.
They preserve current bounded behavior but do not specify these new producers
and complete complex transport. Companion `docs/nonlinear-pz-gap.sdoc` adds two
inferred Draft requirements; neither is implemented or closed by this assessment.
