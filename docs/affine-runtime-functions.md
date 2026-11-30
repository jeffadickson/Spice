# Affine runtime function preparation

The existing scalar evaluator could call `.func`, and the existing nonlinear
compiler could bind runtime arguments, but the affine adapter could not see a
physical probe hidden inside a function body. These are distinct dispatch paths.
This change connects generated function syntax to the existing affine IR.

For example, `.func f(p) 'v(p)+p'` with `f(17)` means the voltage of the physical
node named `p`, plus 17. It does not rename that node to `17`. The same distinction
applies to branch names in `i(vp)`. Scalar actuals are evaluated once during
preparation; runtime arguments continue through the separately qualified
single-control compiler when applicable.

This reuses the selected ANTLR grammar, immutable declaration catalog and scalar
evaluation engine. A new parser, dependency or simulator runtime is unnecessary
for this integration gap. Function names use definition lookup scope; free
numeric values use the actual caller frame. Probe-free scalar branches retain
short-circuit evaluation. A transitive syntax scan prevents an inactive runtime
probe from being hidden by scalar folding. Numeric formals named time, temper
or hertz remain scalar. Expanded diagnostic/probe ranges conservatively identify
the whole original call expression; they do not claim a precise generated-token
location.

Requirements are in [the StrictDoc contract](affine-runtime-functions.sdoc).
Evidence is in [the bounded checkpoint](../evidence/affine-runtime-functions-20261130.json).
Native numerical comparisons use unchanged original inputs and all mapped root
observables. Requested analysis agreement remains separate from control-loop,
console-report and complete deck-program parity. No input rewriting, omitted
numerical analysis or relaxed tolerance earns a new original-deck gain.

The current checkpoint adds one original deck to the frozen cohort: 13/50 agree,
18 execute, five execute but remain unqualified and 32 refuse preparation. The
original OP compares all 68 mapped observables on CPU LU, Faer and actual Intel.
The authored `examples/qualification/affine-runtime-functions.cir` independently
checks OP, AC and transient: six signals and 81 native transient coordinates.
It earns no original-deck gain. Full replay completed in 565.938 seconds.

The public warmed workflow measured 206.13 ms versus 83.85 ms for the RSpice
parse/child probe and 42.76 ms for the complete original ngspice program. Prepared
native-only execution measured 46.30 ms. These are unequal scopes and reused
Debug/core executables; preparation still matters and no release speedup is
claimed. The RAW-based timer cannot qualify a program that quits before writing
batch RAW; its null result is retained separately from the successful original
ngspice program timing, which reports all 15 internal checks passing.

Verification includes 24 focused cases, 64 seeded FsCheck examples, the broader
frontend/syntax suites, four Pester path-admission tests, real StrictDoc parsing,
Intel circuit/FP64 gates and managed line/branch coverage. Stryker instrumentation
rolled back the macro owner and supplies no score. Three named binding faults
were separately replayed in a private snapshot and caught by intended tests;
this is finite causal evidence, not a substitute mutation score or formal proof.
