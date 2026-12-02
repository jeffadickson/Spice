# Uniform LTRA DC/AC and accepted-history transient integration

A generated O header binds four ordered terminals P,N,P2,N2 and a typed LTRA
model. R>0,C>0,L>=0,LEN>0,G=0 is the admitted subset. Per-unit-length coefficients
must use the same length unit as LEN; the wire does not infer a physical length
unit from a bare SPICE number. The core uses SI electrical quantities.

The DC model is the differential-port series conductance 1/(R*LEN). Independent
negative terminals remain independent. AC uses the exact telegrapher two-port
Y11=Y22=Y0*coth(z),Y12=Y21=-Y0*csch(z), where Y0=sqrt(jwC/(R+jwL)) and
z=LEN*sqrt((R+jwL)*jwC). A small-z sixth-order expansion avoids cancellation;
decaying exponentials avoid hyperbolic overflow for long lines. Nonfinite
coefficients refuse. Existing sparse selected providers solve the complete matrix.

No lumped ladder or foreign solver is introduced. Configured OP-initialized
positive-L transient now uses an explicitly selected trusted ABI3 model host;
legacy/history-free entry points and public audits without accepted history
remain refused. Seven bounded positive history fixtures, including actual Intel
TR source-current checks, pass. The original adaptive LTRA request still exhausts
its logical history budget; the delayed-knot model limitation is recorded below.
No original TRAN gain is claimed. The last full50 checkpoint retained20agree/
29execute; a fresh cohort gate is required before carrying those results forward.

The following DC/AC assessment and evidence sections retain the historical
checkpoint scope; the later execution sections describe the current extension.

## Reuse assessment

The complete stock ngspice executable at pinned source
`e8285746c73a8229cf922487c8ccfcf6bea61bce` already executes the six original
line-family inputs. Parent retained fresh oracle provenance under
`E:/Artifacts/Spice-line-oracles-20261202T063137Z`. This supports reuse as an
independent oracle, not substitution of the product's runtime. SpiceSharp and
SpiceSharpParser remain full-solution alternatives from the earlier recorded
reuse assessment; this slice preserves the user's existing architecture decision.

The ngspice LTRA files are model-only reuse candidates. `ltraacld.c` documents
exact port equations; this slice implements those mathematical equations directly,
without importing native source. `ltraload.c`, `ltramisc.c`, `ltraacct.c`,
`ltratemp.c` and `ltradefs.h` require explicit CKT history/state ownership for
transient reuse. Root COPYING identifies Modified BSD with listed exceptions;
LTRA source headers name Regents of the University of California and Jaijeet S.
Roychowdhury. Any future redistributed subset must retain its exact notices and
file/license provenance. The RSpice inspection pin29c28a0 is restricted personal
use and supplies behavioral guidance only: no RSpice code is copied.

The native history prototype is separately owned/qualified before integration.
The future runtime must retain accepted terminal V/I and time histories; evaluate
trials without publishing them; commit only accepted points; discard rejected
trials; initialize from the actual operating point; handle delayed interpolation
and breakpoints; and audit complete terminal currents without inventing stored
energy. A native lifecycle prototype is not full original-deck parity.

## Verification scope

`tests/ltra_contracts.rs` starts RED before model/element existed. Contracts cover
independent DC common modes, DC-limit AC, stable tiny/large complex propagation,
invalid model/frequency admission, exact sech transfer, seeded96 property cases
(ChaCha seed byte42 repeated32) for passive eigenconductance and exact two-section
cascade. Authored RLC values come from separate pinned stock ngspice stdout:
its rounded seven-digit values support an8e-8 reference-rounding bound only;
full coordinator comparison is a separate evidence gate. AC audit verifies
terminal accounting using the production admittance; it is not an independent
line-law implementation. Stable Rust branch coverage is unavailable.

Raw run: `E:/Artifacts/Spice-ltra-20261202T063125Z`. Exact final counts, tool hashes,
coverage and mutation outcomes belong in the accompanying evidence after they
finish. Do not infer them from this plan or a still-running log.

## Executed bounded checkpoint

