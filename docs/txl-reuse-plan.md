# Grounded TXL reuse decision and gates

Goal: execute the two original grounded Y/TXL transient examples through our
solver, preserving their inputs, all mapped signals and current bounds/budgets.
The same model parameters occur in a one-line and shared-node three-line graph.
This is distinct from general independent-common LTRA or coupled-line support.

The selected candidate is model-only reuse of pinned BSD ngspice TXL setup/load
code (e8285746c73a8229cf922487c8ccfcf6bea61bce). A full ngspice runtime wrapper
would bypass the owned solver architecture; a new independent Padé model would
duplicate mature model work and introduce calibration differences. Restricted
RSpice implementation code is not copied. See the source-path/license assessment
in evaluation/ltra-profiling/txl-assessment.md. No dependency installation is needed.

The native model is ground-referenced, mutates shared history during load, uses
integer-picosecond clocks and registers no accept/truncation callbacks. Its unused
TXLaccept is not a lifecycle specification. A distinct serialized owner with
complete prefix replay is the initial safe approach; a shallow clone/cache is
not justified. Its compatibility stamp is not a general F/Q model contract.

Private feasibility evidence progresses from27fixed checks to150checks including
shared-node/native-history, interleaved replay and fatal-output preservation.
The constant5V fixture exposes native timestep-dependent drift; matching native
constitutive rows does not establish ideal equilibrium accuracy. A terminated
nonconstant fixture initially failed at a clock boundary when ASCII RAW rounded
times. Seventeen-digit times with old rounded values passed all450rows; rounded
times with high-precision values reproduced the failure. Internal CKTdelta is
still not exported, so universal clock equivalence remains unproven.

Implementation gates:

1. Complete a private model-only facade: topology/catalog/sizing, explicit units
   and indices, checked clocks/resources, arena teardown and atomic outputs.
   Challenge missing cross entries, signs/order, capacities, OOM/fatal behavior,
   parameter domains and source/ABI provenance. Measure owned/native coverage
   with scope and compiler distinctions retained.
   Native DC has a voltage branch equation even though transient rows are A;
   explicitly normalize that DC row by finite positive R times length and test
   analytical nonzero-current states and scaling. Do not relabel raw V rows A.
2. Add a safe Rust owner and typed compiler representation only after facade
   review. Carry shared topology, both currents and clock metadata end to end;
   preserve nonlinear bias, selected solver, adaptive rollback, current audits
   and energy-coverage limitations. Qualify mixed-base companion semantics;
   do not silently treat native-history stamping as arbitrary BE/TR support.
   The [role-aware source trace](assessments/txl-integration-20261203/plan.md)
   separates integrated node-current equations, endpoint TXL current equations
   and endpoint source-voltage constraints. Unit A alone does not select an
   integration law; both originals require the existing MOS1/C companions.
3. Lower generated Y/TXL syntax into that representation, requiring grounded
   common nodes and qualified parameters. Preserve explicit refusals for other
   Y families and unqualified model/analysis combinations.
4. Execute each unchanged original on CPU and actual Intel where available,
   compare all maps against stock ngspice and inspect RSpice's distinct validation
   contracts. Run the frozen cohort and report actual gains. Source-only work,
   finite kernel proofs and larger-timeout diagnostics cannot earn a deck.

REQ-TXL-* remains Draft. The reviewed model-only packet is versioned in evaluation/Txl.Kernel, with 9162 boundary checks and 540 constitutive observations recorded separately from originals. Production facade scoped Clang coverage is 265/449 lines and 178/348 branches; two selected manual faults were caught, not a general mutation score. Raw execution evidence remains under
E:/Artifacts/Spice-txl-proof-preparation-20261203T002640Z; no product provider,
frontend or runtime capability is advertised by this plan. A small Dafny clock
range proof would not establish native binary64 conversion/lifecycle semantics;
the retained ULP/serialization and actual boundary tests address those first.
