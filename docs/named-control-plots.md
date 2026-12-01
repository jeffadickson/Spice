# Bounded named control plots

Implemented subset of REQ-CONTROL-NAMED-PLOTS-001. General string variables,
strcmp, literal-name loops and actual sensitivity execution remain open. This
checkpoint qualifies no new original corpus deck; the last full frozen cohort
was15/50 agreeing. The authored example is not an original-deck gain.

`setplot new` creates an empty user plot named unknown1, unknown2, and so on,
matching the fresh ngspice identity probe. The initial constant plot is const;
OP/DC/AC snapshots use opN/dcN/acN identities. Typed literal selection and
`setplot $curplot` select existing data without dispatching a simulation. Echo
can read the current identity. Stored vectors are copied, retain complex values,
and keep independent local definitions. Qualified local and physical probes are
supported, including op1.saved, op1.v(out), v(op1.out), op1.i(V1) and i(op1.V1).
An exact current-plot circuit name retains its existing lookup priority.

Ordered preparation refuses unknown literal plots, arbitrary selection variables
and conditional creation/selection. That makes admitted identities deterministic;
path-sensitive selection and writable string bookmarks need the later control
slice. The lower-level reporting API can skip an inactive selection. Programs
without setplot preserve the older scalar-session contract; explicit named-plot
programs isolate scalar locals per plot. Compiler admission tracks each plot's
locals independently, including unlet. No command is passed to a shell.

Limits remain128 plots including const,2048 named vectors per plot,4096 cells per
vector and1048576 cells across stored named value vectors. Input/metadata copies
have additional allocation overhead; these are logical data limits, not a RAM
cap. Unknown values never become zero. Expected identity/budget failures publish
no report and do not mutate caller arrays. Pulse source-parameter reporting mixed
with named plots is explicitly refused pending a separate state contract.

## Entry point and example

See examples/qualification/named-plots.cir. The production SDK flow is
DeckParser.Parse with collectDeclarations enabled, RequestedAnalysis.Prepare,
RequestedAnalysis.ExecuteAsync and RequestedAnalysis.ExecuteOrderedReporting.
Callers must inspect preparation, physical results, reporting diagnostics and
quit status. The named report requires complete source-identified results for
all operations; it cannot use a fabricated or stale point.

The Native qualification test runs the exact authored OP/DC control program on
Faer and actual Intel OpenCL, checks independent plot-local values1V/2V plus the
saved42 constant and executes the same input in ngspice. Raw manifests identify
the CPU/GPU providers and both physical analyses. The native log is checked for
missing-vector/errors as well as exit0; ngspice can otherwise continue after a
bad reporting expression. Complex AC plot storage is unit-tested, not a new AC
model qualification. No RSpice or timing ranking is claimed for this slice.

## Verification and limits

NamedControlPlotTests includes copied complex values, both physical probe
spellings, mutable-input isolation, unknown values, inactive branches, malformed
typed commands, separator attempts and inclusive plot/cell budgets. FsCheck runs
32cases with Replay401,20261201. Read-only code review found two real gaps:
qualified probes entered the function evaluator, and unlet admission shared one
local-name set across plots. Both are fixed and covered, including the native
fixture's independent unlet operations. This was agent review, not external
expert review or formal proof.

Stryker5.0.0 targeted exact source-character spans of the two aggregate budget
guards. Nine native mutants were killed; two native CompileError outcomes remain
unchanged. One is an invalid plots.Sum replacement. The valid plots.Count<128
replacement compiled in a separate isolated witness and failed the intended
positive-boundary test; a clean restored baseline passed. That witness does not
rewrite Stryker's native outcome. Off-scope ignored/compiler candidates are not
kills or a global score. Tool filtering follows the official configuration
reference: https://stryker-mutator.io/docs/stryker-net/configuration/.

A first broad mutation attempt was cancelled after an ad-hoc observer used
PowerShell pipeline chaining where logical -and was intended. Its ancestry loop
made no observations; no unrelated process was terminated. The retry reused the
repository's mutation-only observer, with bounded time, retained process identity
and no general RAM cap. An initially wrong guessed new-plot identity was also
rejected by a fresh oracle probe before qualification. Failed attempts are kept.

Coverlet collects separate syntax and frontend scopes, excluding generated
ANTLR grammar/obj files. They overlap and must not be added. ReportGenerator's
configured local tool was not restored; raw Coverlet counts are reported directly.
No new native/GPU-kernel/CLI/PowerShell coverage, long fuzz campaign or universal
compatibility is claimed. StrictDoc parsing checks identities/parents, not closure.
Exact source hashes, counts, commands and E: paths are in
`evidence/named-control-plots-20261201.json`.