Fresh post-review native8 LTRA,6 admission and5 existing AC tests pass. The8 tests
include actual Intel RLC frequencies and96 seeded cascade/passivity cases. The
separate actualIntel numerical gate16/16 and FP64 fault/NaN/shape probe pass on
Intel UHD Graphics630, driver31.0.101.2141. No deck/GPU speed benefit is claimed.
Native scoped line coverage is116/118lines98.305%; stable Rust branches unavailable.
Two selected cargo-mutants27.1.0 changes are causally caught after a6-test clean
baseline. Their frozen Model functions exactly match current functions; the frozen
six-test snapshot predates later AC-base/power regressions and is not the whole
current source. General native mutation/fuzz coverage remains unavailable.

Managed frontend1635pass62skip; syntax662pass1skip; source-generated wire1pass.
FsCheck64 Replay2873,2026120201; selector100%line98.38%branch. Stryker native
score50%: one killed and one scoped-equivalent survivor, raw outcomes unchanged.
The final full client suite97/97passes using the fresh executable and an explicitly
staged transport fixture in E artifacts. Earlier unconfigured/missing-fixture
attempts remain failures, not qualifying evidence. The existing test build target
assumes the conventional output directory; manual E staging is a tooling limitation.

A simulated read-only review found and led to fixes for lost small loads during AC
DC-stamp subtraction, direct public linear-step transient bypass, and finite DC
power overflow. Added native regressions fail before and pass after each relevant
correction. AC now retains a separately compiled line-free conductance base and
adds exact AC line values without subtracting already rounded global coefficients.
A second focused source review found no remaining material issue; it ran no builds.

Exact source hashes, executable229db8a0e214f563f9ee747cef0db6196bf1eede43f47aa30f0ea648f8225429,
commands, counts, raw report links and scope limitations are in
`evidence/ltra-runtime-20261202.json`. Native model-only history proof and stock
oracle-grid replay are separate evidence, not product transient admission or an
original-deck gain. Full frozen50 replay completed in548.4621329s:20agree(all retained),29execute,9strict differences,19preparation refusals,2execution failures and0unattempted. Source-content provenance and all recorded source hashes were rechecked unchanged. This DC/AC slice adds zero original transmission agreements because their requested transient remains explicitly refused.

Documentation gate: StrictDoc0.30.4 parses183root documents,792unique IDs and457resolved parents. The native history requirements file outside docs is separately parsed by the same SDReader and excluded from those root counts. Sphinx9.1.0 builds engineering/API HTML with warnings as errors. These are grammar/documentation checks, not behavioral requirement closure.

Future history acceptance must include a genuinely biased5V DC line with zero differential-port current and independently shifted common modes, preserving that state without a launch or charge jump. The zero-initial-state matched-line oracle diagnostics and arbitrary-history ownership tests do not establish this biased-state behavior. Route native future delayed-corner hints in addition to source corners; the original15.9ns source edge and approximately1.04ns line delay (arrival near16.94ns) require distinct events. Preserve actual model controls and trusted module path/hash in requested-job provenance. For TR companions, reconstruct old line current from accepted history rather than evaluating the new trial conductance at the old state.

Fresh final review-fixed library regression:64/64passed with intel-opencl enabled,0failed/ignored; final-library.log retains the executed result.

# Accepted-history LTRA Transient Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox syntax for tracking. Parent freezes production through its checkpoint commit; no implementation starts until explicit release. This is the next active implementation, not an assessment-only stopping point.

**Goal:** Execute both unchanged original LTRA MOS-driver TRAN decks through the existing Rust/.NET entry point and compare complete requested maps with stock ngspice, preserving every prior original agreement.

**Architecture:** Reuse only the pinned native LTRA model behind a new versioned immutable trial boundary. Rust owns accepted histories, Schur reduction, selected global solver, nonlinear step control, event scheduling, audits, results and cancellation. No legacy solver/runtime or restricted RSpice source is linked/copied.

**Tech Stack:** Existing Rust/num-complex/sparse providers, ngspice LTRA UC/Modified-BSD model source pinned e8285746c73a8229cf922487c8ccfcf6bea61bce, C native owner, generated ANTLR C# frontend/client, StrictDoc, Proptest/FsCheck, actual Intel gates.

