- For compound time-admission predicates, isolate negative-start and zero/reversed-step witnesses without secondary waveform/storage validators. Review retained guard implications before classifying OR-to-AND survivors; current guard71 is scoped-equivalent because sibling negative-start/nonpositive-step checks cover the remaining nonfinite differences.

- When testing source-override count limits, keep the node/MNA dimension fixed. Exercise the public independent audit directly as well as an admitted runtime control; the runtime's separate admission guard can otherwise mask a broken audit boundary.

- A native CaughtMutant label is not causal qualification when its only failure is unrelated to the changed path. Inspect failed test names and retain the native result unchanged; isolate the intended contract. Cargo can stop after a library-test failure before the integration tests run, so verify that the new assertions actually executed.

- For model-admission predicates over collections, qualify isolated positive and negative profiles before a mixed profile. A mixed MOS fixture can make both any(nonzero) and any(zero) true, masking an inverted guard even when line coverage reports execution.

# Project instructions

- Do not infer periodic-corner iteration order from real-arithmetic phase order. Floating-point reassociation can make the following cycle's base precede the current tail by one ULP. Retain an executed non-dyadic witness before classifying first-eligible selection equivalent to a minimum search.

- When a device changes which audit path executes, test shared storage laws on both paths. For coupled windings, retain an independently balanced-KCL contradictory voltage state: KCL alone cannot detect omitted mutual flux, and passing linear-path tests do not qualify the nonlinear path.

- Memoryless coarse/fine endpoint agreement does not establish interpolation accuracy. Retain independent off-grid curve tests and explicit exclusion of nonlinear storage when changing output-resolution policy. Keep point-Newton bounds distinct from integration-error bounds; validate the actual representable endpoint decreases before retrying a minimum step at a large absolute time.

- cargo-mutants native `Unviable` is not automatically a compiler-invalid mutation. Inspect the native diagnostics: OS/file-lock and build I/O failures are infrastructure evidence gaps. Retain raw source/diff/log identities and record any isolated retry separately without rewriting frozen outcomes. Leave an unidentified locking owner unknown; do not add `Default` implementations or widen filters merely to improve a score.

- Stryker.NET mutate spans such as `File.cs{start..end}` use source character offsets, not line numbers. Derive offsets from the exact frozen source, retain its hash/configuration, and inspect the native report to confirm that the intended candidates were actually tested. A run with every candidate ignored or compile-invalid supplies no mutation score.

- Keep Cargo mutation snapshots and normal qualification builds in separate mutable target directories. Restoring source text does not establish that a cached library/executable is unmutated. After an accidentally shared cache, invalidate the owned package with Cargo, rebuild, and run negative contracts against the final linked executable before collecting evidence. Retain failed/cache-contaminated attempts as unavailable source-correspondence evidence rather than passing qualification.

- Before each separate targeted cargo-mutants invocation, invalidate the owned package in that replay target with `cargo clean --package circuit-simulator --profile mutants` (or the selected profile), even if the previous mutation command completed. A restored snapshot can leave the previous mutant's rlib reusable by a newly compiled integration target. Confirm the fresh unmutated baseline actually rebuilds the owned library and executes positive/negative contracts. Keep all replay targets separate from the active campaign and ordinary qualification targets.

- For each numerical solver checkpoint on the Windows Intel development host, run `scripts/Test-IntelCircuits.ps1` with a trusted `SPICE_INTEL_HOST` alongside affected solver tests; retain the low-level `Run-ParallelProbe.ps1 -Probe Intel` check too. `scripts/Test.ps1` includes both gates. Report actual device, numerical comparison, test scope and unavailable evidence; self-test-only runs, CPU fallback and missing hardware do not establish GPU coverage. The optional Intel adapter is experimental; whole-deck comparisons remain separate from the bounded routine checks. Keep outputs on E: and follow the resource/watchdog policy before launching workloads.

- Before substantial additional parser/solver/model implementation, apply the canonical reuse-before-build gate. Evaluate complete existing solutions, including SpiceSharp/SpiceSharpParser and ngspice integration, rather than limiting the search to Rust crates. Record concrete gaps and executable evidence; do not treat the current language/architecture choice as proof that reuse is unsuitable. An evaluation does not itself authorize a production migration.

