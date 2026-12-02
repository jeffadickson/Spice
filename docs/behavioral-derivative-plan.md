# Bounded derivative-current vertical slice

The five original diode discrepancies are freshly reproduced. Tightening only
oracle numerical stopping settings makes all five agree, including avalanche,
without changing our model or original saved engine results. These diagnostic
copies earn zero gains. Preserve strict original-default comparisons rather than
deliberately degrading a physically converged solution to imitate a loose result.

Next implement the frozen ddt.cir current-source blocker. Reuse generated ANTLR
expression contexts, affine voltage evaluation and existing native VCVS, positive
capacitor and CCCS primitives. No new lexer, solver or Rust integration law is
needed. For I=s*dVaff/dt, constrain a private node to Vaff, put C=abs(s) to ground
and inject -sign(s) times its constraining voltage-source current. KCL gives the
exact signed derivative. This is an active controlled circuit, not passive
negative-capacitance energy qualification. Zero/nonfinite coefficients, nonlinear
arguments, mixed instantaneous terms, nested derivatives and voltage outputs
refuse in this bounded profile. Existing domains and budgets stay unchanged.

Trace syntax to requested-only source preparation, private node/element budget
checks, origin metadata and root observables. The strict selected affine API must
still refuse this stateful operation. Test rejection/atomicity first, then DC0,
AC j*omega and sinusoidal transient through the public API and original ngspice
deck. Preserve the original source, analysis and all observables. Compare RSpice
only at its actual reported analysis/output scope. Run appropriate properties,
mutation/coverage, actual Intel circuit/FP64 gates and StrictDoc parsing. No new
original gain until complete original execution/reference agreement is measured.

## Measured disposition

The bounded current law executes the unchanged original ddt.cir. Its voltage
agrees, but two startup current coordinates retain a maximum pi-ampere difference
from stock ngspice. No samples are excluded. Tightening the oracle's stopping
settings does not remove these two differences, unlike the five diode cases.
Treat those as different causes, not a common solved numerical problem.

An authored DC/AC counterexample also records that this pinned ngspice behavioral
DDT returns zero in AC while our controlled-charge network returns j*omega.
Independent Cartesian AC and positive-time sinusoidal tests validate the network
law; they do not establish ngspice behavioral-source compatibility. The AC
semantic gap remains open. The finite startup bootstrap test is not a global
interpolation guarantee, and this active controlled network has no passive
negative-capacitance qualification. No original-default gain is earned here.

The pinned RSpice conformance helper reports all five diode originals passing,
but its default two-percent relative comparison differs from this cohort's
1e-4 current and 1e-6 capacitance relative bounds. That is useful execution
evidence, not proof of strict parity. Preserve the frozen comparisons and do not
silently loosen either tool's criteria. Raw diagnostics and commands are in
E:/Artifacts/Spice-diode-diagnosis-20261202T011154Z; bounded evidence is in
evidence/behavioral-derivative-20261202.json.