**Spec:** docs/ltra-runtime.sdoc LTRA-TRANSIENT-002 and children; native/ltra-host/requirements.sdoc LTRA-HISTORY-001/002/003; docs/architecture.sdoc and development-standards.sdoc. ABI1 model-only evidence is historical and does not qualify the new controller contract.

## Global constraints

- Wait for parent source-freeze release and verified DC/AC checkpoint commit. Inspect actual status/HEAD and preserve unknown work before edits.
- Keep ordinary and mutant targets separate; acquire existing work lease and canonical endurance probe, E artifact root and bounded jobs. No general memory caps.
- Exact original inputs, all requested analyses/observables, existing numerical bounds and selected provider remain authoritative. Zero-fill, omitted analyses, topology shortcuts and authored gains are prohibited.
- First configured transient profile: existing positive R,C,LEN and now strictly positive L, G0; actual OP initialization, no UIC/explicit distributed initial state. RC DC/AC remains supported; RC transient and legacy zero-initialized Analysis::Transient remain explicitly unsupported until independently implemented.
- Original controls REL=1, STEPLIMIT, COMPACTREL=1e-3, COMPACTABS=1e-14 must travel as typed settings and affect their actual native fields/controller policy. Reject unqualified control profiles atomically.
- Report model-law validation, controller checks, oracle-grid replay, finite scenarios, coverage, mutations and original gains separately. No distributed stored-energy closure or universal convergence claim.

## Review focus

1. A candidate crosses a delayed event: return earliest event AFTER LAST ACCEPTED time, clip and reevaluate; do not silently step across it.
2. Initial differential ports are both5V with different common modes: preserve equilibrium and capacitor charge without a phantom launch.
3. Voltage-clamped ends conceal line-history current error: include reconstructed I1/I2 in adaptive acceptance, not merely MNA voltage error.
4. Failure/cancellation after the fine midpoint: discard both tentative line records and expose no unaccepted observer sample.
5. Missing/stale/wrong-ABI native module: fail explicitly and bind actual executed path/hash, controls and source inventory to the requested job.

## File and ownership map

- Modify native/ltra-host/lib.rs, provider.c, Build.ps1, proof.c and requirements.sdoc: typed ABI2 model controls, safe step and after-accepted event semantics; keep native source notices and build manifests.
- Modify Cargo.toml/Cargo.lock: add existing local spice-ltra-host dependency, no foreign runtime.
- Create src/ltra_history.rs: immutable accepted records, model-only native calls, checked local Schur reduction, trial-plan construction and physical endpoint currents.
- Modify src/compile.rs only for a private complete numerical trial-plan constructor if needed. Use existing line-free conductance base; never subtract a rounded global DC line sum.
- Modify src/configured.rs and src/adaptive.rs: line-aware coarse/fine forks, controller event/step caps, error and retained scalar budgets, accepted current sidecar. Keep no-line dispatch/results unchanged.
- Modify src/audit.rs/src/audit_configured.rs and src/api.rs: internal history-aware configured audit and current publication, public history-free refusal retained, model lineage and trusted module identity.
- Modify dotnet/Simulator.Client/Requests.cs and generated frontend binding/preparation/requested analysis: optional typed history controls and real configured admission; preserve old four-field electrical LtraModel and existing source-compatible constructors where possible.
- Modify dotnet/Simulator.RequestedQualification/RequestedCorpus.cs and relevant provenance tests: include SPICE_LTRA_HOST path/hash and native owner inputs; extend CLI capability/profile output where that inventory is maintained.
- Test in tests/ltra_history.rs plus focused module unit tests where private trial interfaces are required; extend managed LtraTests/LtraWireTests and provenance negative contracts. Keep independent helper scripts/Probe-LtraHistory.cs, Compare-LtraHistory.cs, Test-LtraHistory.ps1 as model-only checks.

## Task1: Versioned native controls and event/step contract