- Read `docs/implementation-plan.sdoc`, `docs/architecture.sdoc` and `docs/development-standards.sdoc` before implementation.
- Use C# or F# for scripts/automation by default and PowerShell cmdlets for shell/text/file operations. A required tool runtime, such as StrictDoc's Python runtime, is an explicit exception rather than a default scripting choice.
- Keep authoritative requirements in StrictDoc with stable IDs and honest implementation/test evidence links. Update `backlog.json` from the plan when work-package metadata changes.
- Comment public interfaces, ownership, units, numerical assumptions, invariants and non-obvious logic meaningfully; update comments alongside code.
- Collect actual line/branch coverage where supported, report exclusions and unavailable metrics, and apply relevant mutation, malformed-input, fuzz and randomized/property tests with reproducible seeds and minimized failures.
- Keep parsing, immutable circuit/plan structures, model evaluation, numerical controllers, backend adapters, runtime and results separated as specified. No legacy simulator runtime dependency in the product core.
- C#/F# and GUI code consume the public API, not internal solver/model state. Definition DSL evaluation does not run in the Newton/device hot loop.
- Do not promise arbitrary solver combinations, universal GPU acceleration, native-code sandboxing from Rust alone, universal convergence or compatibility without qualification evidence.
- Deliver the next evidence-backed vertical slice from the plan rather than creating all proposed crates or adapters at once. Do not infer completed work from planning documents.
- When resuming an active qualification goal, inspect the current worktree, requirements, evidence, and handoff prompt before acting. Preserve the goal's full scope, make concrete verified progress, and leave it active unless completion or the documented blocked audit is proven.
- Maintain the repository as a careful long-term steward: prefer small reversible commits, keep the handoff material accurate, and thank contributors respectfully for their guidance and trust.
- Never commit build outputs, runtime environments, credentials, downloaded native binaries or large fuzz/benchmark corpora. Record reproducible acquisition instructions and immutable hashes when those assets become necessary.

- Store new build/generated outputs, coverage, mutation/fuzz/soak data, downloaded tools and temporary test data under the existing E: artifact root on this Windows host (CODEX_ARTIFACT_ROOT when configured). Use a unique checkout/run subtree and supported tool output settings. Keep source on its existing filesystem, preserve active/unknown artifacts, and do not assume NTFS capabilities on exFAT.

## Memory policy — user correction, 2026-11-17

Let Windows manage memory and paging. Do not impose general process-tree or aggregate memory caps on builds, ordinary tests, benchmarks or development jobs, and never use free/available RAM as an admission or termination gate. Monitor mutation workers for actual runaway growth; intervene only against positively identified runaway mutant trees and record observed growth, identities, action and incomplete outcomes. Historical blanket watchdog requirements are superseded. Retain sensible bounded concurrency, timeouts/deadlines, cancellation, source/lock provenance, cache isolation and E: artifacts.

- Qualification must bind the actual executable path/hash, build profile and enabled features to tested source. An output directory named release or an unchanged-source gate alone is insufficient. Invoke the existing Run-RequestedCorpus entrypoint with explicit engine arguments; avoid selecting executables by path-string replacement.

# Meyer companion checkpoint — 2026-11-29

Read docs/meyer-companion-contracts.md/.sdoc and evidence/meyer-companion-contracts.json.
Thirteen exact frozen-original Newton companion identities now catch on intended
physical-contract assertions after a clean baseline. Selected function body and
changed lines match; whole newton.rs files differ elsewhere. Production code is
unchanged. Do not repeat these13dispositions. Raw missed index gaps226;458indexed;
frozen3660caught/684missed/12timeout/55Unviable unchanged. Six definitions repeat
in focused/aggregate runs:63library+790aggregate pass,7ignored; Proptest64seed2026112913.
Scoped newton486/1142lines42.56%, branches/main/vendor unmeasured, not cumulative.
Authored CPU AC and explicit-history transient agree with ngspice on all mapped
signals; derived cutoff channel conduction is separately checked, not total drain
current. Actual Intel transient agrees; actual Intel AC fails twice at the original
backward-error guard despite15routine/six-probe passes. This reproducible complex
GPU failure is OPEN in issue63: preserve requests/logs and investigate next, without
fallback/tolerance weakening. Raw E:/Artifacts/Spice-meyer-companion-20261129T200143Z.
No original-deck, general charge/energy, speedup, Linux or full model closure.
Pending mutation memory peak/per-mutant executable hashes remain unavailable.
Separate c9e0b9d qualifies50additional existing-capability numerical inputs, not50
repairs; issue67 records them and the original implementation cohort stays2/50.

# Intel reactive AC correction — 2026-11-29

