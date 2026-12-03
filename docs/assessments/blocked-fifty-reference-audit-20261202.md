# Frozen 50: execution gaps versus reference differences

The latest complete full-50 regression has **31 executing originals and
22 agreeing originals**, with nine numerical disagreements, fifteen preparation
refusals, four execution failures and zero unattempted. It completed in
792.1580103 seconds on Faer, retaining every prior agreement and adding no new
whole-deck pass. Clean detached source: `257d52c58667f84336ab3e91cc16b139566519a6`.
The SDK10.0.404 coordinator was freshly compiled there. The normal engine was
reused from the actual working-checkout build; its 16 runtime/LU source hashes
match that checkout, with seven detached-checkout line-ending differences
explicitly checked as normalized text. This is not a claim that the entire
clean detached commit was rebuilt into the reused engine.

Final provenance passed. The parent independently rehashed all 619 recorded
source/module, original/include, native RAW/projection and launch records with
zero mismatches, and independently retained the exact prior 22 original hashes.
The new VBIC module completes original diffamp AC, but 388 mapped differences
and unsupported transient still prevent a whole-deck gain. No refined native
references or startup exclusions replaced the original comparisons.

See the [latest bounded regression evidence](../../evidence/blocked-fifty-20261202-vbic-regression.json)
and [current burndown](blocked-fifty-20261130-current.svg). The
[earlier recovery checkpoint](../../evidence/blocked-fifty-20261202-recovery.json)
recorded the same 22 agreements in 740.7283231 seconds, confirming the unchanged
BUG_981 RC gain without counting it twice. The
[older 21-agreement checkpoint](../../evidence/blocked-fifty-20261202-final.json)
remains historical. No cross-simulator speed ranking follows from campaign wall
times. The rejected sine-quarter controller remains outside production.
A separate 39-original exploratory baseline found 29 already agreeing cases,
three product work-budget failures and seven stock-ngspice refusals for an
original zero transient step. These are not 29 new repairs. The three budget
failures occur with both frozen engines; their originals run in ngspice, while
product output-interpolation refinement exhausts unchanged limits. Budgets and
comparison bounds were not enlarged to award gains.

The experimental sine period/quarter checks remain outside production. They
expose genuine endpoint/midpoint aliasing, but the candidate also makes a
previously completing ordinary RC fixture exhaust its existing 10,000-step
budget. A diagnostic with a larger budget needed 22,173 accepted steps and
110,868 LU solves without rejected trials. That diagnostic is not a qualifying
repair. Better output reconstruction and an explicit accuracy/work contract
need investigation; local probe agreement is not a global accuracy certificate.
See [Draft requirements](../linear-sine-output-gaps.sdoc) and the bounded
[investigation record](../../evidence/linear-sine-output-investigation-20261202.json).
## New implemented behavior

BSIM1 level 4 now reaches the Rust-owned DC solver through the typed frontend,
full native model node inventory, Newton residual/Jacobian assembly, current and
power accounting, and module provenance. The original requests 501 coordinates
and contains five devices with ten private series-resistance nodes. Faer passed
all 12,024 mapped scalar comparisons. This is one CPU original-deck gain, not
whole-family AC, transient, noise, Linux or GPU qualification.

The complete Intel replay timed out on coordinate 1. A separate replay of that
unchanged coordinate succeeded in 36.2376531 seconds with two GPU solves. This
explains the 30-second child deadline without establishing the other 499 points.

## Nine retained numerical disagreements

These remain failures in the original-default conformance report. They should
not automatically become requests to change the product's physical equations.

* Four diode sidewall cases were checked against an independent monotonic solve
  of their series-resistor and parallel-exponential equations at 44 forward-bias
  coordinates. Product current error was at most 1.84e-15 A; default ngspice
  current error reached 1.04e-4 A. Analytic depletion capacitance also supports
  the product result within this population. Separate tighter native controls
  produced zero failures across all 1,220 mapped values on the four complete
  61-point grids, at unchanged comparison bounds.
* The fifth diode case, with NBV avalanche, also agreed with a separately refined
  native reference over all 265 mapped values on its 53-point grid. It was not
  included in the independent positive-bias circuit-equation experiment.
* The three VBIC cases were reevaluated through the actual same provider at all
  13 local coordinates over 909 points. Product internal residuals were below
  2.5e-16 A, while default native states left residuals up to 2.55e-5 A. Tighter
  native diagnostics approached the same state and passed all 1,818 tested
  collector/base comparisons. This is not a full refined all-signal deck claim.