- [ ] RED: add a trial whose interval crosses an already accepted delayed corner; ABI1 suppresses the required event because provider.c initializes break floor to trial_time. Assert accepted_time < breakpoint < candidate_time.
- [ ] RED: wrong ABI2 module, NaN/duplicate/past histories, nonfinite/invalid model controls and a requested step above the safe cap refuse with typed failure categories, not a generic successful matrix.
- [ ] Define ABI2 exactly (version0x00020000), appending typed control fields/flags and returning maximum_step alongside matrix/rhs/breakpoint/delay. Old DLL must be rejected by the new owner even if symbols match.
- [ ] Set breakpoint eligibility relative to last accepted history time, including events inside the candidate interval. Preserve infinity only for no future event. Native calls stay pure; rebuilding scratch arrays cannot append acceptance.
- [ ] Restore actual default truncDontCut=false and bind LTRAstLineReltol/Abstol from compact controls. Expose the model's LTRAmaxSafeStep when applicable, combined with STEPLIMIT's delay cap.
- [ ] Source distinction: ltra.c describes STEPLIMIT as0.8delay, but pinned ltratrun.c actually caps at delay. Follow and cite executed pinned source, not the stale table description. For RLC default !truncDontCut, ltratrun.c also caps to LTRAmaxSafeStep, independent of NOCONTROL.
- [ ] COMPACTREL/ABS are NOT wholly inert when CKTtryToCompact=false: they feed ltratemp.c's maximum-safe-step search. CKTtryToCompact=false disables only accepted-history compaction; disclose that setting and retain history.
- [ ] Re-run300-record ownership proof plus independent native accepted-grid stock comparison against the new ABI2 DLL and exact controls; collect native owner/provider coverage separately. Keep ABI1 evidence unchanged and scoped.
- [ ] Review native ownership, array/index limits, ABI layout and dependency/license provenance, then make a coherent verified commit under the active task cadence.

## Task2: Checked Schur trial and accepted endpoint records

**Interfaces (private initially):** `LineSession::new(plan, trusted_path) -> SimResult<LineSession>` owns immutable native models/topology. `LineHistory::from_operating_point(time0,state) -> SimResult<LineHistory>` owns one initial record per line. `LineSession::trial(history, endpoint_time) -> SimResult<LineTrial>` returns candidate coefficients and future-event/safe-step hints. `LineTrial::endpoint(state) -> SimResult<LineFrame>` reconstructs physical I1/I2 and validates native constitutive equations. `LineHistory::fork_append(frame)` returns a new accepted-prefix candidate; it does not mutate its input.

- [ ] RED: independent6x6 local native stamp versus reduced nodal equations on driven/loaded four-terminal fixtures; reciprocity/common-mode shifts, nonzero R and positive L; reject singular/nonfinite local current block.
- [ ] Partition local native stamp in order [V1+,V1-,V2+,V2-,I1,I2]. Let rows4/5 be B*V+D*I=f. Solve I=M*V+k with M=-D^-1*B, k=D^-1*f using checked scaled2x2 algebra or the established bounded reference primitive; validate back-substitution. Never call a foreign global circuit solver.
- [ ] The first FOUR native rows are GLOBAL KCL contributions, not four standalone zero equations. Map their current-incidence coefficients into global nodal rows, including repeated physical nodes and omitted ground slots. Independently validate terminal-current antisymmetry and rows4/5 residuals.
- [ ] Construct a private trial plan from the retained line-free conductance base plus native Gtrial and keep all compiled nonlinear/charge companions, branch order and node identities. Do not silently remove physical terminals or mutate the original compiled plan.
- [ ] Return endpoint physical line currents and time exactly; store original trial constitutive data or replay identity needed by later audit. New private records carry finite checked values and stable line IDs.
- [ ] RED/GREEN biased5V equilibrium with different negative-terminal commons, nonzero-load DC drop/current, and source-override-at-zero initialization. Initial terminal currents come from actual DC law, not guessed zeros. Reject explicit/UIC initial-state requests whose distributed state is unspecified.
- [ ] Verify small/large/ill-conditioned cases, randomized terminal common-mode transformations and malformed local blocks; review before controller integration.

## Task3: Configured controller forks, TR conventions and events

