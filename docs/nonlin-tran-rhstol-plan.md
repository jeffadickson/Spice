# RHSTOL: source decision and implementation plan

This is a source-backed implementation plan, **not implemented option support**.
The existing fifty-original cohort remains **1/50 agreeing, 49 open**. Rechecking
all fifty hashes found RHSTOL cards in 43 inputs. The prior runtime replay reached
it as the first barrier in 33; other cards mask it in additional inputs. Removing
one admission barrier will not establish 33 or 43 new agreements.

## What the option means

The [Xyce 7.7 reference table](https://xyce.sandia.gov/files/xyce/Xyce_Reference_Guide_7.7.pdf)
labels RHSTOL with a two-norm. Source inspection must distinguish this from the
actual stopping test. At Xyce commit
`369a7be860d0d55b147d7fe5defd47c992439859`, the
[NOX test](https://github.com/Xyce/Xyce/blob/369a7be860d0d55b147d7fe5defd47c992439859/src/NonlinearSolverPKG/N_NLS_NOX_XyceTests.C#L308)
uses the unweighted infinity norm when masking is disabled. Its
[normal-convergence predicate](https://github.com/Xyce/Xyce/blob/369a7be860d0d55b147d7fe5defd47c992439859/src/NonlinearSolverPKG/N_NLS_NOX_XyceTests.C#L425)
requires strict residual and weighted-update inequalities. The two-norm is also
computed, but used for other tests/rates. A tiny-residual transient shortcut is
a separate path. The
[alternate damped solver](https://github.com/Xyce/Xyce/blob/369a7be860d0d55b147d7fe5defd47c992439859/src/NonlinearSolverPKG/N_NLS_DampedNewton.C#L1313)
uses an inclusive maximum-norm comparison in its normal-convergence predicate.
These are source observations, not an executed Xyce qualification or a claim
about every solver configuration/version.

The pinned RSpice source (`29c28a022625fd7cc2c56ead1cce2d3066663074`,
`crates/rspice-core/src/engine/transient/residual.rs`) also uses a strict raw
infinity-norm check in its Xyce transient branch. It retains a different scaled
policy in other dialects. Copying a norm label from the manual or applying our
current row-scaled norm against RHSTOL would therefore implement another policy.
No external GPL implementation source is copied into the product by this plan.
Full inspected reference files remain only in the local E: research artifacts.

Finite binary64 arithmetic witnesses, at bound 0.01:

| Residual | Infinity norm | Two-norm | Strict infinity decision |
|---|---:|---:|---|
| (0.008, 0.008) | 0.008 | 0.01131370849898476 | accept |
| (0.01, 0) | 0.01 | 0.01 | refuse |
| (previous representable value below 0.01, 0) | 0.009999999999999998 | same | accept |
| (next representable value above 0.01, 0) | 0.010000000000000002 | same | refuse |

These calculations distinguish candidate predicates. They are not execution of
either simulator or tests of an implemented product feature.

## Complete vertical slice

1. Extend generated-tree metadata in `Simulator.Syntax/PrimitiveSyntax.cs` and
   `DeclarationExtraction.cs`; do not add a text scanner/lexer. Add a root
   preparation adapter alongside `RequestedTimeintPreparation`. Evaluate the
   expression once; refuse unknown companions, duplicates, invalid values and
   unsupported scope before execution. Preserve source ranges and refusals.
2. Carry an explicitly named optional raw infinity-residual tolerance through
   `Simulator.Client/Requests.cs`, `RequestedAnalysis.cs`, the Rust configured
   request and typed result contracts. Preserve absence/default serialization
   and report the effective convention. RHSTOL is not CurrentAbsoluteTolerance.
   Applying a transient card to the initial DC Newton policy is incorrect.
3. Trace all stop decisions in `newton::solve_dynamic_step`: keep existing
   scaled residual and update floors, add the independent strict raw gate, and
   never return a candidate merely because a line search accepted it. Preserve
   all coefficients, selected backend and numerical failure diagnostics.
4. Cover the separate linear stepper and all coarse/fine, explicit accepted-grid,
   trapezoidal/source-corner restart paths in `configured.rs`. A check only in
   the nonlinear branch or only at published endpoints leaves gaps. Reuse the
   complete dynamic residual assembly, including charge/history and source rows;
   do not approximate it with affine Jacobian-times-state or output current.
   Bounded adaptive rejection must retain committed state/RHS and source history.
5. Add isolated independent tests before implementation: exact/adjacent bound,
   infinity versus two-norm, invalid values and absent-policy controls. Keep
   current physical floors satisfied so a second guard does not mask the gate.
   For an observable public-path witness, use a tiny source transition on a
   resistor/tiny-diode circuit: residual around 1e-13 passes the existing 1e-12
   current floor, while a requested 1e-14 bound must force a Newton correction.
   Check initialization isolation, BE/TRAP, linear and adaptive paths, rollback,
   backend selection and reported bound. This witness is proposed, not executed.
6. Rebuild fresh immutable qualification and private mutation snapshots with E:
   outputs. Run focused managed/Rust properties and malformed inputs, real
   StrictDoc parsing, selected Stryker/cargo-mutants and scoped coverage. Attribute
   new-helper mutations separately from frozen-original identities. Replay the
   affected unchanged originals against ngspice/RSpice, retain full requested
   analysis/signal maps, then rerun the full corpus and Intel gates. Record actual
   new agreeing originals, failures, unavailable references and timings before
   committing an implementation claim.

This intentionally adds a requested safety bound while retaining our stricter
physical checks; it does not claim complete Xyce stopping-policy equivalence or
adopt its machine-precision shortcut. Draft requirements are in
`nonlin-tran-rhstol-plan.sdoc`. No numerical defaults or parser admission changed
in this checkpoint. Code coverage, mutation/fuzz execution and simulator timings
were not collected for a documentation/source-review checkpoint; the existing
runtime measurements remain historical and must not be reported as new runs.

Raw pinned references, fifty-input hash/card inventory and arithmetic witnesses:
`E:/Artifacts/Spice-rhstol-contract-20261130T040638Z`.

The executable task checklist is [the implementation plan](superpowers/plans/2026-11-30-nonlin-tran-rhstol.md).
Real StrictDoc parsing passed for 159 documents and 719 unique UIDs.

Implementation update: the bounded raw infinity cap is now implemented. Actual
checks, remaining model/controller barriers, failed attempts and unchanged
original-deck counts are recorded in [the implementation checkpoint](transient-raw-residual.md).
The historical source-review-only measurements above remain historical.