* The remaining `ddt` case has two native startup currents equal to zero, at
  1e-7 and 2e-7 seconds, whereas the positive-time analytic derivative is nearly
  pi amperes. The product matches pi*cos(pi*t) over all 50,022 positive-time
  samples, with maximum error 4.16e-9 A. The initial operating-point sample is
  excluded only from this derivative diagnostic, never from the original report.
  Matching a reference's derivative-history startup convention is a separate
  compatibility question, not evidence to silently add a physical current delay.

The bounded evidence is in
[diode-reference-quality](../../evidence/diode-reference-quality-20261202.json),
[VBIC reference quality](../../evidence/vbic-reference-quality-20261202.json), and
[ddt reference quality](../../evidence/ddt-reference-quality-20261202.json).
All modified-reference controls and raw files remain on E:. No original was
changed, no bound was relaxed, and none of these diagnostics earns a deck gain.

## Measured execution-path overhead

The existing timing helper performed one warmup and one measured repetition.
The measured BSIM1 sweep used 501 cold prepared-JSON child processes: 178.492 s
total. Ngspice's complete original text sweep used one process: 0.195 s. The
pinned RSpice probe completed 501 points in 0.652 s, including its own parser;
that timing probe does not compare its numerical signals.

These builds, startup counts and input paths differ, and concurrent verification
was active. This is neither a solver-only speed ratio nor a statistically broad
benchmark. A later component profile measured about 23–25 ms for a minimal cold
process. Debug traces at two BSIM1 coordinates spent about 82 ms between request
validation and circuit compilation, versus 2–13 ms from compilation to completed
Newton. These later, less-contended samples do not partition the historical
178-second total. They identify repeated preparation as well as process startup:
merely removing launches does not remove all the cost. Persistent or native sweep
execution with compiled-plan/model-context reuse merits a separate bounded design
and verification effort; no batching speedup was implemented in this checkpoint.
See [timings and limitations](../../evidence/bsim1-timings-20261202.json).

## Scope of the remaining work

Real preparation and execution gaps remain in distributed transmission behavior,
digital/XSPICE models, noise, nonlinear sensitivity/pole-zero execution and
selected options/resource profiles. The reproducible LTRA history-knot failure
and original history-budget exhaustion remain open. Requirement parsing, selected
mutation checks and scoped coverage do not establish full SPICE compatibility.

## Subsequent VBIC and complex LU checkpoint

Commits `7e305a0`, `fcd8bea` and `ae2f458` add compiled-proof provenance,
full-node VBIC small-signal charge and bounded complex LU residual recovery.
The actual working-checkout normal engine completes all 101 original diffamp
AC samples with the default LU provider. Both explicit module capability
profiles pass: the legacy module refuses AC/TRAN; the qualified charge module
executes AC and still refuses TRAN. No charge is silently omitted.

The original default-reference AC comparison still has **388 differences among
1,616 values**. Authored CPU and Intel comparisons pass separately; Intel runs
the linear solve while device evaluation remains on the CPU. The retained-bias
diagnostic explains the observed AC discrepancy but is not original-default
qualification. No new whole original deck is credited by this checkpoint.
The full-50 counts above remain the last complete replay, not a rerun on these
later commits.

The solver repair retains every weak matrix term and the existing all-row
residual bound; it adds no fallback provider or magnitude snapping. Four targeted
solver mutants were caught. Named-test coverage is scoped to 36/323 backend
lines and 126/246 shared-contract lines; stable Rust branch coverage was not
measured. The provenance validator separately covers 93/95 lines and 135/168
branches, with 77 selected tests passing. Its earlier Stryker run attempted only
one eligible fault; compile-invalid and ignored candidates are not detections.

See [runtime evidence](../../evidence/vbic-ac-runtime-20261202.json),
[LU evidence](../../evidence/lu-complex-residual-recovery-20261202.json),
[provenance evidence](../../evidence/vbic-qc-provenance-20261202.json) and
[working-checkout admission](../../evidence/vbic-ac-parent-admission-20261202.json).
Coupled transient storage, role-aware TD norms, accepted histories and physical
current audits remain open. Private equation-algebra experiments keep public
transient admission closed until those consumers are verified together.
## Five diode sidewall reference differences

A subsequent bounded audit identifies no product model defect in the five diode
sidewall DC sweeps. Both voltage channels agree. The stock native currents imply
a junction bias that does not satisfy the same scalar constitutive equation;
the corresponding capacitance differences follow that bias. Five separately
labelled tighter/no-bypass native runs agree at every original coordinate and
unchanged current/capacitance bounds. Changing both controls does not isolate
bypass from stopping or the RELTOL-dependent breakdown-knee calculation.