- [ ] RED: one accepted history prefix produces repeatable coarse/half/fine trials; rejected coarse/fine attempts, cancellation and observer failure leave committed histories unchanged. Fine trial uses a fork containing its tentative midpoint, never the coarse endpoint.
- [ ] RED: independently balanced BE/TR capacitor-plus-line witness. If line current law is I(t)=Gtrial*V(t)+k(t), set current RHS to rawRHS-k(t). For TR set old RHS to rawOldRHS-Iaccepted+Gtrial*Vold, so the existing old conduction residual equals the ACTUAL accepted line current. Reusing the new trial history offset for the old endpoint is incorrect.
- [ ] Attach LineSession/LineHistory only to configured profiles with lines; preserve old no-line stepper/cache path. Model-only native coefficients are immutable during each Newton solve; selected LU/Faer/Intel remains the global solve provider. Include line contributions in raw residual gates.
- [ ] Before trial solve, combine source/authored/native delayed events and native safe maximum step. Clip to earliest event >time; if evaluating a candidate discovers an internal event, discard/retry at that event without acceptance. Explicit accepted grids that omit a required interior event or exceed the native safe cap must refuse rather than silently change the requested grid.
- [ ] Preserve source corner and delayed line corner separately, including the original15.9ns edge and approximately1.04ns propagation delay (arrival near16.94ns). Test multiple lines/event coincidences, adjacent representable times, startup and exactly-at-delay endpoints.
- [ ] Mark lines as dynamic even when compiled local Q is zero: memoryless_output must be false, and startup/restart policy must not infer no storage from Q alone.
- [ ] RED: voltage-clamped line ends have identical coarse/fine node voltages but different reconstructed I1/I2. Add line-current error using existing current_absolute/current_relative budgets. Use conservative normalized current difference (divisor1) unless a justified interpolation/error order is established; do not invent a Richardson order for the native convolution history.
- [ ] Count retained hidden time+six-value line records and accepted midpoints in the existing logical retained-scalar budget, including temporary forks as appropriate. This is a request resource budget, not a general process/RAM cap.
- [ ] Commit midpoint+endpoint records only after Newton, native constitutive, raw residual and adaptive gates all pass; append before observers are told a sample is accepted. Count actual solver calls, rejected attempts, native work and retained line records honestly.
- [ ] Integrate source/line restart information into existing IntegrationReport without reporting the line as memoryless or a cache hit when no prepared factor was reused. Review rollback and TR old-current invariants.

## Task4: History-aware physical audit and API current sidecar

- [ ] Extend ConfiguredResult with an internal line-history sidecar covering EVERY accepted subinterval, including fine midpoints independently of publication policy. Time alignment must remain exact when api.rs expands retain_adaptive_midpoints; do not locate records through approximate interpolation.
- [ ] RED: independently KCL-balanced but constitutively inconsistent line current is rejected; a native-constitutive-consistent line with wrong terminal current sign also fails global KCL. Test all four terminals and nonzero commons.
- [ ] Add an internal `configured_step_with_line_history` path; the existing public history-free configured/BE audits continue to refuse LTRA. Avoid synthesizing extra Current elements that could collide with names or double the element budget.
- [ ] For BE KCL use endpoint Inew. For TR KCL use0.5*(Iold+Inew), matching other element endpoint conventions. Audit the native rows4/5 against endpoint physical V/I, using a separate native replay where appropriate; this is model-law consistency with a reused model, not an independent second physical implementation.
- [ ] Keep all existing source/voltage/capacitor/MOS companion physical checks and raw residual bounds. Mark distributed line stored-energy/global energy checks NotChecked with an explicit reason, not measured zero. Terminal KCL and constitutive checks must remain measured and failure-enforcing.
- [ ] Publish unambiguous line port current signals (I1/I2 entering positive ports) with SI amps if exposed; preserve source current and full original voltage maps. Extend adaptive/current-observer tests for these derived signals.
- [ ] Add CLI API tests of complete configured success/failure/cancellation, midpoint publication, fault injection and unknown/missing sidecar rejection. No external transient admission is enabled until this task and task3 pass together.

## Task5: Generated frontend controls, supported admission and provenance