Read docs/intel-capacitive-ac.md/.sdoc and evidence/intel-capacitive-ac.json.
The Intel AC failure above is now corrected within the tested profile. Do not
repeat it as open. Native provider retains guarded Householder GMRES and permits
one verified pipelined GPU recovery from the ORIGINAL RHS; one initial solve plus
three corrections per formulation, at most two formulations. ABI/physics/gates
unchanged; no CPU solver selected. Wholesale pipelined replacement failed real
bias and is retained as a rejected experiment, not qualification.
Paired same-binary old/new DLL tests fail/pass. Full63library+790aggregate pass,
7ignored; standalone1 repeats in the extended16-test Intel gate. Proptest16seed
2026112914; Pester4pass,67/73commands; Rust adapter72/87lines82.76%, branches/native
C++ unmeasured. Fresh ngspice comparisons208physical checks/backend on LU/Faer/Intel
plus separately analytical cutoff conduction. RSpice two reference-table gaps are
unavailable, not passes. Tiny-case Intel median1542ms versus typed CPU19–20ms;
no speed benefit/release ranking. Raw E:/Artifacts/Spice-intel-capacitive-ac-20261129T215639Z.
Use the newly built trusted provider via work/intel-provider-current.json (validate
its hash); old native-v7 remains intentionally unchanged for controls and still
fails this regression. New host processes must select the new module explicitly.
Raw4411outcomes and458indexed/226outside-index counts unchanged; no original-deck gain.
Continue remaining physical/numerical survivor contracts; do not fabricate C++
mutation/coverage, Linux, UI/MCP, universal convergence or full SPICE qualification.

# Blocked fifty-deck checkpoint — 2026-11-29

Read docs/blocked-fifty-timeint-20261129.md, docs/timeint-method.sdoc and
 evidence/blocked-fifty-timeint-20261129.json. The new frozen fifty-original
cohort starts from fifty observed preparation refusals. One original BUG_584
DC sweep now agrees on LU/Faer/Intel and with the pinned RSpice comparator;
49 remain refused. Do not recount earlier qualification-only fifties or claim
fifty repaired blockers. TIMEINT method dispatch is real; an inactive method
in DC-only execution is reported. LINSOL TYPE=KLU is an explicit preference
overridden by the selected public backend, not a KLU implementation.
Next shared diagnostic:33 NONLIN-TRAN RHSTOL cards, followed by six MINCAP
profiles, alternate breakpoint/search controls and model/magnetic-core gaps.
Recognizing their spelling alone must not earn execution or agreement.
Raw E:/Artifacts/Spice-blocked50-20261129T230556Z; frozen inventory in compat.
The authored refined RC witness agrees on CPU but times out on Intel; do not
promote it to an original-deck gain or whole-waveform GPU qualification.
Preserve the separate pending tests/meyer_partition_contracts.rs and mutation
suite inclusion. Frozen4411 outcomes/index counts are unchanged by this work.

- For GPU homogeneous-row failures, inspect the original matrix and exact dependency implications. A tiny normal residual in a zero-RHS row can still have backward error one; do not relax that gate or discard tiny coefficients. Keep all original rows checked after exact-zero propagation.
- Keep related Intel regression cases inside one process-scoped OpenCL session and shut it down once. Do not assume that reinitialization after shutdown is qualified; retain interrupted lifecycle attempts separately from numerical evidence.

- Pin both source version and selected nonlinear algorithm before implementing a tolerance name. A manual norm label can differ from a selected normal-convergence predicate, and strict versus inclusive comparisons need representable-boundary witnesses. Do not replace unweighted raw residual bounds with current-only or row-scaled tolerances.

- With cargo-mutants27.1, trailing arguments after -- are test-binary arguments. Scope both build and test with -C --test -C <integration-target>. Use a bounded private source snapshot: a direct checkout copy can encounter the intentionally held work lease. In-place mutation is allowed only in that disposable snapshot and cannot be combined with --jobs; set --jobserver-tasks explicitly. Invalidate the owned package in the actual selected profile (dev by default here) before each separate replay. Preserve failed setup attempts as unavailable evidence.

- FsCheck replay is a seed/gamma pair, and gamma must be odd. An even gamma can abort the test host before properties execute; preserve that failed setup and count cases only from a successful replay.

- Output-only queries must preserve accepted time/state bits and controller/audit records. Keep algebraic reconstruction separate from capacitor derivative and energy claims. Never substitute interpolated storage for authored OUTPUTTIMEPOINTS that promise computed integration endpoints.
- Test event schedules with strongly separated stop/event scales. A stop-scaled roundoff window must not pull an event beyond an opt-in controller's actual representable proposal or interval cap.
- Optional extra qualification children obey the same between-job admission budget as ordinary children. On exhaustion retain the ordinary comparison and explicit unattempted observation status, never an inferred pass. Present new controller metadata must reject missing fields rather than deserialize them into enum-zero or zero-count evidence.
