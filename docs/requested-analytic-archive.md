# Analytic results at the normal deck entry point

Dependency tracing for requested transfer-function/sensitivity integration found
an existing archive gap. Requested pole-zero operations intentionally carry zero
native process requests. Preparation checks their roots, and the public execution
API also returns a typed pole-zero result, but the command iterated only native
requests. It discarded the execution result while an empty `All()` check labelled
the operation executed. The roots were validated in preparation; this finding
does not mean the numerical pole calculation itself was missing.

The command now dispatches analytic operations through the existing public API,
archives `analytic.result.json`, and records an explicit analytic status/failure/
result path. There is no synthetic native point. Unknown empty operations cannot
receive an executed label. Native and analytic results keep authored order, and
job cancellation/failure retains explicit unattempted analytic identities.

This reuses `RequestedOperation`, `RequestedAnalysis.ExecuteAsync` and the
existing pole-zero implementation. No numerical solver, parser or dependency is
reimplemented. Transfer-function and sensitivity preparation/execution/results
still require their own end-to-end integration; they are not enabled by this fix.

See [StrictDoc requirements](requested-analytic-archive.sdoc) and
[bounded evidence](../evidence/requested-analytic-archive-20261130.json).

The same empty-set issue also existed in the shared public execution API for a
caller-constructed, unbound empty operation. It now returns `Success=false`, no
fabricated point, and an operation-level `Diagnostic`. Cancellation is checked
before every operation, and a later bound analytic operation can still execute.
The diagnostic is an additive managed result field; native request/response
schemas and numerical equations are unchanged.

For the next transfer-function/sensitivity slice, trace the entire producer to
consumer chain: generated declaration/control metadata, requested operation
binding with actual options/frames, existing selected analysis helpers, typed
execution results, normal command archival, control/report consumers, original
ngspice projection and complete numerical comparison. A bound new analytic kind
must be explicitly handled before the shared empty-operation guard and the
command's currently PZ-only admission. Do not create a second numerical solver
or count a deck while another requested analysis remains omitted. Existing
sensitivity helper scope excludes model and secondary parameter columns; this
must be expanded/qualified or explicitly refused, never silently dropped.

`Test-RequestedAnalyticArchive.ps1` runs the compiled command checks with isolated
artifacts. The FsCheck test uses `SPICE_ARCHIVE_RUNNER`, `SPICE_ENGINE_EXE` and
`SPICE_ARCHIVE_PROPERTY_ROOT`; its replay is `8123,2026113031` with64cases.
The lost-result replay is explicitly named and operates only in a private E:
snapshot, with distinct baseline/fault build outputs. It is not a generic
mutation engine or a mutation score. Separately, Stryker.NET5tests the shared
empty-operation guard with three focused tests: four viable mutants caught;
one redundant block candidate ignored by the tool. Unrelated instrumentation
compile errors and filtered candidates do not extend that four-mutant scope.

CLI coverage uses the pinned Coverlet console10.1.0 tool on a PRIVATE COPY of the
compiled runner. Use `--include-test-assembly --include '[Run*]*'` so the supplied
application assembly is actually instrumented; supplying its path alone treats
it as the test assembly and omits it. Exclude dependencies when measuring only
the CLI. Wrap the Pester runner with `--target pwsh` to collect child-command
coverage, and verify the private assembly is restored afterward. The initial
uninstrumented-CLI attempt is retained as unavailable CLI coverage, not a pass.

No additional original-deck gain is claimed by this delivery correction. The
original AC-resistance deck was already qualified; its byte-identical OP/AC/PZ
is rechecked here. RSpice's upstream comparator classifies it as SMOKE rather
than numerical conformance; its timing probe reports only two operations versus
three requested. Those are explicit coverage/timing limitations, not agreement
or a valid complete-deck speed ranking. General TF/SENS integration remains open.