These remain **five original-default disagreements**, not five new passes.
No model equations, default oracle, input decks or comparison bounds changed.
See the [bounded audit](blocked-fifty-diode-reference-audit-20261202.md) and
[checksummed evidence](../../evidence/blocked-fifty-diode-reference-audit-20261202.json).
## Transmission-line work and optimized-profile check

Both LTRA original failures are 30-second cancellations with no response.
One separately labelled 90-second DEV diagnostic made progress to 18.28 of
47 ns, accepting 7,672 intervals and retaining 15,345 records. Nearly 95% of
observed local-error rejections were line-current dominated. This is active
fine-step/history work, not an idle hang; individual cost components remain
unprofiled. The debug trace affects timing and cannot establish an optimized
speed ranking. See the [bounded work audit](blocked-fifty-ltra-work-audit-20261202.md).

A freshly built normal **release** engine (Cargo default opt-level 3, no custom
Rust flags) was then checked on both unchanged originals with the standard
30-second child limit, unchanged controls and complete maps. Both still timed
out, so neither native stage ran. No gains, per-child completion timings or
native speed ratios are available. The two-case coordinator took 61.5504746 s;
its source/provenance gate passed. See the [release check](../../evidence/blocked-fifty-ltra-release-20261202.json).
Do not replace these results with a larger timeout, weaker LTE or pruned history.

## Complete resistor-noise retention replay

Clean source `61041cebf716fe7fd17f32fc55cf54e81a102535` completed the same frozen
50-original inventory in658.7712913s: **23 agree,32 execute,9 numerical differences,
14 preparation refusals,4 execution failures,0 unattempted**. Every prior22
agreement is retained by exact original-input hash. The one new agreement is
`regression/misc/test-noise-3.cir`: both noise operations and the original
conditional reporting program execute. The full batch uses Faer; separate LU,
Faer and actual Intel selected replays passed144 mapped checks in total.

The normal optimized engine was built before final test/documentation commits;
12 recorded core inputs still match that build census and21 managed sources
match the selected qualification census. The coordinator was freshly built in
the frozen checkout. This is not a claim that the entire clean commit was rebuilt
into the engine. Final source provenance passed; independent rehash of625
source/module, original/include, reference RAW/projection and launch artifacts
found zero mismatches. No speed ranking follows from the changed build/scope.

[Bounded replay evidence](../../evidence/blocked-fifty-20261202-noise-regression.json)
and [noise contracts, tests and limits](../resistor-noise.md) retain the details.
The source remains27originals short of full agreement. Adjacent test-noise-2 is
outside this frozen inventory. Its pre-analysis control refusal was subsequently
fixed in67b65b9; the clean three-backend replay passes all72mapped comparisons.
It is a separate original, not a replacement row or an extra frozen50 success.

The subsequent clean6bb45da full50 replay completes in628.6863522s and retains
all23agreements:32execute,9numerical differences,14preparation refusals,
4execution failures,0unattempted. Independent rehash of622recorded artifacts
finds no mismatches. The source inventory differs in count from the earlier
checkout; each run is checked against its own complete recorded paths rather
than treating counts as coverage. The same normal Rust engine is reused;
the managed coordinator is freshly built in the frozen6bb45da checkout.
[Post-control regression evidence](../../evidence/blocked-fifty-20261203-const-vectors.json)
is separate from the supplementary example and from performance diagnostics.

## Third-engine line checks use different contracts

The existing RSpice helper executes both exact LTRA originals and returns
Transient passes, computing 497 and 545 timepoints. These are real executions,
but its manifest selects reference-grid replay for the first and timing/window
engineering measures for the second. Its printed-voltage scope omits our source
current maps, and its comparison/controller policies differ. The second uses
native-style truncation with default relative LTE 1e-3 rather than our finer
coarse/half/fine line-current criterion. The active first-case grid flag and
full comparison counts are not exported, so their precise scope is qualified.

Reported helper durations were 431/516 ms; measured process walls were
1.043/0.569 s. That runner is a historical DEV build without complete current
source-to-binary correspondence proof. Those times cannot rank it against our
release build under a different accuracy contract. No strict parity, speedup or
new agreement is credited. See the [contract audit](blocked-fifty-rspice-ltra-contracts-20261202.md)
and [bounded execution evidence](../../evidence/blocked-fifty-rspice-ltra-contracts-20261202.json).
