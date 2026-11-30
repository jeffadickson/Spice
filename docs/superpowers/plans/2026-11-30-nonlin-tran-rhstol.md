# Transient RHSTOL Implementation Plan

> **For agentic workers:** Use superpowers:executing-plans to implement this plan inline, task by task. No delegation is required. Check boxes only after observed results; this plan is not implemented functionality.

**Goal:** Execute supported root RHSTOL cards as an independent transient residual safety bound and measure additional unchanged original decks agreeing with ngspice.

**Architecture:** Keep generated syntax metadata, preparation, typed requests, runtime convergence and result reporting separate. Add a strict raw infinity-norm gate alongside existing physical floors; absence preserves existing behavior. The initial DC operating-point policy and selected linear provider remain independent.

**Tech Stack:** Existing Rust, C#/.NET SDK pin, ANTLR, xUnit/FsCheck, cargo-mutants/Proptest, Stryker.NET, StrictDoc and external ngspice/RSpice references; PowerShell orchestration with E: artifacts.

**Spec:** [Draft requirements](../../nonlin-tran-rhstol-plan.sdoc) and [source assessment](../../nonlin-tran-rhstol-plan.md). Read both, applicable repository instructions and actual source before implementation. Runtime production checkpoint is bbf1b6e; this documentation adds no support.

## Task 1: observable core behavior before parser admission

- [ ] Check checkout/branch/remotes, live workers, source hashes and E: output settings. Acquire the exclusive triage lease. Reuse installed tools; normal owned Cargo artifacts were cleaned after the last coverage run.
- [x] Add failing direct/configured Rust tests in a focused `tests/transient_raw_residual.rs` module. Use a resistor/tiny-diode source transition around 1e-13 with requested bound 1e-14 to isolate the new gate from the existing 1e-12 current floor. Verify the witness is not masked by initialization, grounding seeds or another guard.
- [x] Add exact-bound, previous/next-representable, multi-row infinity-versus-two-norm, NaN/infinite/nonpositive bound, absent-option and initialization-isolation controls. Keep larger physical floors satisfied in threshold witnesses.
- [x] Retain the old runtime's structured unknown-field/admission refusal. If a new field carrier is required to compile the numerical test, add that carrier without the gate in the uncommitted worktree, then observe incorrect numerical acceptance before implementing convergence logic. A compile-only missing-field error is not the numerical red witness.
- [x] Add optional `raw_residual_inf_tolerance` to `configured::TransientConfig`, default None and omitted when absent. Keep it out of initial Newton policy. Extend internal dynamic Newton policy/entry points without changing the existing public Newton wrappers' absent-policy behavior.
- [x] In `newton.rs`, enforce the raw gate at actual convergence. Extract/reuse complete dynamic residual assembly for linear validation rather than Jacobian-times-state. Do not change the current/update floors, backend gates or device laws.
- [x] Cover all linear/nonlinear, BE/TRAP, coarse/fine, explicit-grid and restart routes in `configured.rs`; reject or boundedly retry failed trials before history publication. Report the optional effective bound in configured results.
- [x] Run the focused regressions/properties and inspect failed-trial history/observer output. Check backend selection remains explicit and absent-policy controls retain behavior.

## Task 2: generated-tree option to typed execution

- [x] Add failing `dotnet/Simulator.Frontend.Tests/NonlinTransientTests.cs` cases using original RHSTOL cards and a small executable authored witness. Separate syntax acceptance, preparation and execution assertions.
- [x] Extend `PrimitiveSyntax.cs`/`DeclarationExtraction.cs` using generated assignment nodes. Add `RequestedNonlinTransientPreparation.cs` for root-frame expression evaluation and atomic rejection of unsupported companions/scope/duplicates. Include control-block placement in scope tests; owner ID alone must not be assumed sufficient without inspection.
- [x] Add optional init properties to `Simulator.Client/Requests.cs` and the matching typed result in `Results.cs`; preserve absent-field wire compatibility. Use XML documentation stating the unweighted convention and mixed MNA row dimensions.
- [x] Bind the value only to transient configurations in `RequestedAnalysis.cs`, preserve observations in `Simulator.RequestedQualification/QualificationSupport.cs`, and test the final evidence projection. An older engine must refuse an unsupported new field rather than silently discard it.
- [ ] Inspect other typed command/UI/MCP consumers for dropped settings or incompatible result contracts; keep missing runtime/UI coverage explicit rather than claiming it from client serialization tests.
- [x] Run managed tests, malformed/unknown/scoped/duplicate inputs and seeded FsCheck properties. Verify that a prepared request now exercises the actual new runtime bound; do not stop at a populated property.

## Task 3: qualification and publication

- [ ] Freeze exact producer inputs into separate immutable qualification/private mutable mutation snapshots. Capture unmutated executable hashes before instrumentation and clean owned packages before each separate mutation invocation.
- [x] Run relevant cargo-mutants/Stryker scopes, inspect causal failing test names and native invalid/timeout outcomes, and collect scoped line/branch coverage where supported. New-helper candidates are not frozen-original identities.
- [x] Run real StrictDoc parsing; update traceability with actual evidence and limitations, not proposed tests.
- [ ] Revalidate the frozen fifty input hashes and replay the affected unchanged originals against ngspice and RSpice using complete requested analyses and physical signal maps. Preserve unavailable or failed references and new downstream blockers.
- [x] Run the full corpus to preserve prior agreements, then normal Intel circuit and independent FP64 gates using the trusted 5889 provider (or a separately qualified replacement). Keep raw artifacts on E: and ordinary memory management with Windows.
- [ ] Measure comparable entry-point timings and disclose differing reference boundaries. Update actual deck counts/burndown and issue #68; do not count the authored witness, syntax acceptance or changed controls as a new original agreement.
- [ ] Review end to end, commit each coherent verified slice with skip-ci and push the development branch. Preserve main and CI policy. Update the active automation and bookmarks, then release the lease.

Implementation checkpoint: see `../../transient-raw-residual.md` for actual evidence, incomplete qualification scope, failed attempts and unchanged 1/50 original-deck result. Unchecked entries are not claims of completed coverage.

Fifty input hashes and LU/Faer/ngspice were rechecked this checkpoint; the RSpice upstream fifty run remains historical, so the combined replay item remains open. No new three-way speed claim is made.