- [ ] Preserve electrical `LtraModel` four-field shape. Add an optional typed `LtraHistoryControls` element property (omit when default/absent) and compatibility constructors as appropriate; do not add an untyped parameter dictionary or homemade lexer.
- [ ] Bind generated model/card metadata for REL/ABS/STEPLIMIT/COMPACTREL/COMPACTABS to exact native control fields. Reject unsupported flags/duplicates/conflicting selectors/UIC/instance IC atomically, retaining source ranges. Missing L still means valid RC DC/AC but unavailable first native RLC transient profile.
- [ ] Replace blanket requested TRAN refusal only for the implemented configured OP-initialized positive-L bounded profile. Keep legacy Analysis::Transient, RC transient, unsupported model controls/physics and all other line families explicitly refused.
- [ ] Add SPICE_LTRA_HOST to RequestedQualification's exact module path/hash inventory (RequestedCorpus.cs currently lists only VBIC, BSIM482 and Intel). Include native/ltra-host sources/build pins and actual ABI2 module identity in source/provenance manifests and CLI capabilities/lineage. No provider path is deck-controlled.
- [ ] RED/GREEN malformed controls, missing/wrong module, ABI1 module supplied to ABI2 runtime, changed DLL during qualification, generated four-terminal order, source-generated round trip and preserved DC/AC wire behavior. Re-run full managed frontend/syntax/client checks and selector coverage.

## Task6: Numerical qualification and original-deck gates

- [ ] Native module tests: biased equilibrium, matched LC analytical delay, full RLC stock reference, native-grid and independent integration-grid comparisons with all requested input/output/source-current channels. Keep coarse-grid corner mismatches as failures; do not weaken bounds or replace the original input.
- [ ] Runtime tests: LU/Faer authored line+capacitor+MOS configured circuits, direct BE/TR convention witnesses, prefix rejection/current-LTE/event tests and typed negative API profiles. Actual Intel routine gate and low-level FP64 probe plus authored line runtime comparison are separate mandatory numerical checkpoints.
- [ ] Run originals tests/transmission/ltra1_1_line.cir and ltra2_2_line.cir (verify actual frozen manifest spelling before execution) through Run-RequestedCorpus with explicit rebuilt engine. Compare ALL requested TRAN maps against pinned stock ngspice at unchanged bounds. The RSpice harness uses a different per-row validation contract: LTRA1 injects the native reference grid (locked_grid), while LTRA2 uses explicit measure gates. A strict CLI flag and zero reported mismatches do not establish ordinary full pointwise stock agreement, product agreement, or source permission.
- [ ] Collect fresh owned line/controller/audit Rust coverage (line/branch limitations explicit), managed line/branch coverage, native ABI2 provider coverage and selected causal native/managed mutants. Freeze exact sources, seeds, tests, function spans, module hashes and reproducible commands; keep ordinary and mutant cache ownership separate.
- [ ] Re-run all frozen50, preserving20 prior agreements and reporting execution versus agreement independently. Request read-only simulated review, address findings, rerun affected checks, parse StrictDoc/build Sphinx and commit the coherent verified transient slice. No general push/CI authorization is inferred.
- [ ] Only after actual LTRA original agreement, consider independent TXL/Y generated binding and length-spelling adaptation with original stock comparisons. Two TXL diagnostics currently differ from ngspice; do not claim alias parity. CPL coupled matrices remain a separate implementation.

## Proof, research and honest limits

The full ngspice solution already executes these original decks, but the user's chosen product boundary permits only model reuse, not a foreign solver/runtime. The ABI1 native owner and independent C# native-grid replay establish a useful model-only starting point. Their fixed-grid delayed-corner interpolation failures, omitted default maxSafeStep policy and after-trial event filter do NOT establish controller qualification.

A small Dafny candidate was considered: monotonic accepted-prefix append and rejected-trial noninterference. Rust's immutable prefix API directly expresses that ownership boundary; introducing generated C# into the Rust hot path would not fit this architecture. No Dafny proof is selected or claimed. Keep executable rollback/property/fault tests; a later independent C# helper trial may separately prove a bounded cursor property if it supplies concrete value.

No original gain, requirement closure, distributed energy guarantee, broad branch/mutation coverage, Linux support or performance improvement is inferred from this plan.

## Phase2 execution checkpoint, 2026-12-02

