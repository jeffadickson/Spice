Numerical and provider scope
============================

The current linear model uses SI resistor, capacitor, inductor and independent
source values. A bounded Shockley diode supports analytic current/Jacobian
evaluation, damped Newton DC, bias-linearized AC and backward-Euler dynamics.
Other model families and broader integration policies require separate contracts.

An explicit ``diode_with_capacitance`` profile composes Shockley conduction with
constant Q=C*V, dQ/dV=C and E=C*V²/2. Positive farads are mandatory; the legacy
diode wire shape remains separate. Its ``i_conduction(id)`` observable excludes
displacement; constrained source branches provide independent total-current
evidence. DC, biased AC, legacy and configured BE have finite tests. Nonlinear
configured trapezoidal is explicitly unsupported. No depletion, transport or
temperature-dependent saturation law is implied. The bounded importer accepts
CJO/CJ0 only with explicit M=0 and zero supported RS/TT. Typed usage is in
``examples/TypedCharge.cs``; its C# DTO remains subject to engine validation.
Core typed serialization uses explicit generated type metadata. Client trimming
and NativeAOT analyzers are enabled. A Windows x64 NativeAOT publish-and-run check
of TypedCharge verifies independent branch equations; this finite example is not
whole-SDK or cross-platform AOT qualification. Development helpers still execute
managed and real StrictDoc/Sphinx require their documented Python runtimes.

Source continuation returns nominal excitation. Staged Gmin removes its shunt
before returning the physical solution; explicitly requested fixed Gmin remains
reported. Finite norms, computed tolerance scales, provider correction dimensions,
terminal error classes and representable recovery progress are checked.

``NewtonOptions.absolute_tolerance`` / C# ``AbsoluteTolerance`` remains a
validated legacy wire field. Dimension-aware convergence uses the explicit
voltage/current tolerances, not this unitless field. Retaining it supports
existing requests; users should set the dimensioned tolerances explicitly.

Faer 0.24.4 and nalgebra 0.34.1 remain the CPU dependencies. Direct sparse DC
assembly is implemented. AC now assembles complex CSC directly from G and Q,
including diode incremental conductance after bounded DC bias. Faer accepts a
genuine complex RHS with one factorization per frequency; independent sparse
backward-error checks reject bad provider results. Analytical RC generation and
terminal-failure contracts cover a finite domain; named ngspice resistor/lowpass
and original RLC/VCCS comparisons add finite external evidence.
Prepared complex factor reuse remains unimplemented.
Configured linear BE/trapezoidal and legacy linear BE now assemble CSC directly.
Faer prepared real factors own canonical numerical identity; configured stepping
retains two exact-step systems and verifies each returned vector independently.
An exact binary RC example requires one factor and three reuses. Adaptive and PWL
finite cases exercise rejected-history isolation and changing RHS values.
Named RC ramp and signed RLC decay comparisons against ngspice add finite transient evidence with explicit interpolation/print limits. Exact empty numeric rows/columns fail before faer factorization; this is not a general rank test. Wider model profiles remain active campaign work.
Dense fallback/reference paths retain the
256-unknown bound. No GPU implementation, global convergence, full SPICE parity,
large-circuit performance or production qualification is claimed.

Consistency checks and finite oracle sweeps provide evidence within their stated
domains; they do not bound every physical/model error. Preserve failures and
unsupported outcomes rather than substituting zero or hiding provider errors.

Uniform transmission-line profile
---------------------------------

Generated four-terminal O/LTRA models support exact positive-R DC and AC.
The configured positive-L, G=0, operating-point-initialized transient extension
uses an explicitly selected ABI3 model-only host. Rust retains accepted histories
and the chosen global solver. History-free legacy transient/audit operations,
RC transient, unsupported model policies and generic tolerance cards that cannot
reach the native kernel remain refused. Native cache and trial capacities count
against the logical request budget; Windows still manages process memory.

Bounded authored CPU/Intel history fixtures pass. The original adaptive-grid
LTRA request still exhausts its history budget, and a native delayed-knot current
discontinuity is retained as a failing diagnostic. No new original agreement or
distributed energy closure follows. See ``docs/ltra-runtime-plan.md`` and
``native/ltra-host/verification-abi3.md`` for scope and reproduction.

Larger bounded circuit-node profile
-----------------------------------

Managed preparation and native validation admit1024total nodes including ground.
CPU matrix/CSC and compiler interfaces retain1535joint voltage/branch unknowns.
Element capacity is4096; source-override and analysis
budgets are separate. Callers can retain tighter preparation budgets. Invalid
indices and over-limit cardinalities still fail before assembly or publishing a
partial request. These finite bounds do not qualify arbitrary large nonlinear
circuits or imply a performance improvement.

The Intel provider retains its256-unknown real/complex profile and explicitly
refuses larger systems before dispatch. Larger CPU admission does not enlarge
the native GPU module or select a CPU fallback. Reporting admits2048input vectors
and256nonnegative integer foreach items while preserving independent execution,
vector, program, plot and plot-cell limits. Original-deck evidence and remaining
blockers are maintained in ``docs/node-capacity.md`` and its bounded evidence.

BSIM1 DC profile
----------------

The level4 model preserves native parameter units, scalar kinds and all drain/source
prime nodes. Its model-only native current/Jacobian boundary feeds the independent
Rust Newton/MNA runtime. AC and transient analyses are explicitly refused. The
unchanged501-coordinate original passes the CPU comparison for all24 mapped
observables (12024 checks). This is one CPU original gain, not arbitrary model or
GPU qualification. The full Intel original exceeded a30second child deadline on
coordinate1; that unchanged coordinate completes separately in36.24seconds with
two real GPU solves. No CPU fallback or tolerance change is included. See
``docs/bsim1-runtime-plan.md`` and ``evidence/bsim1-runtime-20261202.json``.