ABI2, typed controls/provenance, immutable history Schur companions, adaptive
current error, representable native-step caps and history-aware terminal audits
are implemented. Five qualified native-host runtime fixtures passed, covering
biased independent commons, source override, BE/TR delayed ramp, adaptive
midpoint publication and a binding non-dyadic native step limit. Distributed
energy remains NotChecked. These are authored checks, not original gains.

The first unchanged original-two run exposed unsupported MOS1 CJ/CJSW. Bounded
finite exact-zero density admission now prepares both originals while nonzero
density remains refused. The next unchanged original-two run prepared both but
failed Newton line search near NMOS gate 0.525V (VTO-PHI/2), at time
1.5920999948714763e-8s. Its complete raw/provenance record is retained under
E:/Artifacts/Spice-ltra-transient-20261202T071718Z/original-two-recovery.

A MOS-only regression reproduced that activation failure. The companion
previously omitted the trial-capacitance derivative. The exact local derivative
now preserves the physical capacitances and companion residual while adding
0.5*deltaV/h*dCtrial/dV to the Jacobian; accepted capacitance is held fixed.
The activation regression and five derivative checks passed, including 96
seeded Proptest cases. NEWTON-MEYER-COMPANION-002 records the contract. Final focused runtime coverage, selected mutations, client and actual Intel gates passed; see evidence/ltra-transient-checkpoint-20261202.json for their exact scope and limitations. Complete unchanged original/oracle agreement remains open.

## ABI3 and actual adaptive-grid limitation

The ABI3 host retains two exact accepted-prefix caches and loads each candidate
into a deep clone. Full stateless replay remains a same-DLL reference. Native
proofs checked17408 bitwise/status comparisons and17408 allocation identities;
requested native capacities, simultaneous prefix construction/candidate peak,
Rust accepted frames and temporary replay slice count against the logical
request scalar budget. Handles are serialized and destroyed before DLL unload.
These are bounded cache/lifecycle checks, not original-deck agreement.

The uncached original-request execution was censored after1244.486s wall time,
1232.719CPU seconds, without a complete result; no speed ratio follows. The
cached full47ns request reached18.864125ns then exhausted the unchanged logical
history budget after471.82s. Adding conservative known source-corner first
arrivals (each source corner plus each physical line delay) fixed an explicit
scheduler gap, with clip/restart/grid-refusal checks, but a second unchanged
full request still exhausted its budget at18.850863ns after482.23s. Neither run
earns an original gain. Arbitrary cascaded paths/reflection scheduling is not
claimed by this conservative first-arrival rule.

Test-only replay of actual accepted prefixes ruled out several hypotheses at
17.2ns: held-voltage right-limit current approaches stored current within
2.43e-17A; constant, actual-slope and fixed1mV collinear segment subdivision
changes native current by at most6.94e-18A; the independent scalar output-cap
TR equation agrees with the prepared global Newton solve within4.44e-16V.
Those finite checks do not establish global smoothness.

A minimized actual-prefix counterexample does show a17.5367386524uA native
current jump across four-ULP neighbors of17.199939759667506ns, with all four
terminal voltages held fixed. This time equals historical knot
16.1631575375977ns plus the physical delay1.0367822220698038ns. Cached and
stateless full replay agree bitwise on the raw matrix/RHS witnesses. This
isolates a reused-kernel/history-knot conditioning or discretization limitation,
not a cache or ordinary global TR row discrepancy. Investigate the pinned
auxIndex/h2/h3/interpolation transition before another full run; blindly adding
every accepted midpoint as a future event risks recursive event growth.

The stock-vs-product17.5ns shortened-stop comparisons remain diagnostic and
fail the unchanged cohort voltage bounds. Independent native max-step/tolerance
refinements reduce but do not remove the discrepancy. RSpice's LTRA1 locked
reference grid and LTRA2 measure-gate contracts are different evidence; their
reported zeros cannot count as full ordinary pointwise stock agreement.


Coverage metric clarification: the historical native Rust owner214/232 figure is
an explicitly numbered annotated-line-counter subset before cfg(test), not the
canonical llvm-cov whole-file line summary. Its original values/raw are retained;
do not compare that subset directly with later canonical file-summary metrics.
