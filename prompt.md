# Current work — GP DC and coupled-line history evidence — 2026-12-03

The working branch adds the model-only constant-effective-RB GP DC bridge.
Read docs/gp-dc-results-20261203.md, both GP StrictDoc contracts and the bounded
GP evidence. Exact corrected ABI is `0x00010001`: report actual instance TEMP,
otherwise ambient + DTEMP; model TNOM is separate. Both regular entrypoints
refuse old `0x00010000` despite the same source pin. Variable RB, RCO and dynamic
GP remain unsupported. Native proof: 8,706 assertions, 955 FD comparisons,
three deliberate fault discriminators and 128 independent current checks pass.
Fresh J optimized engine E4834d02 binds 81 source/build inputs. Current full Rust
passes 1,049 tests with 55 explicit ignores; parent selected ten core + eight
owner, 71 Frontend, 156 Client, actual Intel 16 routine + six probe cases pass.
Coverage scopes and historical epochs remain separate in the evidence.

Three supplementary originals execute 41 points/backend on LU, Faer and Intel,
but default stock comparisons retain 41 failures/294 checks per backend. One
combined tighter-reference diagnostic agrees; RSpice's 23 emitted mismatch
values agree with ours on three backends (69 checks), not a complete RSpice map.
ZERO supplementary original agreements. Clean fbbd84f frozen-fifty retention is
24 with explicit query policy, 23 ordinary, and 33 executing; all prior 24 retained.
Read evidence/blocked-fifty-20261203-gp-retention.json and the updated SVG.
The initial 1,800-second segment exhausted admission. Only its three unfinished
decks were resumed in a 239-second segment. All 50 results are complete across
two segments, not one uninterrupted run. The parent performed 1,431 recorded
hash checks with zero changes; these include duplicates. Nine differences,
13 preparation refusals and four execution failures remain. No new original
agreement was awarded. Fresh GP runs retain 41 failed values among 294 checks
per backend, with no mapping gaps. Intel 159 s versus Faer 24 s includes reporting.
A one-point alternating BSIM1 diagnostic produced identical samples with old/new
452/445 ms medians under load; no speed change or cross-simulator ranking follows.

scripts/Run-GpBoundaryTests.ps1 builds its negative fixtures, requires known
executed test counts, accepts genuine Windows Cargo targets without CACHEDIR.TAG,
and puts optional OpenCL caches under E:. Parent ten core and eight owner tests,
including Intel, pass. The promoted J entrypoint also passes eight owner tests.
Historical Pester fourteen and focused five/two source epochs stay separate;
they are not twenty-one current passes. Read the README, Draft requirement and
bounded evidence. Final real StrictDoc passes 206 documents, 847 UIDs and 500
parent relations; Sphinx passes warnings-as-errors. Runtime Rust/managed scopes
above remain unchanged; PS coverage and unavailable branch metrics stay separate.

Parent also fixed Client.Tests fixture copying for SDK `--artifacts-path`:
query actual referenced GetTargetPath, do not copy old source/bin. Fresh
redirected 156 Client and isolated normal 44 transport tests pass; missing
apphost fails the build explicitly. Read transport-fixture-artifacts.sdoc and
its evidence. All bulk artifacts remain on E:; Windows manages ordinary memory.

CPL remains PRIVATE/UNQUALIFIED. Assessment and model proof are under
E:/Artifacts/Spice-cpl-model-proof-20261203T074200Z. Eighty-five lifecycle checks
pass, but the first nonconstant constitutive mismatch is 1.355 uA > 0.497 uA
at 1.028 ns. Do not reconstruct native CKTdelta from endpoint differences:
a separately labelled sync-enabled stable47 trace pair has 2/68 failures with
endpoint-derived delta and 0/68 with measured olddelta. RHS differs by 1.357 uA;
matrix bits are unchanged. That different reference is not stock: no-op sync
changes 217 to 253 rows, and stable47 versus stock has 309/2,170 numerical
failures. No stock attribution, original credit or public integration follows.
The longer measured-step replay now stops at index 98 (8.25 ns): -51.99 nA exceeds 39.22 nA. It completed 390 constitutive checks and 490 external KCL checks (zero failures); indices 99–252 and the tail remain unattempted. Cause unresolved; exact h alone is insufficient. Read docs/assessments/cpl-step-metadata-20261203.md and evidence/cpl-step-metadata-20261203.json. Two new requirements remain Draft; do not integrate publicly or claim a gain. Preserve failures and inspect lifecycle data. Raw shared-reference
packet: E:/Artifacts/Spice-cpl-shared-oracle-20261203T080000Z.

# Historical checkpoint — RC output queries and unchanged fifty — 2026-12-03

Code checkpoint afbf12d adds bounded TIMEINT ERROPTION=1 for initially-flat
linear RC and separate public grounded-RC algebraic output queries. Read
`docs/rc-output-observations.md`, both new StrictDoc contracts, and
`evidence/bug986-timeint-observations-20261203.json`.
Clean-source Faer frozen50: 24 agree,33 execute,9 numerical differences,
13 preparation refusals,4 execution failures,0 unattempted; all prior23 retained.
The explicit `algebraic-output-v1` policy earns BUG986 at295 checks/backend on
LU/Faer/actualIntel, preserving67 accepted states and59 separate query rows.
Ordinary comparison remains23/50 and its58-failure BUG986 result is retained.
Do not conflate these output policies or claim improved integration accuracy.

Full50 elapsed625.474271s;633 recorded source/module/original/native/launch hashes
independently rechecked with0changes. Read
`evidence/blocked-fifty-20261203-rc-observations.json` and the labelled chart.
Raw E:/Artifacts/Spice-bug986-promotion-20261203T045236Z. Fresh J optimized
intel-opencl engine2d1075ef has79 exact runtime/build inputs matched after commit.
Private complete runtime1044pass/42ignored, Client137pass, Syntax671pass/1skip;
parent27client+77frontend+16core+16Intel routine and6actual Intel probes pass.
Rust selected4caught; managed2eligible killed,776compile-invalid/3864filtered
remain separate. Rust observation287/324lines; iteration78/89; branch unavailable.
.NET coverage scopes are separate, not merged; see the client supplement.
StrictDoc201documents/838IDs/494parents and Sphinx9.1/715XML entries pass.
Requirements remain Draft; dQ/dt/energy, Linux and general Xyce semantics are not closed.

Next: native model-only GP DC for three supplementary NK/constant-base originals;
read-only assessment and private kernel proof live under
E:/Artifacts/Spice-gp-reuse-20261203T045904Z and
E:/Artifacts/Spice-gp-kernel-20261203T052528Z. No production GP integration or
original credit yet. Variable RB has an executed missing-derivative witness;
never label its native iteration matrix a true Jacobian without qualification.
The exact TXL runtime stays private in J:/dev/spice-txl-experiment; its clock
counterexample and source-only controller assessment are documented. Do not
repeat old failed remedies or change source clocks/current bounds to earn credit.
Supplementary test-noise-2 remains outside frozen50. Never swap inventory rows.
All bulk outputs stay E:; ordinary Windows memory remains unrestricted.
# Historical checkpoint — resistor noise and complete frozen50 retention — 2026-12-02

This supersedes the historical checkpoints below. Pushed runtime checkpoint
61041ce qualifies bounded R/V/I resistor thermal/flicker noise with paired
spectrum/integrated RMS plots. Read docs/resistor-noise.md/.sdoc and
evidence/resistor-noise-20261202.json. Complete clean-source Faer replay:
23 agreeing originals,32 executing,9 numerical differences,14 preparation
refusals,4 execution failures,0 unattempted; all prior22 retained.27/50 remain.
See evidence/blocked-fifty-20261202-noise-regression.json and the current chart.
The replay took658.7712913s;625 recorded hashes independently rechecked unchanged.
Raw E:/Artifacts/Spice-full50-noise-20261202T231856Z. This is not a speed ranking.
Subsequent clean6bb45da full50 retention replay628.6863522s again23agree/32execute,
all23 retained,9differences/14prep/4execution/0pending.622recorded hashes rechecked
unchanged. See evidence/blocked-fifty-20261203-const-vectors.json;
raw E:/Artifacts/Spice-full50-const-vectors-20261203T002930Z.27/50 remain.

Full Rust package runtime:1022pass,0fail,42explicit ignores. Scoped three-backend
noise comparisons144/144; actual Intel numerical execution is evidenced for that
selected original, not every deck. Four selected Cargo math mutants caught and
one eligible Stryker plot guard killed; other framework labels are separate.
Rust noise coverage293/338lines86.69%, stable branch coverage unavailable.
Real StrictDoc198documents826IDs481parents and Sphinx passed. Reactive/controlled,
semiconductor and correlated-device noise are outside the R/V/I noise profile.

Next: causal release profiling of the original LTRA timeouts, preserving current
LTE/bounds/history and30s child deadlines; private profiling is not a new gain.
Supplementary test-noise-2 now agrees on LU/Faer/actualIntel after67b65b9's
bounded const-vector prefix admission. It is OUTSIDE the frozen50; do not replace
inventory rows or silently count it. Read docs/const-plot-vectors.md and
evidence/const-plot-clean-replay-20261203.json. Public VBIC transient
work remains an E-only blocked prototype, not part of61041ce. Keep all artifacts
on E:; Windows manages ordinary job memory; mutation runaway monitoring only.

# Historical checkpoint — exact distributed line DC/AC and model-only history — 2026-12-02

This supersedes NEXT below. Read docs/ltra-runtime-plan.md/.sdoc,
native/ltra-host/README.md/requirements.sdoc and evidence/ltra-runtime-20261202.json,
evidence/ltra-model-history-20261202.json. Complete frozen50 replay548.4621329s:
20agree(all retained),29execute,9strict differences,19prep refusals,2execution
failures,0unattempted,30remain. Provenance valid; all actual recorded source/tool/
module hashes rechecked unchanged. ZERO new original agreements from this slice.
Raw E:/Artifacts/Spice-ltra-20261202T063125Z/full50. All six transmission originals
request TRAN and still explicitly refuse; authored model checks never count.

Generated O/LTRA binding now feeds typed four-port exact positiveR/C,L>=0,G0
DC/AC into Rust and selected CPU/Intel solvers. Independent port commons retained.
Separate line-free AC base avoids cancelling small loads; mixed nonlinear AC,
finite high-voltage DC power, and all direct transient bypasses have regressions.
Fresh64library+19integration pass; actualIntel16gate/probe and authored4freq pass.
Frontend1635pass62skip,syntax662pass1skip,client97pass after explicitEfixture staging.
Native ltra116/118lines98.305%; branches unavailable. FsCheck64 Replay2873,2026120201;
Proptest96 seedbyte42x32. Two scoped Cargo mutants caught; managed one killed/one
scoped-equivalent nativeSurvived label retained. General mutation/fuzz not qualified.
StrictDoc183rootdocs792IDs457parents and separate native document parse; Sphinx9.1 pass.

Standalone native/ltra-host reuses pinned ngspice LTRA equations only, not its
solver/runtime; restricted RSpice source is NOT copied. ABI1 pure accepted-prefix
replay passes882C assertions and300sample Rust lifecycle check. Independent C#
terminated-port LC/RLC diagnostics agree with stock ngspice on all214native-grid
points per family,3signals each(1284checks). Fixed0.1ns retains2LC/4RLCcorner
output differences. No product transient/controller/original qualification.
Current ABI1 omits native maxSafeStep via truncDontCut=true and filters out events
crossed inside a candidate. COMPACTREL/ABS affect maxSafeStep even without global
history compaction. These gaps MUST be fixed before transient admission; native
replay can grow cubically and is not a speed claim. Repro scripts keep outputsE.

NEXT implement successor versioned native event/control ABI, earliest event after
last accepted time (including crossed candidate), native maxSafeStep/actual controls,
then real Schur/controller accepted histories and rollback, old-current TR companions,
adaptive line-current error, retained-state budgets, biased5V initialization,
independent terminal KCL sidecars and honest distributed-energy NotChecked. Bind
actual SPICE_LTRA_HOST path/hash plus C sources in provenance. Run original
ltra1_1_line/ltra2_2_line unchanged against stock ngspice; pinnedRSpice strict selected
maps pass these, but TXL2 fails evendefault2percent. No altered controls, omitted
analyses/maps, zero fills, weakened bounds or selected authored gains. Continue50.

# Current checkpoint — composed physical/reporting device options — 2026-12-02

This supersedes NEXT below. Read docs/composed-device-options-plan.md/.sdoc and
 evidence/composed-device-options-20261202.json. Full frozen50:20agree(all retained),
29execute(+2original VBIC FG/temp),9strict differences,19prep refusals,2execution
failures,30remain. ZERO new stock-default agreements. Complete replay676.4791248s
(exact raw JSON authoritative),provenance valid and final current source hashes
unchanged. Raw E:/Artifacts/Spice-composed-options-20261202T051342Z. Native Rust
engine unchanged: prior VBIC runtime engine.exe SHA08ccf457c925f481b372de9ce71f4536da6db7d173599ef1b975ae85b421642c.

Generated whole literal TEMP/GMIN+known reporting cards now retain typed physical
terms and individual reporting ranges. Root selector binds finite Celsius and
nonnegative junction Gmin, rejects duplicate/competing/nonroot/unknown/wider
expression profiles atomically. VBIC/BSIM4 fields receive actual conductance;
Newton node shunts never receive it. Other junction families refuse. .temp and
DEVICE TEMP retain prior behavior. Physical option bytes survive native oracle
projection; only reporting companions are masked, including continued/nominal cards.

Original FG and temp each execute all101points. Strict complete maps have12/6
current discrepancies respectively; voltages pass. RSpice default2% helper passes
both(274/297ms); strict1e-4/1e-9 fails10/6selected outputs(303/258ms). Maps/phases
 differ; no new tolerance/physics adjustment or further repeated stopping diagnosis.
Three authored high-Gmin/temperature examples (linear,VBIC,BSIM4) agree with stock
ngspice on CPU AND actualIntel; authored examples do not count toward50.
Original Intel temp/FG each hit180s whole-job limits after34/27successful point
responses; partial summaries remain running/unqualified. No full GPU original claim.
Actual16Intel circuit gate and FP64 fault/NaN/shape probe pass; small decks show
no GPU benefit. Preserve raw partial evidence; no active owned jobs after checkpoint.

1613frontend pass62skip;662syntax pass1skip. FsCheck120cases Replay2381,20261107.
Coverlet selector100%lines/97.29%branches; generated extraction98.96/86.2 within
full frontend scope. No new native/Rust coverage (engine unchanged). Stryker5.0.0
kills2selected Gmin comparison mutants with causal positive/zero witnesses.
Native full report706CompileError/3597Ignored/2Killed includes outside-span labels,
not broad qualification; do not claim product100percent. Initial snapshot lacked
3compat fixtures and had failing baseline: fixed Run-SemanticMutations.ps1 to copy
compat; corrected framework and fresh unmutated snapshot1606pass62skip verify it.
Frozen4411 unchanged. StrictDoc182docs782IDs449parents,Sphinx9.1 pass. Read-only
review no important findings; projection and whitelist test suggestions implemented.

NEXT physical shared capabilities: six remaining transmission cases (cpl/txl/ltra)
are the largest unsupported-active-card family. Inspect exact generated headers,
existing internal-node/provider/history interfaces and pinned ngspice/RSpice sources
and licenses, then implement a real bounded line-family slice through requested
DC/AC/transient as the original demands. Prefer existing model-only reuse when
sound, never foreign solver/runtime migration or copied restricted source. No
assessment-only wake, placeholder/no-op acceptance, altered inputs, omitted
analyses, zero fills, authored gains or weakened bounds. Preserve20agreements.
VBIC AC/transient/charge/noise/PZ remain open; avoid a source-spelling-only fix for
its diffamp because full requested dynamic behavior is still missing. Continue
frozen50 objective; status and burndown are separate execution vs agreement metrics.

# Current checkpoint — real VBIC LEVEL4 DC integration — 2026-12-02

This supersedes old NEXT instructions below. Read docs/vbic-runtime-plan.md,
VBIC-RUNTIME-001/002 in docs/vbic-provider.sdoc and evidence/vbic-runtime-20261202.json.
Frozen50 complete:20agree(all retained),27execute(+1 originalFO),7numerical
 disagreements,21preparation refusals,2execution failures,30remain. ZERO new
stock-default agreements. Source-content provenance valid; final current source,
module and tool hashes rechecked unchanged. Raw E:/Artifacts/Spice-vbic-runtime-20261202T041610Z.
Full50 took682.7332483s. Branch remains fix/deck-blocker-implementation; no main/CI.

Typed NPN/PNP LEVEL4 now passes frontend/client/native wire into the actual Rust
compiler, complete-node Newton and existing selected sparse provider. Exact
C/B/E/S order, internal ownership and roles verified; normalized excess-phase
states have explicit dimensionless state signals and separate residual checks,
no fake port voltage, power or Gmin. Four-terminal thermal port remains ambient.
AC/fixed/configured transient refuse; no charge/noise/PZ/thermal qualification.

Original FO executes all707 nested DC points. Complete3V+3I map: voltages pass,
30current-value comparisons fail(default maximum6.715208185981494e-6A). Identical
saved engine data vs oracle-only tighter stopping:0/2121current failures, max
2.1584588283385386e-11A. Diagnostic earns0gains. RSpice helper default2%rtol passes
893ms, strict1e-4rtol/1e-9atol fails6selected outputs in2599ms. Maps/phases differ;
no equivalence/speedup claim. Our six-deck VBIC coordinator80.270673s vs ngspice
FO internal0.019analysis/0.073elapsed seconds; process/preparation overhead remains.
Actual original Intel FO:180s whole-job timeout after20successful point responses;
707-point GPU run NOT completed/qualified. Raw partial summary stays running.
Actual16Intel circuit gate, FP64 corruption/NaN/shape probe and authored full-node
VBIC CPU-vs-real-Intel check pass. GPU has no demonstrated benefit on this small deck.

Verification:1583frontend pass62skip;96client pass;64Rustlib;6VBIC native incl
16seeded LU/Faer cases(seed2026120201) and actualIntel;5BSIM4 regression pass
(its separateGPUtest filtered); all Rust integration targets typecheck. Eight
old TransientConfig constructors lacked breakpoints_s: repaired;60retained tests
across4suites pass. Fixture repair commit ec1ed51. StrictDoc181docs780IDs449parents,
Sphinx9.1 pass. New Rust src/vbic.rs line28/29(96.55%), branches unavailable;
managed VbicPreparation100%lines/scoped branch metric in evidence. No broad fuzz
or Stryker campaign. Two selected real Cargo mutants caught after fresh5-test
native baseline:missing aux roles and zero full-node count. Separate E snapshot
manifest sets autotests=false with explicit vbic target; no production manifest
change for that selection. Initial infrastructure/CLI/baseline failures retained,
not mutant outcomes. Frozen4411 unchanged. Read-only agent review:no important
findings; both residual identities and both transient refusal witnesses added.
Minor advisory topology warnings still include normalized states: open follow-up.

NEXT implement real composition of physical/reporting options to unlock original
VBIC FG and temp. Inspect generated grammar/card metadata first. TEMP must reach
model/environment; GMIN is device junction conductance, not silent global-node
shunts. Preserve NOACCT reporting classification, duplicate/error/precedence
handling, original input/output maps and unchanged bounds. Then qualify admitted
originals on CPU/ngspice and actualIntel with explicit workload deadlines. Continue
new model/analysis blockers toward50; do not repeat proven FO stopping diagnosis,
count tighter references/authored fixtures, loosen bounds or fake dynamics.

# Current checkpoint — complete-node VBIC model-only proof — 2026-12-02

This supersedes NEXT instructions below. Product source remains ad6cba6: frozen50
still20agree/26execute/30remaining; ZERO original-deck gains this checkpoint.
Read docs/vbic-reuse-plan.md, docs/vbic-provider.sdoc and
 evidence/vbic-model-only-20261202.json. Raw E:/Artifacts/Spice-vbic-reuse-20261202T031251Z.
Native upstream VBIC model-only DC evaluation now passes4 authored NPN/PNP,
150C and M2 OP comparisons against independent ngspice. Every13-coordinate
Jacobian checked by central differences. Actual Rust Faer linear API solves
external proof corrections; no foreign Newton/integration/sparse solver linked.
This is NOT compiler/runtime integration or original FO execution. Safe owner
standalone crate is absent from root Cargo graph. Two real ownership/negative
checks pass with explicit trusted DLL; Windows x64 only. Own C facade/glue
coverage79.89%lines/51.77%branches; Rust/managed/vendor/product unmeasured here.
StrictDoc181documents778IDs and Sphinx9.1 parse/build pass. No new mutants/fuzz.

NEXT: integrate typed VBIC family through actual compiler/internal-node MNA,
Newton and existing sparse provider paths. Preserve electrical versus normalized
excess-phase coordinate roles; fifth thermal port ambient, no fake zero dynamics.
Start frozen original vbic/FO.cir nested707-pointDC, then FG and temp if real
Gmin/temperature/reporting semantics allow. Every original analysis/output remains
a gate. Dynamic AC/transient/noise/PZ and active thermal port still unsupported.
Do not repeat closed diode/DDT/BUG981 diagnostics or count authored proof as gain.
Continue toward50originals; commit each verified coherent product gain. No CI.

# Current checkpoint — exact output points and capacitive increments — 2026-12-02

This supersedes older NEXT instructions below. Read docs/explicit-output-points-plan.md,
docs/explicit-output-points.sdoc and evidence/explicit-output-points-20261202.json.
Final frozen50:20agree,26execute,6numerical disagreements,22preparation refusals,
1TTL timeout and1BUG981 physical-audit failure,30remaining. All20 prior agreements
retained. ZERO new agreeing/executing originals. Full raw
E:/Artifacts/Spice-explicit-breakpoints-20261202T021738Z/full50/summary.json completed
618.187458s with source-content provenance valid. Do not count authored fixtures.

Generated whole-card OUTPUT OUTPUTTIMEPOINTS now binds finite ordered root
parameter seconds (max1024) through typed BreakpointsS to accepted native events.
Source corners/adaptive control/work ceilings remain; reporting selects exact
retained rows and preserves raw history. Missing/duplicate/malformed rows refuse.
Comparison retains ALL old native-grid checks and adds authored-point checks;
external RAW is bracketed with no extrapolation. Extra checks are finite sampled
conformance, not a global waveform guarantee. Cadence, TIMEINT breakpoint syntax
and ERROPTION remain open. Bare output acceptance is not physical execution.

BUG981 now passes preparation but still fails moving2V/1F physical KCL audit:
1.0397017951441212e-9A vs1.3905484975952903e-10A. Bounds unchanged. An isolated
steady2V/1F witness reproduced old1.4043e-8A ghost current; capacitive increment
coordinates fix it while verifying both increment and absolute equations.
Only capacitor-containing/no L/no mutual profiles opt in. An unrestricted
prototype regressed coupled-coil residuals, so flux retains its original form;
existing coupled test passes. Original moving charge representation remains open.
The earlier authored EXP/RC diagnostic also disagreed with default ngspice;
raw retained, no gain. A separate linear PWL driven1k/1u RC has analytical V/I,
exact4 output rows and complete-map agreement on Faer AND actual Intel against
stock ngspice. Its identical bytes also pass staged RSpice helper Transient;
helper criteria/phases differ. One-shot timings retained; no speedup claim.

Full frontend1573pass/62skip,syntax662/1skip,client96pass/0skip. Client first
attempt had48 harness setup failures: explicit native root/executable and E:
fixture-copy workaround fixed the rerun. Test csproj fixture-copy still assumes
default bin paths: track rather than copying to C:. Targeted managed/native16pass
includes original failure counterexample, not16original passes. Rust64library
plus4authored/5adaptive/2controlled-charge/8linear-startup tests pass. Two causal
Cargo mutants caught after fresh baseline (event-count boundary, TRAP increment
sign); frozen4411 unchanged. Managed line/branch and native scoped line coverage
recorded; Rust branches unavailable. Actual16Intel circuit gates and FP64 fault
probe pass. StrictDoc180docs776IDs449parents and Sphinx9.1 pass.

Use explicit release/intel-opencl engine-capacitive.exe under the new raw root,
SHA3dc5e9a0a3640dcbb7b8f4743ae26b10fa956d6b9c72a6162efa963dadc2141c.
Build-capacitive-final.json binds configured/integrator/linear_dynamic hashes.
Normal target rebuilt after coverage; mutation target stays separate. Do not
reuse older binaries or mistake restored mutation source for unmutated rlibs.

NEXT prioritize shared physical model/analysis capability across the frozen
refusals, especially a bounded VBIC/model-provider reuse assessment and actual
native integration, or transmission support. Inspect exact primary sources,
licenses and existing provider interfaces before implementation; no restricted
RSpice copying or unapproved legacy-runtime migration. Do not spend another
wake repeating already diagnosed diode stopping, DDT startup/AC or BUG981 audit
failures. They remain open; numerical representation work needs a sound design,
not weaker audits, omitted currents or altered original inputs. Preserve the
completed sensitivity/control foundations and all20 previous agreements.

# Current authoritative checkpoint — bounded DDT and diode diagnosis — 2026-12-02

This section supersedes older NEXT instructions below. Read
`docs/behavioral-derivative-plan.md`, `docs/behavioral-derivative.sdoc` and
`evidence/behavioral-derivative-20261202.json` before further work.
Fresh frozen full50: 20agree,26execute,6numerical disagreements,1TTL operation
timeout,23preparation refusals,30remaining. All20 prior agreements retained.
Zero newly agreeing originals; unchanged ddt.cir now executes. Its voltage
agrees but two positive-time current samples differ by up to pi amps. Tightening
only oracle stopping settings does not remove these two differences. Keep them.
An authored AC witness documents another semantic gap: our controlled-charge
DDT returns j*omega while pinned ngspice B-source DDT returns zero. This is not
an AC compatibility gain. No samples omitted and no tolerances weakened.

All FIVE diode default disagreements reproduce; oracle-only tighter stopping
settings remove all five using the same saved engine trajectories. Do not repeat
that diagnostic or deliberately degrade the model to claim a default gain.
Pinned RSpice reports these originals passing under its own2% bound; this is not
our strict current/capacitance comparison. No restricted source was copied.

DDT reuses generated ANTLR, signed affine voltage forms and existing positive
capacitor/VCVS/CCCS primitives; no new lexer, native device or interpreter.
Mixed/nonlinear/nested derivatives, voltage outputs and invalid coefficients
refuse atomically. Stateful lowering is requested-only. Opt-in adaptive linear
TRAP startup now uses a bounded tolerance-scaled bootstrap; DC sample, caller
bounds and default-off/nonlinear/fixed-grid startup remain separate. Finite
analytic startup/AC witnesses are not a global interpolation guarantee.
Targeted startup multiplier mutant is caught after a fresh passing baseline.
Actual Intel circuit/probe gates pass; no whole-DDT GPU qualification.

Raw E:/Artifacts/Spice-diode-diagnosis-20261202T011154Z. Final full50/summary.json
completed603.3584996s, provenance_valid=true. Explicit release/intel-opencl
engine-release.exe hash4de25bf34ec0e0907de253301bd6ae1530570dd10e16a050e13b5d57172e5a30;
new configured.rs source8584fd2d893a57a33c9f5895206b7ee10dc732fb87f5f7ca422e037a57954a4c.
Native full suite did not run: scoped14 startup/adaptive tests plus extra AC
witness and16 actual Intel checks. Managed full suites and scoped line/branch
coverage recorded; Rust branch coverage unavailable. No broad Stryker/fuzz run.
Use the explicit new engine for future replay, not older pre-bootstrap binaries.

NEXT advance physical shared blockers (transmission lines, model/analysis gaps,
remaining output/integration options or device-local TTL convergence) from the
actual frozen refusal inventory. DDT startup/AC compatibility remains open.
Do not spend another wake repeating the completed diode diagnosis, report a
partial execution as a gain, or claim fifty completed while thirty remain.

# Complete bounded linear sensitivity — 2026-12-02

Read docs/linear-sensitivity-execution.md and evidence/linear-sensitivity-execution-20261202.json.
Four original sens-dc-1/dc-2/ac-1/ac-2 programs now execute their original checks,
with complete26/149/51/118 engineering-vector maps agreeing against ngspice.
Final frozen cohort:20/50 agree,25execute,5numerical disagreements,1TTL timeout,
24preparation refusals,30remaining. All16 previous agreements retained.
Bare root nominal-temperature linear profile only; inactive SI units remain
unknown, broader models/sweeps remain Draft. Preserve nonce/ordinal request IDs,
plan fingerprint, metadata guards and copied archival requests. Next investigate
the five real diode numerical disagreements with pinned reference source and
three-way evidence; do not repeat completed reporting/sensitivity foundations.

# Generated reporting identity templates — 2026-12-01

Read docs/control-identity-templates.md and evidence/control-identity-templates-20261201.json.
Private n_test/n_gold/vector_ assignments bind generated data fragments inside
unconditional terminal loops. Bare vector-identity references resolve copied plot
vectors, including physical aliases; missing values are errors. No string-driven
physical dispatch. Same authored fixture passes LU/Faer/Intel and ngspice, with
spaces around subtraction (ngspice rejects the adjacent spelling). Zero new
originals: latest full numerical cohort remains16/50,34remaining. NEXT implement
the complete344-vector sensitivity driver/result/archive/comparison/control path,
not another review of done loop/template infrastructure. Requirements stay Draft.
# Terminal literal-name loops — 2026-12-01

Read docs/literal-control-loops.md and evidence/literal-control-loops-20261201.json.
Generated foreach now supports ordered simple-name lists with duplicates as well
as legacy integer-vector loops. Ordered admission permits terminal loops after
the last physical analysis; nested/conditional loops, plot mutation, analysis
dispatch and early exits remain refused. Iterator writes and string/numeric CP
type shadowing explicitly refuse. All existing semantic budgets remain unchanged.
Authored actual Faer/Intel OP and identical ngspice program pass; normal CLI and
the unchanged xpressn-3 numeric-loop replay pass. This adds ZERO original decks:
latest full numerical replay remains16/50,34remaining. Generic string templates,
vector-identity substitutions and complete sensitivity execution remain open.

647Syntaxpass1skip,1531Frontendpass50skip,targetedNative8pass; FsCheck32 Replay
405,20261201. Stryker selected literal validator12killed/1nativeignored,0survivors;
off-scope compile/filter outcomes are not kills or a global score. Scoped target
and causal tests unchanged across later review fixes. Source review caught a
comparison flag shadowing an iterator; failing regression and runtime/admission
guards fix it. Real StrictDoc178docs771IDs444parents and pinned Sphinx pass.
No Rust/numerical source change or fresh full50/RSpice/GPU routine qualification.
All raw artifacts remain E:. NEXT implement generated safe templates and vector
name substitution, then the full344-column sensitivity driver/result/archive
path for four unchanged sens originals. Do not repeat the completed loop/header,
named-plot, bookmark/strcmp or nearest-even foundations.

# Original nearest-even rounding — 2026-12-01

Read docs/nearest-even-rounding.md/.sdoc and evidence/nearest-even-rounding-20261201.json.
One genuinely new original xpressn-3 now runs and agrees:87mapped root voltages,
29cases/87original checks, zero failures/exit0 on Faer and LU. RSpice also reports
zero upstream analysis mismatches. Full frozen50:16agree,21execute,5unqualified,
1fourbitadder timeout,28refused,34remaining;493.866s, valid unchanged content provenance.
All15previous agreements persist. Source includes typed nearest_even through
managed/native/audit, real/complex reporting nint, real floor/ceil, dotted numeric
loop templates and original InternalNodes on both reporting paths. Pure-time
rounding remains refused. Authored small hierarchies pass LU/Faer/actual Intel;
no whole-original GPU qualification. Full629Syntax/1skip,1524Frontend/49skip,
88scoped native,16routine Intel plus FP64 gate pass. One selected cargo-mutants
match-arm deletion caught on its intended nearest-even test; frozen4411 unchanged.
Coverage/timings and failed setup attempts are bounded in evidence. Normal mutable
Cargo target contains instrumented coverage outputs: invalidate/rebuild the owned
crate before ordinary reuse. The copied engine-release.exe is independently hashed.

NEXT complete generated literal-name loops/templates and the full linear
sensitivity parameter/result/archive/control path for four sens originals.
The typed bookmarks/strcmp foundation below is already done; do not repeat it.
No further original gain, full SPICE, Linux, speedup or production claim.

# Typed reporting bookmarks — 2026-12-01

Read docs/control-bookmarks.md and evidence/control-bookmarks-20261201.json.
Generated set/strcmp productions now copy plot identities to gold/local_/testvar_
and compare them into __ numeric flags. Saved-variable setplot restores frontend
local admission as well as runtime values. Zero/sign are portable; nonzero strcmp
magnitude is normalized. Signed flags are atomic under exponentiation. Unknown
or conditional frontend bookmarks refuse; physical/global set targets are not
silently interpreted as strings. The authored example runs on Faer/Intel/ngspice.
ZERO new original gains: frozen50 remains15agree/35remaining. Literal-name loops,
templates and the complete344-column DC/AC sensitivity driver remain open.
Continue those, without treating the authored example as an original gain.

# Named reporting plots — 2026-12-01

Read docs/named-control-plots.md, docs/linear-sensitivity-control-plan.md and
 evidence/named-control-plots-20261201.json. Typed setplot new/literal/$curplot,
source-identified copied complex plots, native unknownN/opN/dcN identities,
qualified voltage/current probes and independent per-plot local/unlet admission
are implemented in the bounded profile. Legacy scalar persistence is retained
separately. Unknown/conditional frontend selectors refuse atomically; no shell
execution or budget increase. Actual authored OP/DC checks run on Faer and Intel
OpenCL and in ngspice; complex stored AC vectors are unit-tested. This is ZERO
new original-deck gains. Last complete frozen cohort remains15/50 agreeing;
no new full50 or native model qualification is claimed.

NEXT implement typed string bookmarks/strcmp/literal-name loops, then the full
linear sensitivity parameter/result/archive/control path for the four original
sens regressions. Their21 checks are not the full344 engineering-vector scope.
Do not zero-fill unsupported derivatives or recount authored fixtures. Broader
requirements remain Draft. TTL local limiting/full-step and same-factor sparse
refinement experiments were rejected; do not repeat them as untested fixes.
All bulk paths and honest coverage/mutation limits are in bounded evidence.

Prior checkpoints below are historical.
# ASRC function checkpoint — 2026-12-01

Read docs/asrc-functions.md/.sdoc and evidence/asrc-functions-20261201.json.
One new agreeing ORIGINAL: regression/parser/bxpressn-1.cir, unchanged hash,
622mapped OP values and155authored controlchecks,0failures/exit0 onFaer AND LU.
Fresh RSpice upstream comparison also0mismatches. Full frozen50 release replay
675.6835393s:15agree,20execute,5executed-unqualified,1executionfailure,29refused,
35remaining; valid source/content provenance with no changedpaths. Do not recount.

Reuses ANTLR/ParameterEvaluator with an explicit ASRC-only constant profile:
u/uramp/u2, exact zero comparisons, monotonic ascending/descending PWL with
extrapolation. Normal numparam is unchanged; macros retain precedence/budgets.
Nonfinite PWL intermediates explicitlyrefuse rather than hide finite/inf=0.
Typed native/managed min/max preserve operand-order value/slopes at ties and
check both domains; puretime profile stillrefuses these nonsmooth operators.
Measured1090terminal names required reporting2048capacity; loop/vector/command/
plot/cell bounds unchanged. CPU1535/Intel256unknown limits remain independent.

1513Frontendpass47skip;583Syntaxpass1skip;28nativepass across6targets, including
4extrema tests and32Proptest cases seed2026120105. Fourselectedcargo-mutants
value/slope tie mutants CAUGHT with intendedtest failures and freshbaseline;
no global score/frozen4411epoch change.175StrictDoc docs765IDs438parents;
pinnedSphinx9.1HTMLpasses.16routineIntel+FP64pass; authored OP/DC100checks per
Faer/actualIntel agree againstngspice; authoredgain0, fulloriginal aboveGPUlimit.
Measured coverage scopes/limitations and rejected diagnostic attempts in evidence.

Contended unequal-scope timings are not a speed ranking: medianpreparedFaer57.366ms,
preparedLU184.211ms, ngspiceoriginalconsole300.152ms, RSpiceanalysisprobe188.836ms;
normaldefaultLU CLI3157.322ms. Entry preparation/archiving remains material;
profile matched normal-entry workloads before claiming acceleration.
NEXT TTL numericalcontinuation failure0.5889892578125 (118.418srelease), shared
physical/control blockers, full diffpairSENS576outputs and5stockdiode mismatches.
Allbulk raw: E:/Artifacts/Spice-asrc-functions-20261201T045000Z. Main/CIunchanged.

Prior checkpoints below are historical.
# Grounded junction/expression checkpoint — 2026-12-01

Read docs/grounded-junctions.md/.sdoc and evidence/grounded-junctions-20261201.json.
Validated ground-to-ground SpiceDiode now retains identity/laws/observables;
other shorts still refuse. Fixed a real RC invariance defect: an inactive ground
junction had changed first trap output49.751uV to99.010uV by selecting BE startup.
Model presence remains for validation/DC/AC; nodal effects select timestep paths.
Authored grounded RC OP/AC/TRAP agrees with fresh ngspice on Faer AND actualIntel.
Surrounding expression whitespace preserves physical ranges; constant conditions
reuse parameter semantics, excluding runtime references even in inactive branches.
2048elements now admitted, with separate512node/1535CPUunknown preallocation guards;
Intel remains256unknowns. Originalfourbitadder now node_budget; originalbxpressn
now unsupported_expression. Neither completed: ZERO new original gains.
Full50 completed643.601s, valid content provenance:14agree,19execute,5unqualified,
31refused,36remaining.1455frontendpass47skip;581syntaxpass1skip;5groundnative,
2elementnative,29legacyboundary checks pass;16Proptest seed2026120104. One selected
cargo-mutants27.1 predicate-returnfalse mutant caught with intended active-model
regression; not global score.174StrictDoc docs762IDs435parents and pinnedSphinx9.1
HTML pass. Separate coverage scopes and unmeasured native branch/legacy/text/CLI/
GPU areas documented.16routineIntel+FP64 pass; no speedup/fullGPU claims.
NEXT measure full TTL model-composition node/element/branch counts in bounded
private preparation before more capacity escalation. BJT composition creates
multiple sensor/private nodes per device. Continue bxpressn unsupported expression
using original ranges and pinnedRSpice source; do not count preprocessing alone.
Original diffpair SENS576columns and5stock-default diode disagreements remain open.

Prior checkpoints are historical.
# Larger circuit/reporting checkpoint — 2026-12-01

Read docs/node-capacity.md/.sdoc and evidence/node-capacity-20261201.json.
One newly agreeing ORIGINAL: regression/parser/xpressn-1.cir, unchanged input,
472mapped OP observables plus its118control checks executed,0failures/exit0.
RSpice fresh upstream comparison also0mismatches. Final frozen50Faer replay
396.708s:14agree,19execute,5executed-unqualified,31notexecuted,36remaining,
valid source-content provenance. Do not recount this case on later wakes.
Root cause was an unnecessarily small128node/256unknown CPU envelope, followed
by256input/64foreach reporting budgets. Managed/native/text agree on512nodes
includingground; CPU matrix/CSC/capabilities admit1535unknowns. Other physical
and source budgets unchanged. Intel remains256unknowns with explicit rejection
before real/complex host dispatch; large original is NOT GPU qualified.
8node contracts,16Proptest seed2026120102,49legacy boundary checks pass;
1445frontend pass47skip,572syntax pass1skip,32FsCheck replay8131,2026120103.
16routineIntel+independentFP64 pass.173StrictDoc docs758IDs431parents; pinned
Sphinx9.1 warning-as-error HTML builds. Separate measured line/branch scopes
and native branch unavailability retained in bounded evidence. Stryker5.0 had
3556CompileError/4156excluded, ZERO viable/NO score due instrumentation safe-mode
rollback (goto-case constants and pattern definite assignment). Not kills.
One private explicit513guard fault:6baselinepass→1intendedfail/5pass→6restoredpass,
source restored; not a framework mutation score. Frozen4411epoch unchanged.
Timings: prepared child38.21ms, RSpice original child97.287ms, native original
console114.473ms with118assertions. Unequal preparation/reporting/build scopes;
no speedup claim. CLI archives original OP successfully, separate from corpus
control reporting and independent numerical qualification.
NEXT: fourbitadder now reaches a same-node diode rejection (D1clamp inside NAND;
RSpice original transient already passes). Investigate safe zero-voltage diode
binding without admitting inconsistent voltage sources or dropping physics.
Bxpressn now reaches quoted-expression whitespace span rejection (line10column26);
AffineVoltageExpressionEvaluator compares AST endpoints with untrimmed expansion
length. Preserve source ranges when accepting outer expression whitespace.
Further dynamic function/physical-model gaps may follow. Original diffpair SENS
576model/secondary columns and5stock-default diode disagreements remain open.
Continue remaining36 originals with unchanged inputs/tolerances and honest counts.

Earlier checkpoints below are historical.
# Requested voltage-transfer execution checkpoint — 2026-12-01

Root `.tf` now binds to the actual prepared circuit and executes in authored
order through the shared API, archive command and native qualification runner.
The authored OP/TF/AC/TF fixture agrees on Faer and actual Intel against ngspice,
including all three finite port quantities per transfer. No fake native samples.
Full50 replay418.260s:13agree,18execute,5unqualified,32requested refusals,
37remain, valid content provenance. ZERO additional original-deck gains:
both diffpair originals still require SENS (576native columns in inspected case).
See docs/requested-transfer-functions.md/.sdoc and
 evidence/requested-transfer-functions-20261201.json for exact scope/hashes.
1438frontend pass47skip;563syntax pass1skip;3Pester pass;32FsCheck cases replay
8129,2026120101. Two comparator boundary survivors caught after meaningful
absolute-boundary/relative-scaling tests;6/6selected Stryker mutants killed,
715compile-error candidates and1930filter exclusions are not kills or coverage.
172realStrictDoc documents755IDs428parents pass;16Intel routine checks and
independentFP64 pass. Coverage and timing limits recorded in bounded evidence.
NEXT requested SENS/model parameter population and shared control blockers;
continue the frozen37remaining originals without altering inputs or tolerances.

Prior checkpoints below are historical.
# Current analytic-result delivery checkpoint — 2026-11-30

Read docs/requested-analytic-archive.md/.sdoc and
 evidence/requested-analytic-archive-20261130.json. Shared API now refuses an
unbound empty operation with a typed Diagnostic and observes cancellation;
normal Run-RequestedDeck archives real PZ execution results instead of deriving
success from an empty point set. PZ roots previously WERE checked during
preparation; this fixes delivery/shared boundary behavior, not new PZ physics.
No invented native point; authored operation order and independent later work
remain explicit. Future TF/SENS must bind typed operations/results end to end.

Full50Faer replay437.759s:13agree,18execute,5unqualified,32requested refusals,
37remaining, valid content provenance/no changed paths. ZERO additional original
count: ac-resistance was already qualified, and is now rechecked byte-identical
through the normal command and against ngspice onOP/AC/PZ. RSpice upstream is
SMOKE, not numerical agreement; its timing probe executes2of3requested analyses.
Do not promote either into complete numerical/timing evidence. Prepared roots
are distinct from requested execution archives and whole control-program parity.

1422frontend tests pass47skip;3new shared-boundary tests red-to-green;5Pester
end-to-end checks pass, including protocol failure followed by successfulPZ;
64FsCheck CLI cases replay8123,2026113031 pass independently of the broader suite.
Coverlet.Console10.1.0 now pinned in dotnet-tools.json; private runner COPY is
instrumented with --include-test-assembly and [Run*]*, dependencies excluded,
then restored/hash-checked. CLI108/111lines114/184branches. Managed dependency
scope25113/31166lines8266/12227branches is separate, not additive. Native/GPU/
PowerShell and CLI OS-blocked cancellation paths unmeasured.171realStrictDoc
files752IDs425parents pass.16routineIntel and independentFP64 pass; no GPU PZ claim.
Stryker5selected API guard:4viable mutants caught,1redundant candidate tool-ignored;
100%only for those4, not whole project.3473unrelated compile-error rollbacks and
4181out-of-filter candidates are NOT covered mutants. Private lost-result fault
catches4intended missing-artifact failures after5passing cases; source restored.
Frozen4411epoch unchanged. Raw E:/Artifacts/Spice-analytic-archive-20261130T234606Z.

NEXT actual requested TF/SENS integration: reuse existing selection helpers and
trace generated metadata, actual options/frames, execution, typed results,
normal CLI archive, control plots/reporting and full ngspice comparison. Extend
PZ-only analytic binding explicitly; don't bypass the new empty-operation guard.
Sensitivity model/secondary columns remain outside the old helper's scope.
Main/CI remain preserved; small verified skip-ci development pushes authorized.

--- Previous checkpoints retained as history ---
# Current affine-function checkpoint — 2026-11-30

Supersedes prior counts/NEXT: full frozen50Faer replay completes565.938s with
18execute,13agree,5executed-unqualified,32requested refusals;37remain open.
Content provenance is valid with no changed paths. Read
[bounded evidence](evidence/affine-runtime-functions-20261130.json) and
[function contracts](docs/affine-runtime-functions.md).
One new unchanged original regression/func/func-1.cir agrees onLU/Faer/Intel:
requestedOP, all68root voltage/branch-current observables, no exclusions.
RSpice fresh-ngspice upstream comparison also passes0mismatches. Conditional
console loops remain separately omitted by our ordinary-analysis profile.
Thirteen is cumulative, not12plus13; authored/refined fixtures earn no gain.

DONE: preparation-only generated-ANTLR affine function expansion, numeric
formals separate from literal v()/i() names, definition function lookup separate
from actual caller numeric frame, scalar short-circuiting and bound-aware
runtime-like formal names. Expanded origins conservatively identify the whole
original call expression. Existing single-control nonlinear dispatch preserved.
Three automated review findings have regressions and causal fault witnesses.
24focused tests,64FsCheck cases(replay8121,2026113027),1419frontend pass/47skip,
563syntax pass/1skip. Coverlet25106/31163lines8263/12225branches, separate syntax
7543/11760lines2913/5438branches; not additive. Helper108/108lines120/140branches.
170StrictDoc documents/750IDs/423parents parse. FourPester admission tests pass.
Stryker5instrumentation rolls back the owner: no score, not proof of220bad
production mutants. Three explicit named binding/namespace fault replays catch
intended tests after24passing baseline cases; private source restored.
Authored OP/AC/transient agrees onFaer/Intel,6signals/81native transient points.
16routineIntel and independentFP64 gates pass. No fullGPU/SPICE/Linux claim.

Raw E:/Artifacts/Spice-runtime-functions-20261130T224352Z. Full replay MUST set
SPICE_BSIM482_HOST to the pinned compatibility DLL and a valid E: model-log root;
an earlier unconfigured report retained unavailable model evidence, not regressions.
Tested tree was modified relative to parent24f72a0; content hashes, not a false
clean-tree assertion, bind the new checkpoint. Current native engine is reused.
Post-replay public workflow median206.13ms, prepared child46.30ms,RSpice83.85ms,
ngspice complete original program42.76ms. Unequal scopes, no release speed claim.
Next inspect common requested TF/SENS wiring and control plot contexts: existing
TransferFunctionSelection/SensitivitySelection helpers already exist, so reuse
and qualify them rather than rebuilding. VBIC/transmission and five stock-default
numerical gaps remain. Preserve main/CI and the frozen4411mutation epoch.

--- Previous checkpoints retained as history ---
# Current resistor-current checkpoint — 2026-11-30

Supersedes previous NEXT/counts: frozen50stock-ngspice-default replay completes
with17execute,12agree,5unqualified,33refused;38remain. New BUG_801/leadExp.cir
agrees onCPU and RSpice's upstream transient comparator. Its explicit Xyce mode
is a negative contract, not Xyce conformance. No input or analysis was altered.
Read evidence/resistor-current-20261130.json and docs/resistor-current-probes.*.
Requested positive-linear resistor I(R) uses per-frame cached zeroV sensing,
preserving original R ID, AC law and signed current. Synthetic AC is zero and
not exported as an original native branch. F/H admission remains unchanged.
1395frontend tests pass/47skip;11focused tests include64FsCheck replay8113,2026113025.
169StrictDoc docs/747IDs/423parents validate. Coverlet24983/31047lines8119/12075branches
has limited/generated/local-function scope. No Stryker candidates for constructor
rewrite: no score.3explicit physical-contract fault replays catch on intended
assertions after11passing baseline tests; private source restored, clean profiles.
Authored OP/AC/transient agree onFaer/Intel; longer original Intel call fails.
RSpice authored report retains4missing internal measurement-observer fields(NaN),
not a proven physical discrepancy or passing comparison. Do not silently drop data.
Git discovery now uses per-invocation exact safe.directory roots; exFAT corpus pin
is recorded correctly with no global config change. Do not repeat this fix.
Raw E:/Artifacts/Spice-resistor-current-20261130T214240Z. Continue actual remaining
model/control/transmission/function blockers; five diode default differences,
coarse RLC transient and longGPU timeout remain open. Main/CI remain untouched.

--- Previous checkpoints retained as history ---
# Current passive-hierarchy checkpoint — 2026-11-30

Supersedes previous NEXT items/counts. Additional50: **16execute,11agree,
5executed-unqualified,34refused,39remaining**. Complete full50 Faer replay has
valid source-content provenance and no changed paths. One new unchanged original,
ISSUE_267/test_a2.cir, now agrees on its complete one-point requested DC grid:
three root voltages plus source current, LU/Faer/Intel. A separate pinned RSpice
runner also agrees with fresh ngspice,0mismatches. This is11cumulative, not10plus11.
Authored diagnostic/refined fixtures never earn original-deck gains.

Read evidence/subckt-multiplier-20261130.json, docs/subcircuit-multiplicity.md/.sdoc.
Undeclared X-call M is immutable frame metadata for qualified R/C/L/V hierarchy.
R/L divide,C multiplies; total authored inductor IC stays unchanged. Formal M
retains scalar meaning; scalar collisions, nonlinear/current/controlled/coupled
and local primitive-M composition remain explicit refusals. Do not redo this slice.

1384frontend tests pass/47skip and563syntax tests pass/1skip, separately covered.
22focused cases include64FsCheck cases replay8105,2026113023. One selected
multiply-to-divide assignment mutant catches on intended parallel-equivalence
assertions after21passing baseline tests. Owner method exactly matches current
source; whole-file XML/private-frontend differences are explicitly recorded.
Coverage scopes24980/31046lines8069/12075branches and7543/11644lines2913/5288branches
are overlapping, not additive.168StrictDoc docs/744IDs/423parents validate.
16routine Intel plus independentFP64 pass. Reviewer found positive-subnormalR
reciprocal overflow; intended regression red then green, included final full suite.

Authored RLC OP/AC agree; coarse transient retains13current mismatches. Separate
.01us refined witness agrees on2015CPU transient coordinates/all5root observables.
UIC agrees on61common coordinates;1startup sample excluded under existing policy.
Intel refined OP/AC agree, but transient times out at30s: no dynamicGPU pass.
Warm public .NET pipeline49.47ms median, prepared child35.56ms, stock ngspice
133.61ms, RSpice probe86.01ms. Cold archive CLI4.53s; scopes differ, no speedup claim.

Raw E:/Artifacts/Spice-subckt-multiplier-20261130T204127Z. Initial partial full50
was stopped as superseded; only full-fifty-faer-final supplies current counts.
Plain exFAT corpus Git ownership lookup fails; exact per-call safe.directory
revalidation confirms29c28a022625fd7cc2c56ead1cce2d3066663074, while raw coordinator
corpus_commit remains empty. Input/source hashes remain intact; no global trust
setting changed. Repair this metadata omission in a later coherent tool checkpoint.
Continue actual remaining shared physical/model/control blockers and preserve
five diode stock-default differences. General multiplicity, dynamicBSIM4,
broader topology, Linux/fullGPU/production/fullSPICE qualification remain open.

--- Previous checkpoint retained as history ---
# Current geometry-binning checkpoint — 2026-11-30

Selected additional50: **15 execute,10 agree,5 executed-unqualified,35 refused;
40 remain**. Latest full Faer replay completed all50 with valid source provenance.
One new original is tests/ngspice/regression/model/binning-1.cir, unchanged input:
all four requested OP voltages agree with stock ngspice on LU, Faer and actual
Intel. This is10cumulative, not9plus10, and not full control-program parity.

Read evidence/model-binning-20261130.json. Geometry binding now uses actual
instance parameter frames, SI dimensions and upstream endpoint tolerance.
Missing base names defer; invalid/overlapping/incomplete bins refuse atomically.
Native BSIM4 VERSION4.8/4.82/4.83 spellings preserve upstream dispatch, and a
whole Boolean simplification permission does not select an approximation.
WNFLAG, overlap declaration order, dynamic BSIM4 and broader topology remain open.

1362managed tests pass/47skip;20focused tests include64FsCheck cases replay
7095,2026113021.19ABI tests pass with instrumented C facade168/187lines and
184/290branches. Managed scope24964/31030lines8044/12047branches.167StrictDoc
parse checks and16routine Intel/FP64 gates pass. Mutation results are recorded
separately in the evidence; do not infer full-source coverage from a narrow span.
Timings are debug/probe scope only: ours prepared child193.25ms and RSpice336.08ms;
ngspice original emits no requested RAW so its comparable median is unavailable.
These scopes do not establish a speed ranking or RSpice numerical agreement.

Raw E:/Artifacts/Spice-model-binning-20261130T193912Z. Keep all artifacts onE:.
Continue actual remaining common physical/model/control blockers. Do not redo
BSIM4 reuse assessment or completed Rust DC integration. Preserve native lineage,
all requested observables and established unweakened comparison bounds.

--- Previous checkpoint retained as history ---
# Current native deck checkpoint — 2026-11-30 (supersedes historical NEXT items)

Read evidence/bsim4-lineage-20261130.json and evidence/bsim482-rust-20261130.json.
Verified implementation commit38d03043174ca9b6ac92bf5dc4b1137349abce45 follows
 d7e6eb9 on fix/deck-blocker-implementation. Native Rust binding, full independent
gate-node preparation/MNA/Newton/DC audits and typed frontend are IMPLEMENTED.
Do not repeat the reuse assessment, kernel spike, ABI1.0 or Rust integration.

Selected additional50:14execute,9agree,5executed-unqualified,36refused;41open.
All nine BSIM4_v4p82 originals agree on all3300DC coordinates on LU and Faer,
including mapped gate/drain/body currents. This is9cumulative, not5plus9.
Faer logical completion retains the budget-exhausted full50 report and replaces
only its unfinished420-point test10 row with a complete matched-source/runtime/
input tail. Raw reports are unchanged. LU completed all nine in one run.

Actual stock47+ dispatch sends VERSION4.82 through an earlier4.8prefix match
into4.8.3. A separately named model-only compatibility source preserves this
upstream behavior. Exact Berkeley4.8.2 remains separate. ABI1.1 reports checked
source lineage; successful engine results expose device_model_lineage info.
The formatted fatal callback omission caused a real invalid-geometry crash and
is fixed. LegacyABI1.0 refuses; no weakened bounds or omitted signals earned gains.

Next: shared physical-directive/model blockers, model binning and requested
control/analysis semantics, plus five diode default-oracle differences. Inspect
actual remaining rows before choosing; do not tune physically accurate equations
to approximate a loose default oracle. The user target remains50new agreements.
AC/transient/charge/NQS, broader topology, Linux, full originalGPU corpus and
speed qualification remain open. One actual full-node MOS witness matchesLU/
Faer/Intel; that is not whole-corpus GPU qualification.16routine Intel andFP64 pass.

60library+828aggregate pass(10ignored);5core including32Proptest seed2026113017;
1host unit+5native per lineage;16ABI each exact/compatibility/instrumented;
4Pester negatives;167StrictDoc parses;2selected ABI/lineage mutants caught.
C facade165/184lines176/282branches; host109/124lines; five-test core1317/8615lines,
Rust branches unavailable. Managed1342pass/47skip coverage is unchanged prior
scope. Coverage helper now selects exact Cargo dev artifacts, not filenames.

Raw E:/Artifacts/Spice-bsim4-dialect-20261130T175105Z; current module under
provider-safe/code/spice_bsim4_ngspice47.dll. See its manifest/hash and ignored
work/bsim4-dialect-checkpoint.json. Configure trusted SPICE_BSIM482_HOST and
SPICE_BSIM482_LOG_ROOT; decks cannot select code paths. New builds use
scripts/Build-Bsim4NgspiceProvider.ps1 with pristine pinned ngspice source;
exact archive builder remains separate. Production source/main is unchanged.

## Historical checkpoints below — preserve evidence, do not redo their NEXT items
## Current BSIM4 opaque DC ABI checkpoint — 2026-11-30

Read evidence/bsim482-abi-20261130.json and the opaque-ABI section of
evaluation/Bsim482.Kernel/README.md. Exact4.8.2 now has a versioned DC-only opaque
C interface: typed scalar catalog, owned model/geometry lifetime, frozen setup,
complete local-node F/G, explicit diagnostic path and structured failure codes.
40combined contracts pass (24probe+16ABI); finalMSVC16ABI pass separately.
Full5node and11node NMOS/PMOS G differences,16FsCheck replay7093,2026113013,
five independent ngspice current fixtures incl100/-55C andNF5 are verified.
Two authored topology faults detected, not a maintained C mutation score.
Finite absolute voltages can overflow differences: guard before upstream fields
are touched; redINPUT1/actualMODEL5 and corrected readiness regression retained.
Output slots are poisoned withNaN to detect missing writes. Provider141/145lines
(97.24%) and168/246branches(68.29%); upstream scope5112/13814lines2559/6252branches.
167StrictDoc docs and3Pester negatives pass. Existing16Intel circuit/provider and
independentUHD630FP64 pass; not BSIM4GPU. No Rust/product wiring or original gain.
NEXT is the safe trusted Rust binding, then complete internal-node preparation,
MNA, audits and Newton integration before the nine original DC grids. Never
collapse internal nodes, substitute BSIM3/MOS1, or count external simulations.
Q/C/history, AC/transient, concurrency, Unicode diagnostics andLinux remain open.
Raw E:/Artifacts/Spice-bsim482-abi-20261130T161255Z. Additional50still50open.

## Previous fixed-bias reuse checkpoint

The additional50 remains5execute/45refuse/0stock-default agree/50open.
Do not count the independent candidate engine as our simulator.
Read docs/bsim4-reuse-assessment.md/.sdoc/plan.md and
 evidence/bsim4-reuse-20261130.json. Exact Berkeley4.8.2 archive is available
underECL2, SHA04878dcfa5ef22ce50798011cc76d31aa97bcbaaab1e8c52dc1cc5078fe872c2.
Recommended NEXT: bounded exact-model C adapter exposing full F/Q/G/C and
internal gate/body topology; Rust retains analyses/Newton/accepted state. Do not
retype equations, approximate BSIM4 with BSIM3/MOS1 or embed a foreign simulator.
The exact4.8.2 model-only C kernel now compiles and executes with MSVC and LLVM.
Read evaluation/Bsim482.Kernel/README.md and evidence/bsim482-kernel-20261130.json.
23tests pass per compiler, including32FsCheck cases seed7091,2026113011,
signed G/C finite differences and three independent ngspice fixed-bias cases.
Followup24LLVM tests add enforced artifact-root refusal;MSVC23remain separate.
Two authored history faults are detected, not a general C mutation score.
Owned facade coverage83/93lines(89.25%),120/184branches(65.22%). Upstream compiled
C5486/14365lines and2507/6314branches is limited profile evidence, not model closure.
Three acquisition/output Pester negatives pass;167real StrictDoc docs parse.
Existing16Intel circuit/provider tests and separateUHD630FP64 pass, not BSIM4GPU.
Review fixed polarity-normalized histories, missing reverse-body histories and
empty-bias refusal. Do not confuse intrinsic query charge with terminal-historyQ.
NEXT: opaque trusted native ABI plus parameter metadata and full internal-node
description into preparation/MNA/audits, then original nine DC sweeps. Existing
BSIM3 four-terminal stamping cannot silently collapse BSIM4 gate/body topology.
Rust keeps Newton/analyses/history; NQS and productAC/transient remain unavailable.
Raw E:/Artifacts/Spice-bsim482-kernel-20261130T150757Z. No original gain;50stillopen.

SpiceSharpBSIM3.2.0/SpiceSharp3.2.3 evaluation executes9original nestedDC sweeps
on a separately labeled native-grid diagnostic:3300coordinates,5all-column
agreements/4NMOSgate-current disagreements. Ordinary framework grids drop
endpoints onall9. A bounded refined test4 reference retains43gate failures.
SpiceSharpBSIM source is4.8.1-tagged; accepting4.82 is not exact-model parity.
RSpice live-reference runner passes9/9for original printed twoV/drainI columns;
extra gate-current comparison is unavailable. Never compare its oracle-inclusive
wall time as solver speed. Old timing probe refuses nestedDC. VA-Models BSIM4
headerCC-BY-NC4.0 is not a permissive production-reuse path.

Production spelling gap fixed: whole literal .opt/.option/.options TEMP now
reuses root Celsius handling. Mixed/invalid/duplicate/unqualified semiconductor
profiles still refuse. Authored temperature-option OP+6DCpoints agree LU/Faer,
not an original gain. Full1337managed passes/47skips,80.24%line/66.33%branch;
candidate5tests/64FsCheck seed7011,2026113007,58/59lines78/108branches;
Pester4passes286/319commands. One selected TEMP guard mutant killed;2576other
compileerrors/2236ignored are notkills.167StrictDoc parses. Actual Intel routine
and independent FP64 pass, not BSIM4 GPU qualification. Artifacts:
E:/Artifacts/Spice-bsim4-screen-20261130T140827Z. Preserve main and all raw results.

## Current additional-fifty checkpoint: bounded diode avalanche, 2026-11-30

User objective remains50 more original blocked decks, not50 syntax admissions.
Current additional-fifty cohort:5execute/45refuse/0stock-default agree/50open.
BV/IBV/NBV native law, independent KCL audit and reverse growth guard now run
all53points of diode_with_sidewall_nbv.cir on LU/Faer. Current ngspice profile
calibrates merged IS; omitted NS uses bottom avalanche scaling. Omitted NBV
inherits N. Forward VT stays separate from reverse VT. Refined diagnostic agrees
but stock10current and16cap coordinates fail; do not count an original gain.
Read docs/diode-avalanche-plan.md/.sdoc and evidence/diode-avalanche-20261130.json.
Native8targeted tests/256Proptest seed2026113005 pass;826combined+60library
pass with7ignored integration cases; all final native checks are observed.
Managed1328pass/47skip, coverage80.24%line/66.31%branch. Actual Intel circuit
and separate FP64 checks pass, not whole-original GPU qualification. Initial
mutation selection10:2caught/1missed/7unfinished; new cubic assertion catches both
scoped replay candidates. Preserve initial outcomes; no4411epoch rewrite.
Three-way contended debug timing is recorded; ours uses53child launches and
is materially slower. RSpice probe establishes point counts, not full values.
Next shared physical blocker: assess qualified BSIM4 reuse/provider integration,
then distributed-line families; do not substitute simplifiedMOS for BSIM4.
Artifacts E:/Artifacts/Spice-diode-avalanche-20261130T131137Z. Preserve main,
unknown work and the terminal frozen campaign. No CI dispatch. All bulk remainsE:.

# Current checkpoint: bounded sidewall dynamic references — 2026-11-30

Read docs/diode-sidewall-dynamics.md, docs/diode-sidewall.sdoc and
evidence/diode-sidewall-dynamics-20261130.json. This section supersedes older
current sections. Authored AC and transient charge witnesses agree on LU/Faer;
21frequencies and8019 positive native times, including a sidewall continuation
threshold crossing. The transient explicitly reports from1ps: native time-zero
Cd was uninitialized; its failed earlier comparison is preserved. These are NOT
new original-deck gains. The additional-fifty cohort remains four executing,
zero stock-default agreeing originals. Track it in issue69, separately from68.

The batch RAW reader now accepts a real capacitance scalar in a complex plot,
without inventing missing voltage/current components or discarding explicit
quadrature.1318managed tests pass/47skip;13targeted passes include256FsCheck
cases, replays3841,2026113003 and7741,2026113003 (gamma must be odd). Seven
selected scalar-decoder Stryker mutants are killed;81out-of-scope compile errors
and1043ignored cases are not kills. Rust numerical code and frozen4411 results
are unchanged. Draft requirements and other platform/GPU gaps stay open.

Child-wall timings are unequal-scope debug measurements, not release rankings:
AC ours55.19ms/ngspice185.38ms/RSpice114.84ms; transient5005.90/282.56/1087.82ms.
The RSpice core probe completes but does not independently export/compare all
waveform values. Its pinned executable is
E:/Artifacts/Spice-another-twenty-20261115T233944Z/rspice-timing-probe.exe,
SHAd51adedfd6c01facc533bac71d386fd3226bc9d0099e6f786ffff66cc1484acb.
Timing manifests now retain absolute tool paths. All raw outputs are on E:.
Next: actual diode BV/NBV avalanche or shared BSIM4 provider reuse assessment;
SENS needs full plot/control semantics, not just erasing setplot. Do not spend
an unbounded wake tuning accurate physics to approximate default-oracle error.

# Current checkpoint: complete property snapshots qualified — 2026-11-30

Read docs/endurance-snapshot-inputs.md/.sdoc and evidence/endurance-snapshot-inputs.json.
This section supersedes the previous current section below. Verified production
pin b8b957c5679595893acf831314f97ac9c5a19c6e replaces the incomplete Endurance
snapshot allowlist with Git working-tree inventory plus local Cargo closure.
25 unit tests (64 FsCheck cases, replay20261130,13),7 Pester contracts and3
selected new-helper Stryker guard mutations pass; native instrumentation also
has16 out-of-scope compile-invalid and208 ignored candidates. Scope matters.
Helper Coverlet90/90 lines,105/126 branches; supervisor/native code unmeasured.

Clean Run-VerifiedSoak property-only run20261130T102422Z-2a9248ef completes321
batches/739584 requested Proptest cases,18methods*128cases, budget_exhausted,
exit0, dirty=false, no pending seed/error. Requested12-minute outer window is
NOT a5-hour qualification. All1950 archive hashes rechecked. Raw at
E:/Artifacts/Spice-snapshot-bootstrap-b8b957c5-20261130T102400Z; exact source,
clean short checkout, actual binary/profile and hashes bound by canonical
work/nightly-property-qualified.json. Keep nightly explicitly SkipMutation;
this does not authorize another mutation epoch or change frozen4411 outcomes.
Prior failed midnight snapshot is preserved, not reclassified passing.

Latest user request: work on50 additional blocked originals. Fresh inventory
compat/ngspice/blocked-fifty-20261130-inventory.json remains0repaired/50remaining;
e32c002 records the observed fifty preparation refusals. Do not recount already
passing decks, syntax admission or earlier qualification-only fifties. Next
shared target: five diode sidewall profiles with PJ/JSW/CJSW/NS/PHP/FCS/MJSW/NBV,
total terminal current/charge AND requested N(D1:Cd) observable. Read bounded
work/diode-sidewall-next-assessment.json as assessment data, not implementation.
RSpice source is a reference, not assumed MIT code to copy; inspect exact licence.
Ngspice-vs-Xyce omitted-NS semantics differ. Use primary equations/licensed reuse
and explicit reference dialect; no tolerance/model approximations to earn decks.
The older fifty still1agree/3current disagreements/46refused. Separate cohorts.

# Current checkpoint: bounded intrinsic-Meyer source-corner restart — 2026-11-30

Read docs/source-corner-restart.md/.sdoc and evidence/source-corner-restart.json.
This supersedes the previous current section below. Source J:/dev/spice-deck-next,
fix/deck-blocker-implementation; verify actual HEAD/status/remotes each wake.

The new physical outgoing-step cap is .005 times approach h, with the authored
floor, ONLY for adaptive TRAP and nonzero intrinsic MOS1 oxide. No API/comparator
or authored-control/tolerance changes. BE/fixed/explicit grids, linear/zero-oxide
profiles keep their policy. An initial all-storage attempt regressed mosmem;
that attempt is preserved; narrowing restores full202 counts52/44/2/104.
Global discontinuous dense output, especially the first microinterval, is OPEN.

A new authored depletion-ramp fixture now agrees on LU and Faer with stock
ngspice: OP+transient,8root signals,414native transient coordinates,3320mapped
points/backend. The same input on the published old e8b engine has10failed
mapped points (up to1.105uA). RSpice own runner passes the unchanged new fixture.
This is useful before/after physics evidence, NOT an original-deck gain.

The frozen original fifty still1agree/3executed-current disagreements/46refused.
Power gate error drops5.878mA -> .715uA, failed current coordinate-signal pairs
399 ->57, but remains unqualified. All native coordinates/bounds retained.
Three original LU requests fail guards; the old e8b power request also fails LU
refinement, so original LU qualification is unavailable. No fallback/relaxation.

Remaining source/bulk/gate discrepancy is NOT yet a demonstrated missing model
law: the smaller no-overlap depletion fixture agrees with stock ngspice.
At stock legacy t1.650634538ns, saved Cgb=2.000761094pF and VON1.043V agree with
quasistatic expectations, but monitored bulk current differs about.620uA.
Native constant-bias/SAVE diagnostics retained. Attempted bypass=0 does not
change errors (actual bypass option effect unverified). Tighter reference-only
RELTOL/ABSTOL/VNTOL instead yields many larger current differences. Do not
weaken comparisons, emulate an apparent reference artifact, or call a refined
reference a stock-original gain. Inspect accepted Meyer charge/current history
and reference sensitivity before further model changes; consider another
native-admitted common blocker rather than spend unbounded time on legacy
reporting/capacitance stress cards. RSpice own original runner: power passes;
bug440 native RAW unavailable, lead FAILVALUE needs Xyce mode. Not three passes.

Final tests60library+812aggregate pass,7ignored (serial). Twelve focused CPU
pass;8dyadic/polarity cases seed2026113011. Scoped lines configured286/429,
audit126/175,Newton534/1169, branches unavailable. Real StrictDoc162docs726UIDs.
Intel5889 routine16 + independent FP64 + actual analytical corner circuit pass;
the latter9.81s test execution/28.2s including startup/build. Not original-GPU
qualification or speed benefit. Source/runtime hashes and timing scope in JSON.

Two new cap/scope native mutants catch after fresh owned-package invalidation,
baseline12pass. A clean replay of the older audit-voltage mutation first hits
an unrelated library logging-capture failure (59pass/1fail); isolated integration
baseline10passes then the exact voltage mutant catches. Keep all raw attempts;
parallel logging remains OPEN. No frozen4411 or475/209 review reclassification.
The older60-candidate partial run stays15completed/45incomplete. Do not carry
outcomes across changed source/tests with --iterate; private snapshot/tests
were overlaid during later replays. Reconstruct/verify its exact original scope
or qualify a fresh current inventory if broader mutation work is requested.

NEXT INFRASTRUCTURE BLOCKER before another property-soak launch: midnight
property-only fallback at pinned30a5a9a failed before cases, missing path package
native/bsim330-host. Raw canonical active pointer and
E:/Artifacts/Spice-nightly-properties-20261130T080025Z-30a5a9a/work/endurance/
20261130T080046Z-21790698/build.log. Endurance.cs115 snapshots a fixed source
whitelist src/tests/examples/compat/dotnet, omitting native and build-critical
root/configuration files. Qualify a complete build-input snapshot (reuse Git or
Cargo metadata where appropriate, preserve dirty-source and hash semantics),
include native/build inputs, add missing-input/negative contracts and actually
bootstrap a clean snapshot before changing nightly qualification. Preserve old
failed run and immutable completed4411 cohort; do not rerun or patch that pin.
Keep Windows memory management, mutation-only runaway observation and E: bulk.

Current raw E:/Artifacts/Spice-corner-output-20261130T080801Z. No owned test or
mutation workload should remain after this checkpoint. Preserve main, CI,
unknown work and active campaigns. Small verified skip-ci dev pushes authorized.

# Historical checkpoints (current section above takes precedence)
# Current checkpoint: MOS1 Meyer trapezoidal execution — 2026-11-30

Read docs/meyer-trapezoidal.md/.sdoc and evidence/meyer-trapezoidal.json first.
The notes below this section are historical; this current checkpoint overrides
older Meyer refusal or plan-only statements. Source J:/dev/spice-deck-next,
branch fix/deck-blocker-implementation; verify actual HEAD/status/remotes.

MOS1 intrinsic charge now retains explicit/default trapezoidal dispatch and
uses the shared nonlinear step plus independent endpoint KCL. Native BSIM
TRAP remains refused. Energy/global accuracy remain unqualified. Six authored
NMOS/PMOS TPG profiles agree in OP/AC/transient on LU and Faer; 18 analyses,
2688 mapped observable points, 648 native transient coordinates per backend.
These authored fixtures are not original-deck gains. RSpice agrees on six
disclosed PRINT-only projections; unchanged input lacks its AC print table.

Frozen fifty: still 1 agreeing, 49 open. Three original decks now execute
(bug440, lead_nmos1_trap, power_nmos1_trap), but currents disagree; all mapped
node voltages agree. Zero new original agreements. Forty-six preparation
refusals remain. Full 202:52 agree/44 executed unqualified/2 execution failures/
104 preparation refusals. All completed source-provenance gates pass.

NEXT SHARED BLOCKER: source-corner current sidedness/physical dense output.
At native t=1.005123106601308e-9 s bug440 i(VGS)=-.006001381257519922 A.
Our accepted left current at1e-9 is0; right current at1.25e-9 matches native,
but interpolation smears it to-.00012298286374946187 A. Raw witness:
E:/Artifacts/Spice-meyer-trap-20261130T070720Z/first-native-current-mismatch.json.
Draft NUM-DISCONTINUOUS-CURRENT-OUTPUT-001 requires retaining all native
coordinates/complete signals and unchanged bounds. Do not omit corners,
substitute missing values or count execution as agreement. Inspect RSpice
physical output/integration handling, add analytical positive/negative tests,
and qualify a bounded production slice before broadening model admission.

Verification:60 library+805 aggregate passed,7 ignored (before clock witness);
separate native baseline passes60library+6Meyer+4winding. Frontend1293passed,
45skipped. StrictDoc161docs725UIDs. Scoped Rust lines: audit94/175,Newton522/1169,
MOS1 98/141, branch unavailable; five focused tests before clock witness.
Managed Coverlet24095/30095lines,7735/11716branches, broader whole-project scope.
No new standalone fuzz or .NET Stryker claimed. Seed2026113008/16cases.
Fresh read-only review requested unequal gs/gd witness; added, passed, reviewed.

Intel5889: routine16 and independent FP64 passed. Six authored AC+five OP
agree; six transients+one OP hit unchanged30s limit. One identical NMOS
transient separately completes in63.0574555s under120s budget and agrees at
all108native coordinates. Do not relabel seven timeouts or claim GPU benefit.

New bounded audit-function native mutation run selected60, completed15:
14caught/1missed,45incomplete. Clock-only replay still misses that candidate.
Exact diff is p-minus-n -> p-plus-n at audit_configured193:39, NOT clock duration.
Adding existing nonlinear_audit_inductor_admission to the replay catches it
with three causal winding failures, seed2026112909/minimized(1,0,0). This is a
harness-selection gap, not a production fix. Native initial/replay logs are
preserved separately. Remaining45 may resume using cargo-mutants27.1 --iterate
(skip previously caught) with the widened harness after verifying source and
output identity. No mutation worker is intentionally left active. Do not mix
this60-candidate scope with the terminal frozen4411 epoch or change its475/209
review accounting without exact identity evidence.

All raw logs/builds/TEMP/coverage/private mutation snapshots:
E:/Artifacts/Spice-meyer-trap-20261130T070720Z. Preserve E: artifacts and source
on suitable NTFS. Windows manages ordinary memory; monitor runaway mutation
workers only. Preserve main, CI, unknown work and active campaigns. Coherent
verified development-branch pushes use skip-ci; no force pushes or CI dispatch.

# Historical checkpoints (superseded where stated above)
# RHSTOL source decision and next implementation — 2026-11-30

Read docs/nonlin-tran-rhstol-plan.md/.sdoc, evidence/nonlin-tran-rhstol-plan.json
and docs/superpowers/plans/2026-11-30-nonlin-tran-rhstol.md. Research is complete;
next work should implement that vertical slice, not repeat the source scout.
NO OPTION SUPPORT WAS ADDED. Product/runtime remains the bbf1b6e checkpoint.
At pinned Xyce369a7be860d0d55b147d7fe5defd47c992439859, the unmasked NOX normal
predicate uses strict infinity residual and weighted-update checks, despite the
older reference table's two-norm label. The alternate damped path is inclusive;
tiny-residual shortcuts are separate. RSpice29c28a0 source agrees with strict
infinity for its Xyce transient branch. Full sources/hashes and four binary64
predicate witnesses are at E:/Artifacts/Spice-rhstol-contract-20261130T040638Z.
All fifty corpus hashes rechecked;43 contain RHSTOL,33 were prior first barriers.
Neither is a new-agreement count. The cohort stays1/50agreeing,49open, issue68.
Draft NUM-TRANSIENT-RHSTOL-001 and FRONTEND-NONLIN-TRAN-RHSTOL-001 define an
additional raw safety bound, preserving stricter physical floors and initial
bias isolation. Trace linear/nonlinear, BE/TRAP, adaptive coarse/fine/restarts,
request/result/client/preparation and evidence consumers before enabling cards.
No product tests/mutations/coverage/timings were rerun for this documentation
checkpoint. Real StrictDoc159docs719UIDs passed. Intel5889 remains qualified
only for the bounded profiles below; frozen mutation index475/209 unchanged.

# Intel exact-zero checkpoint — 2026-11-30

Read docs/intel-homogeneous-zero.md/.sdoc and evidence/intel-homogeneous-zero.json.
The four body-triode Meyer AC refusals are corrected within the tested profile:
propagate exact homogeneous zero implications before unchanged residual gates.
No coefficients, device laws, two GPU formulations, correction counts or CPU
fallback policy changed. Final DLL SHA588915530d404b004039ccc6c3c33322c1897584c9b1d89fc97d63fcbb0f88a4
is under E:/Artifacts/Spice-intel-row-diagnostic-20261130T030306Z/provider-final.
Rebuild/select the external DLL; Rust rebuild alone cannot update it. Old ad5
module remains an intact negative control for the four strong-inversion cases.
Sixteen routine tests, eight full ngspice AC profiles on three backends, prior
accumulation AC/transient regression, and the separate Intel FP64 probe pass.
C++ helper: 4 deterministic +256 permuted cases, seed2026113002. Rust coverage
72/87 Intel adapter lines;117/141 MOS1 lines. Native/branch coverage unmeasured.
Frozen review index unchanged475/209; no new original deck or mutant gain.
Original fifty-blocked cohort still1/50,49open; RHSTOL33 is the next shared barrier.
Use work/intel-provider-current.json and actual source/provenance; do not select
old or rejected experiment modules. Repeated shutdown/reinitialization remains
unqualified; final tests use one process-scoped context. Cargo owned artifacts
were cleaned after coverage; saved unmutated binaries remain under the raw root.

# Periodic source timing checkpoint — 2026-11-29

Read docs/periodic-source-contracts.md/.sdoc and evidence/periodic-source-contracts.json.
Sixteen exact frozen waveform periodic-corner identities were mapped to current
source (body equal, line offset23, exact columns/replacements/changed lines).
Standalone replay16=15caught+1nativeMissed, no timeout/unviable/supplementary.
The remaining min <to<= is reviewed scoped-equivalent under admitted configured
nonnegative committed time: finite candidate>after is positive, so equality
reassignment retains identical binary64 value. It is NOT a kill or universal
arbitrary-caller proof. The <to== min edit is NOT equivalent: a one-ULP reordered
next-cycle base escapes dyadic tests but fails the new public API roundoff test.
C# bounded witness seed2026112912 case10, managed Add-Type .NET10.0.14; no helper
coverage/NativeAOT/formal claim. Production waveform SHA441c2f34f2454601f13ed63fe0ab5e09ec3c8d27c811d0dfc4d0c232241ad898 unchanged.
Four new public fixed-step BE tests pass; Proptest64 seed2026112911. Full63library
+784aggregate pass/7ignored, plus4focused. Baseline binaries copied/hashed before
coverage. Focused waveform69/290lines23.79%, Rust branches/main/vendor and C#
helper unmeasured. Authored positive-edge PULSE agrees at87native times with
LU/Faer/Intel:174comparisons each,18engine samples, no exclusions/extrapolation,
unchanged bounds. Intel15routine+six UHD630FP64 cases pass; no arbitrary GPU or
speedup claim. Initial native comparison helper precedence error is excluded.
Raw E:/Artifacts/Spice-periodic-source-contracts-20261129T185640Z. StrictDoc153docs
710UIDs. Frozen pin/config/inventory/helper/all293inputs revalidated unchanged.
Disposition index gaps now239 (waveform27); raw684MissedMutant stays unchanged.
Do not repeat these16reviews or treat equivalence as a kill. Query live remaining
Newton/MOS/waveform/AC/netlist groups. This is test qualification, not a source
physics fix or new original-deck gain. Older fifty-blocker task stays2/50;
c8b9bcc additional50numerical qualifications remain a separate evidence scope.

---
# Mutual-flux audit fix — 2026-11-29

Read docs/nonlinear-mutual-audit.md/.sdoc and evidence/nonlinear-mutual-audit.json.
The mixed coupled-winding/diode concern is confirmed and corrected: five compiled
pre-fix tests fail, including false rejection of a correct state and false pass
of balanced-KCL self-only voltages. Shared winding_flux_change now includes all
incident signed mutual terms in both trapezoidal audit paths. Energy remains
NotChecked for nonlinear profiles; product/reference bounds are unchanged.
63 library +780 aggregate pass (7ignored), plus5existing mutual and5focused.
Proptest64 seed2026112910; broad environment2026112926. Twelve new-helper native
mutations caught, zero miss/timeout/unviable/supplementary; these are NOT further
frozen-original catches. Scoped audit coverage133/175 lines76%, branches unknown.
Before/after paired CLI requests fail/pass on LU/Faer. All6signals at33native
coordinates agree in an authored equivalent-Shockley fixture (not a new original
corpus gain). Baseline executable copies/hashes retained before coverage clean.
Intel15routine +six UHD630FP64 cases pass; whole nonlinear GPU fixture untested.
Raw E:/Artifacts/Spice-mutual-flux-fix-20261129T175317Z. Native comparison helper's
filename/reserved-variable mistakes and invalid report are explicitly excluded.
Frozen pin/config/inventory/helper/293inputs unchanged; disposition gaps255 and
raw684MissedMutant unchanged. Continue remaining raw survivor groups from the
live ledger; do not repeat this physical-audit concern or count new helper tests
as original kills. Separate additional50 qualification is in c8b9bcc; old blocker
implementation remains2/50 with48open. No new original-deck gain from this fix.

---
# Additional fifty-input qualification — 2026-11-29

Read docs/additional-fifty-20261129.md and evidence/additional-fifty-20261129.json.
Fifty additional valid original byte identities qualify on LU/Faer:54 OP/DC/AC
analyses,206 mapped signals,6338 signal-coordinate comparisons per backend.
This is coverage of existing behavior, not fifty repaired blockers or model
families. Earlier implementation cohort remains2/50 with48open in issue65.
Two intentional invalid-output fixtures were excluded and replaced, retaining
all original reports. RSpice48pass,1four-mismatch DC case,1unavailable reference;
four missing-dependency mirror retries pass. Five originals agree on Intel GPU;
UHD630 FP64 probe passes. No new transient/model/production code or coverage,
mutation/property/fuzz run claimed. StrictDoc151documents708UIDs. Six timing
cases retained: twelve-point BSRC DC pipeline353.42ms versus ngspice40.92ms;
one native child per point is an important batching follow-up. RSpice timings
include its fresh native comparison and are not a solver-speed ranking.
Raw E:/Artifacts/Spice-next50-20261129T170449Z. The larger330-case scout was
stopped deliberately; do not treat its running partial report as completed.
Preserve pending nonlinear_mutual_audit tests and the frozen4411epoch. Continue
shared behavioral/model blockers from issue65 without recounting these new
coverage identities as implementation gains. Main and unrelated work preserved.

---
# Fifty-deck execution work — 2026-11-29

Current user priority: get fifty additional original circuits running and agreeing.
Read docs/fifty-decks-20261129.md, both new transient .sdoc documents and
evidence/fifty-decks-20261129.json. This request is in progress: two new strict
agreements (res_array OP/TRAN/AC and atan_tan TRAN), both LU/Faer. Full202 Faer:
52agree,43executed-unqualified,2execution failures,105preparation refusals;
all previous50 agreements preserved. No altered input/native controls or bounds.
Continue shared circuit/model blockers; do not recount existing agreements.

Memoryless midpoint output control and a representable-endpoint retry guard are
implemented; VNTOL is dimensional and whole-card validated. EXP/LN and natural
LOG execute but remain default-reference disagreements despite exact constitutive
checks on engine samples. SQRT now executes on LU/Faer with dependency-ordered graph seeding and explicit zero-boundary slope, but remains a default-reference disagreement. Read evidence/behavioral-source-graph-20261129.json. FD provider availability/setup remains open;
incomplete SOI diagnostics are not passes. See raw E:/Artifacts/
Spice-fifty-decks-20261129T124453Z and ignored work/fifty-deck-current.json.
All bulk outputs stay on E:. Preserve main. The separate nonlinear-audit displacement checkpoint is documented in docs/nonlinear-audit-displacement.md and evidence/nonlinear-audit-displacement.json: seventeen mapped raw identities caught, independently reviewed with current-source baseline verification. It adds no new deck agreement; keep its counts separate. Frozen4411 outcomes remain unchanged.

Background survivor checkpoint: docs/nonlinear-audit-inductor-admission.md and evidence/nonlinear-audit-inductor-admission.json record21 further mapped catches, no production physics change and255 raw identities outside the disposition index. Configured-audit indexed gaps are zero, not universal audit closure. Next execute the unverified mixed mutual-inductance/nonlinear-audit witness under MODEL-MUTUAL-001 before declaring that profile supported. Keep these test counts separate from the fifty-deck goal.

---
# Configured interval checkpoint — 2026-11-29

Read docs/configured-interval-contracts.md/.sdoc and evidence/configured-interval-contracts.json.
Exact originals69/70/72 ORtoAND are caught;71 is nativeMissed and reviewed
scoped-equivalent under retained sibling guards and standard binary64 semantics.
Do not recount this as four kills. Four-candidate standalone replay3caught1miss,
zero timeout/unviable/supplementary. Time-domain tests avoid masking waveform/
storage validators; Proptest64 seed2026112907. C# helper checks2645corner/stop
combinations and54conditional Boolean assignments, plus a removed-negative-guard
counterexample. Managed, not NativeAOT/formal IEEE proof; helper coverage unmeasured.
Final59library+765integration passed/7ignored; focused3passed; audit_configured
73/170lines (not cumulative), branches unavailable; Intel15+UHD630FP64 passed;
StrictDoc146documents696UIDs. Baseline/witness executable hashes retained.
293raw missed identities remain outside processed_names,38configured. Next
inspect nonlinear audit168/184/185/187 and remaining charge/current contracts.
Logging failure remains unresolved:96adaptive-scope and16full-library fresh
processes did not reproduce it in dev profile; original failure was mutants
profile. No fix or absence proof. Initial bad fixture-title and C# compile
attempts are retained/excluded. Source functions match frozen prefix/diffs;
frozen config/inventory/helper and293input hashes were revalidated unchanged.
No physics/tolerance/newdeck/ngspice/Linux/performance or whole-fixtureGPU claim.
Raw E:/Artifacts/Spice-configured-interval-20261129T113400Z. Separate fifty-deck
task remains2/50. Preserve main, frozen epoch, unknown work and separated caches.

---
# Configured source-budget checkpoint — 2026-11-29

Read docs/configured-source-budget.md and evidence/configured-source-budget.json.
The two exact effective14:29 >to==/>= raw survivors are now caught: standalone
file-filtered native replay2/2, no supplementary candidates or unrelated library
logging failure. Direct public-audit positives0/1/127/128 and negatives129/130/256
keep two MNA unknowns; repairing only excess descriptors preserves the circuit.
Actual128-source constant transient passes DenseLu and FaerSparseLu. Proptest64
count pairs seed2026112906; final59library+762integration passed/7ignored; focused
3passed; audit_configured89/170lines, branches unavailable; Intel15+UHD630FP64
passed; StrictDoc145documents694UIDs. Baseline executables bound before clean.
297rawmissed identities remain outside processed_names,42configured. Next inspect
configured_step interval guards69–72 and remaining nonlinear audit contracts.
The unrelated logging-capture zero-event failure remains open; no fix claimed.
No physics, source-limit, tolerance, original-deck, ngspice, Linux or performance
change. Frozen4411 outcomes unchanged. All raw evidence E:/Artifacts/
Spice-configured-source-budget-20261129T102458Z. Preserve main, frozen inputs,
separate caches and prior replay scopes. Separate fifty-deck task remains2/50.

---
# Configured-audit metric checkpoint — 2026-11-29

Read docs/configured-audit-metrics.md and evidence/configured-audit-metrics.json.
Six original configured-audit survivors now have causal current-source catches:
four tolerance operators at138:67/78, energy sign145:16 and scale146:15.
Initial native8caught included2supplementary old catches and1unrelated logging
capture failure; five new assertions caught originals in that broad run. The
scale candidate was then isolated with --file and standalone3test target,
baseline3pass and1/1caught by the energy-bound assertion. Preserve both scopes.
Final59library+759integration passed/7ignored; focused3pass with64Proptest cases
seed2026112905; configured audit85/170lines, branches unmeasured; Intel15+
UHD630FP64 pass; StrictDoc144documents693UIDs. Baseline executables freshly
rebound after a required clean had removed the first baseline set. No physics,
product tolerances, new decks, ngspice, Linux or performance claims.
Remaining raw missed identities outside processed_names:299. Frozen4411 scores
stay3660caught684missed12timeout55Unviable. Logging capture test
adaptive::survivor_contracts::rejection_event_records_only_errors_strictly_above_one
once captured zero events; cause remains open, not an audit-mutant catch.
Next: exact source-budget128 witnesses for effective14:29 >to==/>= and remaining
configured audit contracts. Separate fifty-deck task stays2/50. All raw evidence:
E:/Artifacts/Spice-configured-audit-metrics-20261129T092624Z. Preserve main and
frozen epoch; isolated mutable mutation/normal caches require owned clean.

---
# Fifty-deck continuation checkpoint — 2026-11-29

Read docs/storage-temperature-pairs.md and evidence/storage-temperature-pairs.json.
Target remains2/50 new agreeing originals,48open. TC=a,b capacitor/inductor
extraction implemented; original tempind_instance2 executes and passes2155
analytical checks over431samples, but stock ngspice rejects TC and no new
agreement is counted. Fresh complete202-input replay:50agree44unqualified,
3execution failures105prep refusals;0prior agreement regressions. Frontend1210
pass45skip;syntax563pass1skip;FsCheck64replay3951,20261129;StrictDoc143documents;
PrimitiveExtraction78/78lines and94.82%branches;Intel15+UHD630FP64passed.
No new Stryker, standalonefuzz, Linux or Rustcoverage claim. All raw outputs E:
Spice-tc-pairs-20261129, including excluded failed helper/bootstrap attempts.
Next high-value work is BJT OFF startup semantics and ordinary nonlinear model
behavior; never accept OFF by ignoring it. Preserve main and terminal4411epoch.

---
# Current mutation qualification — 2026-11-29 UTC

Four original Newton raw survivors are caught by targeted current-source
replays; see docs/newton-dynamic-boundaries.md and bounded evidence. New tests
cover nonzero full-alpha damping reports, stationary zero work, exact3/16
history admission and isolated zero/positive/MOS charge profiles. A mixed
fixture masked an inverted any predicate; isolated profiles now catch it.
No production physics/tolerance change. Final59library+756integration pass,
7ignored; focused5pass; Proptest64cases seed2026112904; newton419/1111lines,
Rust branches unavailable; Intel15routine+UHD630FP64 pass. Raw frozen4411counts
unchanged. First replay5caught1miss and final3caught retained separately; two
supplementary fields are old catches, not gains. Fresh executable hashes retained.
305rawmissed identities remain outside processed_names; all55Unviable and12
Timeout review markers remain recorded. Distinct damping >to< equivalences
are historical dispositions, not these catches. Fifty-deck task remains2/50.
Raw E:/Artifacts/Spice-newton-dynamic-contracts-20261129T072238Z. Preserve main,
frozen input/source/report hashes and independent mutable/qualification caches.

---
# Current fifty-deck checkpoint — 2026-11-29

Continue the fifty-original task inline: 2/50 newly agreeing, 48 open.
Reconciled202-input replay:50agree43executed-not-qualified3execution-failed106prep-refused;0prior-agreement regressions. Retain120s exhausted first chunk and29-identity completed continuation; no new gain. Read
legacy-bjt-junction-results.md and evidence/legacy-bjt-junction-review.json.
RTL inverter now executes DC and transient on Faer, but both disagree (up to
3.53mV DC, 0.337V transient); LU fails both operations. Schmitt still refuses
Q1 OFF. RSpice upstream fails RTL DC with3 mismatches, passes Schmitt transient;
its observer/comparator scope differs. Do not count either as agreeing.
PE/ME/PC/MC aliases and literal obsolete LVLCOD omissions are implemented;
physical companions and alias collisions remain atomic refusals. No model
physics change or tolerance relaxation was made. Native authored LU/Faer
NPN/PNP DC/AC/transient checks pass; those refined fixtures are not originals.
Frontend1200pass45skip; syntax563pass1skip; focused46pass0skip; FsCheck64 replay
3841,20261129; StrictDoc141/688. Eight alias-span Stryker mutants killed; broader
pre-filter3192compile-error3633ignored retained, not a full-library score.
Intel15routine+UHD630FP64 pass; affected whole decks/GPU remain unqualified.
All raw artifacts E:/Artifacts/Spice-fifty-next-20261129T043637Z. Preserve the
frozen terminal4411 epoch, canonical main and unrelated timeout evidence.

---
# Current mutation handoff — 2026-11-29

The frozen 4,411-candidate epoch is terminal and must not be resumed or replaced.
Raw totals remain 3,660 caught / 684 missed / 12 timeout / 55 native Unviable.
The Unviable label is not synonymous with compiler-invalid: all 55 native logs
were reviewed, yielding 51 generated-code compiler failures and four historical
Windows executable-removal access-denied failures. All four infrastructure
cases were caught in isolated current-source replays; two supplementary field
rechecks were already caught and are not new gains. Raw frozen totals stay fixed.
Read docs/unviable-mutation-review.md and its bounded evidence. No locking owner
was established, and no product Default implementation or filter was added.

Continue current-source survivor and timeout triage from the ignored bookmark;
all55native-Unviable and all12native-Timeout review markers are now filled.
309rawsurvivors remain outside processed_names after two source-invariant damping-flag equivalence dispositions; see docs/newton-damping-equivalence.md. Timeout causes:11CSC cursor
progress edits and1self-root loop; no native kills or production fix claimed.
Read docs/timeout-mutation-review.md; aggregate termination remains open. Some
have preliminary notes. Preserve exact source/diff mappings, canonical main,
frozen inputs and unknown work. Verified changes belong only on
fix/deck-blocker-implementation with skip-ci. Raw artifacts stay on E:.
The separate fifty-deck task remains at two new gains, not fifty completed.
Git history and actual files are authoritative; the older notes below are history.

---
# Active epoch: public response admission and measurement lookup

Read docs/lookup-response-results.md and StrictDoc/evidence pair.
Base30b9916; source linalg/measurement/expression byte-identical to frozen.
Final native9=5caught+4rawmiss:3reviewed numerical equivalents and1OPENdiagnostic
variant measurement17:33 (out-of-range reason versus final no-bracket reason).
Do not force exact diagnostic text or close that variant as full equivalence.
Equivalents: Abs signum multiply/divide with finite children; two interpolation
<=variants where the prior exact-knot loop has already consumed equality.
Initial6test native9=4caught5miss; actual91diff was Abs, not inverse trig.
Added Abs64/65witness and replayed all9 against final7test snapshot.
59unit+733integration passed/7ignored; Intel15+UHD630probe; StrictDoc129/674.
Scoped linalg53/173,measurement27/28,expression33/111lines; branches/main/vendor
unmeasured. Property64circle-geometry cases seed2026111933; environment2026111934.
ActualDenseLu scalar complex identity is positive control; malformed responses
are explicitly scripted invalid data, not solver qualification. One new E0277
DiodeModelDefault case reviewed. No newdecks/ngspice/Linux/Stryker/fuzz claim.
Raw E:/Artifacts/Spice-lookup-contracts-20261119T230805Z. Preserve frozen4411
scores/config/helper/source, main/unknownwork and separated caches. Continue
remaining backend/refinement/configured/native-step and newly arrived model cases.

# Prior checkpoint: homogeneous polishing and refinement boundaries

Read docs/polish-boundary-results.md and StrictDoc/evidence pair.
Base73cc342; four appended unit tests, backend/backend_faer production prefixes
unchanged from frozen. Native6=5caught+1rawmiss reviewed tie-selection equivalent.
203:96 max ties cannot pass epsilon dominance whichever tied target is chosen;
retain rawmiss, not generic/future equivalence. Complexrow x0+r(1+j)x1=0,
x1=2-j =>x0=-r(3+j),64dyadic cases seed2026111931 plus all-row verification.
Malformed real correction lengths stop after1callback versus valid stagnant3;
dense backward-error overflow retains+Inf rather thanfalsezero.
59unit+726integration passed/7ignored; Intel15+UHD630probe; StrictDoc128/670.
Focused unit coverage backend26/428,Faer104/526 INCLUDE unit lines, unlike
integration-only metrics. Branch/main/vendor/unexecuted paths unmeasured.
No newdecks/ngspice/factorization/Linux/Stryker/standalonefuzz/performance claim.
Raw E:/Artifacts/Spice-polish-contracts-20261119T220725Z. Preserve frozen4411,
main/unknownwork and cache separation. Continue remaining refinement acceptance,
configured/native-step and fresh linalg/measurement/expression survivors.

# Prior checkpoint: RMS stability and experiment integrity

Read docs/experiment-boundary-results.md, rms-stability-design.md and the
StrictDoc/evidence pair. Base3523ca4. Real RMS defect reproduced on unchanged
frozen-equivalent experiment.rs:5focused passed2failed (largeconstant unavailable,
tinyconstant falsezero). Fixed RMS uses normalized midpoint/hypot norms;
constant levels exact after ordering validation; units/schema/solver unchanged.
Current native18=9mappedoriginal kills+7supplemental kills+2reviewed endpoint
equivalents. Separate pre-fix archive stage2/2caught those endpoint mutations,
baseline1passed/6filtered. Do not merge these scopes or call supplemental kills
new frozen survivors. Original RMS denominator131:21 maps to current127:69.
55unit+726integration passed/7ignored; Intel15+UHD630probe; StrictDoc127/667.
Scoped experiment132/145lines, branches/main/vendor unmeasured. Proptest64cases
seed2026111929; environment2026111930. Five more E0277Default mutations reviewed.
Private RMS assumes caller points partition duration; no global/correct-rounding,
extreme-time-axis/interpolation/Linux/newdeck/ngspice/throughput qualification.
Raw E:/Artifacts/Spice-experiment-contracts-20261119T211131Z.
Preserve frozen4411 identities/scores, main/unknown work and replay cache isolation.
Continue backend/configured/native-step and newly arrived survivors with exact
current diff maps. Keep numerical equivalence, caught, invalid and pending apart.

# Prior checkpoint: bounded expression admission and evaluation

Read docs/expression-boundary-results.md and its StrictDoc/evidence pair.
Base e52cf09; production expression.rs remains byte-identical to frozen source.
Five public tests catch13/13 original survivors in structural depth/node budgets,
nested finite-constant validation, direct-evaluation recursion progress and the
quotient derivative. Native baseline freshly rebuilt after owned-package clean.
Depth64 positive controls precede deeper negatives; exp(log(1)) avoids masking
missing increments with numerical overflow. Exact1024/1025node shallow trees.
Analytic fractional slope1/(3x+2)^2,64generated dyadic cases seed2026111927.
55unit+719integration passed/7ignored; Intel15+UHD630probe; StrictDoc126/663.
Scoped expression58/111lines, branches/main/vendor/otherfamilies unmeasured.
No new original decks/ngspice/Linux/Stryker/standalone fuzz or global derivative proof.
Raw E:/Artifacts/Spice-expression-contracts-20261119T200826Z.
Preserve frozen4411 identities/scores, main/unknown work and cache separation.
Next experiment.rs admission/window contracts and remaining backend/configured/
native-step survivors; inspect actual new diffs. Raw next-group-hypotheses from
the configured-execution checkpoint are unverified: strict-window endpoint
mutants are not automatically equivalent, since duplicate zero-duration RMS
terms can combine0*Inf for large finite endpoint values. Validate independently.

# Prior checkpoint: independent DC validation qualification

Read docs/dc-validation-results.md and StrictDoc/evidence pair.
Base ef00870; production dc.rs remains byte-identical to frozen source.
Five new public contracts catch five original DC survivors (49/67/76/77/92),
native5/5 caught with fresh owned baseline after replay-package clean.
Independent malformed RHS tripwire, response shape, cancelling finite sum with
overflowing absolute scale, scalar row-scaling reference and inclusive1e-10
boundary/next_up witness. Proptest64cases seed2026111925; environment2026111926.
55unit+714integration passed/7ignored; Intel15+UHD630probe; StrictDoc125/660.
Scoped dc45/101lines, branches/main/vendor unmeasured. No provider conditioning,
new original-deck/ngspice/Linux/Stryker/standalone fuzz qualification claimed.
Raw E:/Artifacts/Spice-dc-validation-20261119T190322Z.
Preserve frozen4411 source/config/helper/outcomes/cache and canonical main.
Continue backend/configured/experiment/expression survivors using actual diffs.
The live frozen campaign is historical test evidence; current retests stay separate.

# Prior checkpoint: configured execution and startup qualification

Read docs/configured-execution-results.md and its StrictDoc/evidence pair.
Base2a497a7; production configured.rs and compile.rs remain byte-identical to
frozen source. Final native4/4caught: report seed work, nonlinear TR restart,
behavioral dependency ordering and differential control. Five public tests,
64dyadic Proptest cases seed2026111923 and six behavioral common-mode/orientation
cases. Independent Shockley/RC endpoint balance1e-10A, actual LU-call accounting.
55unit+709integration passed/7ignored; Intel15+UHD630probe; StrictDoc124/657.
Scoped configured275/397 and compile186/341lines; branches unavailable.
Initial diagnostic10=4caught/6missed includes two unrelated netlist fields;
preserve its earlier test snapshot separately from final4 source replay.
Reviewed equivalents: compile337 literal±1 sign multiplication/division;
configured566 addition/subtraction of grounded zero, physical not signed-bit
equivalence. configured350 mutates skipped safety count, NOT fixed_index;
both variants remain open, no unreachable proof. Seven compile-invalid logs
reviewed separately; never add Default implementations just to qualify mutants.
Raw E:/Artifacts/Spice-configured-execution-20261119T180048Z.
Continue other backend/configured/DC/experiment survivors as the live campaign
arrives. Preserve frozen4411, main, unknown work, source/cache and score separation.

# Prior checkpoint: accepted-grid boundary qualification

Read docs/configured-grid-boundary-results.md and StrictDoc/evidence pair.
Basead9e34f; productionconfigured.rs byte-identical to frozen, no math/tolerance
change. Four public tests catch6/6 original configured99/100/101/104/220 guards.
Two-pointminimum, authoredintervalbudget, stop-scaled roundoffedge+nextULP,
64exactdyadic Proptestcases seed2026111921. ActualLU20resistor zero solution:
2Mscalarpreflight admitted thenCallbackCancelled,2M+20 rejected beforeobserver.
This does not prove fullretention/trajectory; existing fixed-grid test remains.
55unit+704integrationpass/7ignored; Intel15+UHD630probe; StrictDoc123docs654UIDs;
scopedconfigured103/397lines,test/vendor excluded,branchesunavailable.
Initialdraftcompile Debug-bound error corrected in test, not production; final
freshowned replay baseline verified. Raw E:/Artifacts/Spice-accepted-grid-20261119T170729Z.
Preservefrozen4411source/config/helper/outcomes/caches, main/unknownwork/CI.
Continue remaining backend/compile/configured and independentnative-step evidence;
no numerical-policy changes merely to kill a mutant; inspect exactnewdiffs.

# Prior checkpoint: native-model wrapper and SOI-domain qualification

Read docs/native-model-qualification-results.md and its StrictDoc/evidence pair.
Base7132b5d with test-only dirty overlay, production functions/assets unchanged.
Native38=35bulk+3accessor:37caught/1missed, noinvalid/timeout, actualtrusted host
c100148... + OSDImodule11d9e3... reused. Pure adapter verifiesports/kind,
onlyw/tox sentinels, no SOIphysics. Separate SOI domain5/5caught with FDhostunset,
InvalidInput versus admitted-domain Ok/Unsupported;64propertycases seed2026111919.
Distinct43=42caught+1open. Originalstep132:25 *->/ survives; aftercfgtest insertion
unchangedstep expression at171. Need independent tangent/qualified-bias evidence;
do not change correct physics/tolerances or assert arbitraryalgorithm justtokill.
Final55unit+700integrationpass/7ignored; native4 + domain2; Intel15+UHD630probe;
StrictDoc122docs651UIDs. Nativewrapper89/109lines excludes tests/native/vendor;
domain35/133includes cfgtest, incomparable scopes; branch coverageunavailable.
Raw E:/Artifacts/Spice-bsim-provider-replay-20261119T150437Z; soi-domain stage.
Preserve rawfrozen4411outcomes/config/helper, source/main/unknownwork and caches.
No fullBSIM/SOIphysics/GPU/Linuxqualification or new originaldeck count.
Nextremaining linear-backend, compile/configured survivors and independentstep
assessment: inspect current bookmark/diffs, not stale function-name dispositions.

# Previous checkpoint: direct Rust circuit admission

Read docs/circuit-rust-admission-results.md and StrictDoc/evidence pair.
Base311742a, productioncircuit.rs unchanged/frozenSHA455182e52eb7be9d1dbd6c69bdadc2128fb4b8fcb53a27c787eb29232e8a5925.
Sixnew public-boundary tests catch21originalcircuit survivors, with64Proptest
positive-scale cases seed2026111915. One1.->1.0explicitf64literal reviewed
equivalent, not caught; three private native_mos accessor cases remain open.
Modelports are validation-only: no native provider/BSIM/SOI physics closure.
52unit+699integrationpass/7ignored; Intel15+UHD630probe; StrictDoc121docs647UIDs.
Scoped circuit80/194lines, branch coverage unavailable; test/vendor excluded.
Initialfocused compile failed diagnostic formatting; corrected source SHA
289df31d45eb2a8781426edd9ebaaa87c812fb6937588e63b4b1bb9819875f1b
matched actual native snapshot; fresh native baseline rebuilt owned library.
Fourcompile.rsDefaultE0277 + unarynegation-removalE0308 reviewed invalid, notkills.
Raw E:/Artifacts/Spice-circuit-admission-20261119T140601Z. Keepfrozen4411snapshot,
main/unknownwork, native outcome ledger, helper/config and caches separate.
Next: BSIM40/nativeaccessor3 provider lane and remaining linear/backend/compile
survivors. Consult bookmark/current raw outcomes; no old21-survivor recounting.

# Previous checkpoint: Intel-enabled profile qualification

Read docs/intel-mutation-profile-results.md and its StrictDoc/evidence pair.
Separate Intel83 lane at clean d786a58 enabled intel-opencl and actual provider:
73caught,8missed,2E0277invalid,0timeouts, about55minutes. Original frozen campaign
remains unchanged. Test hardening addresses relative/inclusive residual gates,
stable backend identity, scalar complex embedding and independent malformed RHS
or matrix dimensions/components. Production functions/tolerances unchanged.
Raw83 E:/Artifacts/Spice-intel-feature-replay-20261119T115640Z; focused evidence
E:/Artifacts/Spice-intel-survivors-20261119T130253Z. All8follow-up mutants caught;
distinct Intel83 dispositions81caught/2invalid. Normal52unit+693integration pass,
7ignored; enabled baseline56unit+1Intelcontract; finalIntel15+UHD630probe pass.
StrictDoc120docs644UIDs; safe-gate coverage54/116includes tests, branches unavailable.
Consult final evidence ledger for names/hashes/scopes. Never add
the two enabled attempts together as distinct frozen candidates. Default-only
coverage of disabled Intel code is not qualified; future runs need explicit
optional-provider lanes. Native BSIM and remaining core survivors still need work.

# Prior checkpoint: sparse complex correction arithmetic and optional profiles

Read docs/faer-refinement-arithmetic-results.md and its StrictDoc/evidence pair.
Base cd114d4; one exact coupled-complex unit test added, production unchanged.
Five original Faer163/170 arithmetic counterparts now caught by native replay;
owned package cleaned first, fresh owned rustc baseline observed. Full52unit,
693integration pass/7ignored; Intel15 + UHD630 probe pass. StrictDoc119docs641UIDs.
Coverage201/483 backend_faer lines includes unit tests, branch coverage unavailable;
9 instrumented complex-refinement tests include existing64-case seed2026111308.
First coverage attempt failed private-validator access; retained, not test failure.
83 original Intel survivors at review shared disabled intel-opencl profile:
not caught/equivalent, need separate enabled mutation lane. Three Faer invalids
are E0308/E0277, not product bugs. Current targeted outcomes never rewrite frozen
4411 results. Continue remaining real/complex refinement/boundary survivors,
Intel feature lane and native BSIM lane; preserve original names and raw logs.
Raw E:/Artifacts/Spice-faer-refinement-20261119T105614Z. Main/frozen/CI unchanged.

# Previous checkpoint: complex LU component boundaries and backend triage

Read docs/complex-lu-finiteness-results.md, docs/complex-lu-finiteness.sdoc and
evidence/complex-lu-finiteness-results.json. Base29ea45d; backend source unchanged
and byte-identical to frozen backend SHA b0116629427c879e6f9c9cf7210f370858833a6addbb507ab00e997958c6e6b1.
Two new121/136complex-guard counterparts caught; RHS components independently
InvalidInput, one-component outputoverflow NumericalFailure. Executed guard
mutant returnsOk([Inf+2j]) for A=.5,b(MAX,1). Three focusedtests/96propertycases
seed2026111910,51unit693integrationpass/7ignored. Ownedclean before replay and
freshownedrustc baseline verified. Intel15+UHD630probe pass, StrictDoc118docs640IDs;
scoped backend36/313lines; branch/test/vendor/main unmeasured, no freshngspice.
Nine newbackendUnviable logs reviewedE0277: missingDefault Matrix/Capabilities
and unsupported nalgebra division. KeepinvalidnotCaught; no filters/traitsadded.
root227 !=→== createsroot-selfloop; nativeTimeout120.049s retainednotCaught.
Campaignadvanced; noold epochtestexe foundin reviewedCIMinventory. Notprodhang
orformalterminationproof. Raw E:/Artifacts/Spice-complex-lu-20261119T090354Z.
Pending: real-LU195 correction acceptance (>==/>=/||&&), polish266 exactEPS
boundary, polish271 diagnostic logging (assignmentoutsidecondition), DenseQr328
acceptancecomparisons and newerarrivals. Do not calltheseequivalentwithout
boundary/diagnostic evidence. API128 precedence and Windowsexe-removalcauseopen.
Keepfrozen4411 source/config/helper/cacheisolated, main/unknownwork/otherjobs/CI
preserved. Current targetedkills do not rewrite frozenrawscore.

# Prior checkpoint: independent gate-overdrive audit admission

Read docs/audit-mos-gate-results.md and evidence/audit-mos-gate-results.json.
Baseb761893; production unchanged. Frozen716||&& mapscurrent726, caught using
finite normalizedthreshold+.7, span/bodyzero, gate-overdrive +/-Inf. Negative
overflow mutant yieldspassingcutoff; positive-case laterfailure is source review,
not necessarilyexecuted after mutant's firstpanic. PublicDC/stationaryBE tested.
Ownedcargo clean removed23files105.4MiB before replay; freshownedrustc baseline
passed6linkedtests. Final3/3caught incl1newcounterpart and2negatedguards, noinvalid
or timeout. Raw E:/Artifacts/Spice-mos-gate-audit-20261119T080057Z binds testsource,
old/currentdiffs, clean/buildlogs, ordinary regression/coverage and disposition.
51unit690integrationpass/7ignored; retained96Proptestcases seed2026111908, full
environmentseed2026111909. Intel15+UHD630probe pass. StrictDoc117docs638UIDs.
Scoped audit293/586lines; branch/test/vendor/native/main unmeasured. Nofresh
ngspice, standalonefuzz/Stryker, originaldeck/solver/model/speedup/formal claim.
Keepfrozen4411 source/config/helper unchanged and cachesisolated; cleanowned
package beforeEVERYseparatetargetedreplay. API128 precedence and separateWindows
exe-removal cause remain open. Preservemain/unknownwork/otherjobs/CIpolicy.

# Prior checkpoint: MOS audit polarity and independent differential checks

Read docs/audit-mos-polarity-results.md, docs/audit-mos-polarity.sdoc and
evidence/audit-mos-polarity-results.json. Basedccb863; production source unchanged.
Finalclean replay5cases:4caught/1rawMissed. Frozen693/701 map703/711 caught by
analytic PMOS/reversal and independent span/body-overflow tests; two additional
negated guards caught. Frozen708 maps718 >= reviewed public-report equivalent
at body+/-0, excluding private bitwise/derivatives/future logging/neighborops.
Five tests/96Proptestcases seed2026111908;51unit689integrationpass/7ignored.
Fresh12ngspice DC analytic fixtures17digits max5.100000215e-13A<2e-11A; not new
original decks or dynamic qualification. Intel15+SpMVpass. StrictDoc117docs637IDs;
scoped audit290/586lines, branch/test/vendor/native-model/main unmeasured.
Replay follow-up baseline failed with stale mutant-linked library evidence;
zero candidates, retained unavailable. Ownedcargo clean removed51files133.1MiB,
then final baseline rebuilt library and passed5linked tests. Before EACH separate
replay, clean owned package in that replay target; AGENTS/native guide updated.
Initial4caught stage and failedfollowup preserved; final9attempts5distinctnames,
not9distinctkills. Raw E:/Artifacts/Spice-mos-audit-20261119T072340Z binds final
test source, old/current diffhashes, rebuildlogs/oracle/coverage and dispositions.
Live epoch is separate/cache-isolated; frozen source/config/helper immutable.
API128 error precedence and separate Windows exe-removal sharing cause remain
open. Keep main/unknownwork/otherjobs/CI unchanged; raw frozen counts stay raw.

# Prior checkpoint: resumed campaign and refinement evidence contracts

Read docs/audit-refinement-results.md, docs/audit-refinement-contracts.sdoc and
evidence/audit-refinement-results.json. Baseba03ed2, no production source changes.
Nine current mutants caught including6new frozen counterparts: missing failure
metrics, normalized severity, stable first-on-tie and independent refinement
admission. Six tests/128Proptestcases seed2026111907;51unit684integrationpass,
7ignored. Intel15+UHD630 SpMVpass; StrictDoc116docs635UIDs. Scoped audit89/586lines;
branch/test/vendor/native-model/main unmeasured. No new ngspice/solver/deck claim.
Original worker64316failed at06:40UTC after768 cases due AccessDenied removing
framework/rust-target/mutants/circuit-simulator.exe during unmutated build.
No candidate invalids in that failed stage. Exact Windows sharing cause remains
open; exclusive read succeeded later. No frozen helper/config/source edits.
Same epoch resumed under pinned adapter and observer: worker97824 start
2026-11-19T06:58:06.4036526Z, observer68840; progress beyond768 verified. New
session deadline2026-11-20T06:57:07.9688126Z,1439minutes/86400souter observer.
Original Start-FullEpoch and failed summary retained in epoch invocation
invocation-20261119T065737Z. Frozen4411 ID/config/inventory/source unchanged.
Raw triage E:/Artifacts/Spice-refinement-audit-20261119T070011Z. Native replays
and qualification caches remain separate from live epoch. Main/CI preserved.
API128 multiply-invalid error precedence remains open alongside sharing I/O.

# Prior checkpoint: stable junction audit and boundary dispositions

Read docs/audit-charge-boundaries-results.md, docs/audit-charge-boundaries.sdoc
and evidence/audit-charge-boundaries-results.json. Basefdc34ff. Three actual
audit defects reproduced: tiny depletion cancellation, dormant Early-domain
admission, and TT*IS intermediate overflow. Stable standard functions, physical
current-first transport and typed Result propagation now cover BE and fixed
nonlinear trap. Device solver and frozen4411 source/config/helper unchanged.
Six regressions/96Proptestcases seed2026111906;51unit678integrationpass/7ignored.
Two existing ngspice47+ oracle tests explicitly pass with LU/Faer; Intel15 and
UHD630 FP64 probe pass. StrictDoc115docs632UIDs. Scoped audit244/586 and configured
audit78/170lines; branches/vendor/test/native model/main coverage unmeasured.
Current mapped8mutants:7caught/1rawMissed. Frozen588 <= maps to597 caught by
independent FC-boundary fourth-root fixture. Frozen576 >= maps to583 rawMissed;
reviewed current validated public-report equivalent after domain/finiteness fix.
Private signed-zero bits/formal/frozen-global equivalence explicitly excluded.
Raw E:/Artifacts/Spice-charge-boundary-20261119T055407Z retains original/current
diff hashes, red/green/build failures, independent oracle/coverage and mappings.
Do not treat the older pending576/588 notes below as fresh unprocessed work.
API128 multiply-invalid error precedence and executable-removal I/O cause remain
open; don't change frozen helper or relabel raw outcomes. Preserve main/CI policy.

# Prior checkpoint: explicit native audit lane

Read docs/native-audit-results.md, docs/native-audit-contracts.sdoc and
evidence/native-audit-results.json. Base7550704; production source unchanged.
Separate native run caught14/14 including13 previously raw frozen survivors.
Native fixture explicitly ignored in ordinary suite; run with --ignored and
qualified SPICE_BSIM330_HOST/MODEL. Two existing native bulk tests also passed.
New source/module/compiler hashes and primary acquisition provenance are in
the evidence. Module differs from historical binary; goldens were rerun, not
assumed from compiler/source identity. No generated native assets enter Git.
Default51unit672integration pass/7ignored; Intel15+SpMVpass. Native integration
coverage audit278/579lines; no branch/vendor/model/main coverage. Distinct scope.
StrictDoc114docs629UIDs. Raw E:/Artifacts/Spice-native-audit-20261119T050702Z.
Failed snapshot/option/baseline launches retained, no mutant outcomes counted.
Native common-mode translation makes source power observable; gate/near-zero
bulk conduction and SOI dynamic charge remain outside meaningful power coverage.
Next raw audit576 >= and588 <= charge boundaries remain pending. Do not label
boundary changes equivalent without domain/overflow and exact-diff review.
API128 multiply-invalid error precedence and Windows executable-removal I/O
failure remain open. Keep frozen4411 source/config/helper immutable; current
source results do not rewrite raw counts. Preserve canonical main and CI policy.

# Prior checkpoint: named constraints and qualified energy outputs

Read docs/epoch-audit-outputs-results.md, docs/epoch-audit-outputs.sdoc and
 evidence/epoch-audit-outputs-results.json. Baseca51425, production unchanged.
13counterparts dispositioned:9caught,4reviewedunobservableenergytemporaries.
Stage13=8caught5missed, then an independent power-tolerance assertion caught451;
14attempts, no invalid/timeouts. Preserve first outcomes and per-stage snapshots.
Key lesson: zero KCL/power residuals cannot replace named L/H/behavioral-voltage
constraints; check constraint presence and physical tolerance normalization.
Power451 changes scale, not signed balance: a2V/2ohm/G circuit has absPower4+8G.
Charged MOS energy stays NotChecked/None/reason; memoryless stationary balance
is checked. Four500arithmetic mutations affect only energy discarded behind that
unchanged qualification flag. No formal/physics proof or filter/removal implied.
Final51unit672integration pass/6ignored; Intel15+SpMVpass; StrictDoc113docs627IDs.
Scoped audit344/579lines; branch/test/vendor/main coverage unavailable.
Raw E:/Artifacts/Spice-epoch-triage-20261119T035409Z. Native BSIM/SOI current/charge
and power cases remain pending. Provider environment is unset in ordinary tests;
do not infer binaries are missing. Reuse existing E: assets and independently
qualified references; native host needs SPICE_BSIM330_HOST/SPICE_BSIM330_MODEL,
SOI FD has SPICE_BSIM_SOI_FD_HOST. Check source/installed tool help for a separate
ignored-test qualification lane; never change frozen4411 source/config/helper.
# Active epoch: reference expressions and signed controls

Read docs/epoch-audit-reference-results.md, docs/epoch-audit-reference.sdoc and
 evidence/epoch-audit-reference-results.json. Base7af85bc, production unchanged.
47named counterparts now dispositioned:25caught after targeted tests;22reviewed
public-boundary equivalents (guard1,counters2,depth-bookkeeping19). Exact frozen
diffs/hashes retained; no filter or defensive-guard removal. All public reference
callers validate immutable ASTs first; re-review if callers/limits/overrides change.
Depth64/node1024 remain valid;65/1025 refused. New fixtures cover18operator forms,
nonzero control terminals, nonunitGmin and separately loaded voltage-scaledCCCS.
Audit232 is VoltageScaledCccs, NOT plain VCCS. Stage47=24caught22missed1Windows
exe-removal AccessDenied. Retry compiled but missed until a nonzero sensing-current
fixture was added; final exact replay caught it. Preserve all49attempts/three stages.
Windows denial root cause remains unresolved; pinned frozen helper/config stay fixed.
Final51unit667integration pass/6ignored; Intel15+SpMVpass; StrictDoc112docs623IDs.
Scoped audit246/579lines; branches/testsource/vendor/main unmeasured. Skips are
3nativeBSIM/SOI,2ngspiceoracle,1separateendurancebatch, not passing evidence.
Raw E:/Artifacts/Spice-epoch-triage-20261119T025238Z. Review remaining native audit
and newly arriving guards next; issue63 remains the one epoch results issue.
# Active epoch: independent audit admission and charge checkpoint

Read docs/epoch-audit-admission-results.md, docs/epoch-audit-admission.sdoc
and evidence/epoch-audit-admission-results.json.
Production unchanged. New tests catch27distinct frozen counterparts on later
source:3assertion/metadata/finiteguards plus24MOS1charge-audit cases. FirstMOS
run23caught1missed atunitdelta; nonunit.25/1/2V followup caughtthelast. Preserve
all stages/snapshot hashes; do notrewrite frozen outcomes. File.flush remains
reviewed target-specific equivalent, four-case diagnostic rerun, not killed.
Final51unit662integration pass/6ignored; Intel15+SpMVpass; StrictDoc111docs619IDs.
Scoped audit427/579, assertion10/11, artifact90/99lines; branches/CLIchildunmeasured.
Coverage needs explicit CARGO_BIN_EXE_circuit-simulator in each PowerShell process;
two missing-env failed attempts are retained. Raw E:/Artifacts/Spice-epoch-triage-20261119T015337Z.
Next prioritize remaining nativeBSIM/control-voltage audit paths, with true
provider/features and independent terminal-current references. Keep issue63
and bounded ignored mutation-survivor-triage bookmark; main untouched.
# Active epoch: AC phase and publication admission checkpoint

Read docs/epoch-ac-phase-results.md and evidence/epoch-ac-phase-results.json.
Four targeted later-source mutants caught: three coupled-current phase reporting,
one publication OR guard. Production code unchanged. Full51unit658integration
pass/6ignored; focusedAC10/publication6; Intel15+SpMVpass; StrictDoc0.31.0
110documents parsed. ScopeAPI276/393 andartifact90/99lines; branch unavailable.
Keep frozen30a5a9a cohort unchanged, never rewrite rawsurvivors with later kills.
Reusable StrictDoc packages now E:/Artifacts/Spice-epoch-triage-20261119T004906Z/strictdoc-packages;
use PYTHONPATH there and SDReader.read(text,path), not read(path).
Publication flush remains a documented platform-specific reviewed equivalence.
Review other newly arriving raw survivors next; issue63 is the one epoch issue.
# Active4,411 epoch: second API/diagnostic checkpoint

Read docs/epoch-api-diagnostics.md/.sdoc and evidence/epoch-api-diagnostics.json.
The frozen clean30a5a9a campaign is unchanged and continues on E:. This bounded
batch reviews7new raw survivors:5caught by later tests,1numerical tie-selection
equivalence with a diagnostic-row difference,1duplicate memoryless-profile
preflight with a documented open typed-error priority limit. Do not call the
last case fully equivalent: multiply-invalid requests can change Unsupported
versus InvalidInput precedence. Track that policy question in issue63.

API128 is memoryless_behavior A&&B, not the charged-junction guard. Its valid-
parameter refusals are repeated in each analysis controller. The new charged-
junction/RC positive tests are additional contracts, not credited mutation kills.
CaseIDs at256UTF8bytes remain accepted;257refused. New finite-input overflow
checks catch scale->infinity->false-zero and difference->infinity. New thread-
local tracing tests catch3DEBUGthreshold mutants atnorm0,1,4/3; this inferred
log contract isDraft, not public stable schema or a numerical-output change.

Stages first7=4caught3missed; overflow1=1caught; strengthened profile1=1missed.
Full51unit656integration pass/6skips,3API+2private focused tests,4aggregation
checks,StrictDoc109/613,Intel15routine+SpMVpassed. ScopedAPIline192/393; stable
Rust branch andprivatecfg(test) linecoverageunavailable. One frozenAC-arm
compiler-invalid remainsE0282(ac_biasinference); not infrastructure or a kill.

Use ignored work/mutation-survivor-triage.json for consumed names, lease and
artifact pointers; do not reprocess prior reviewed names as new successes.
All raw native reports, failed setup attempts, scratch/cache data stay on E:.
Preserve main/unknown work and the frozen4411source. Commit/push verified
checkpoints only on fix/deck-blocker-implementation, with no CI or main merge.
The earlier first-checkpoint evidence andfifty-deck2/50objective remain valid.

# Active frozen4,411 epoch: first admission checkpoint

Read docs/epoch-admission-results.md, docs/epoch-admission-contracts.sdoc and
 evidence/epoch-admission-results.json. The frozen source C:/dev/spm-30a5a9a
remains clean at30a5a9a; its E:4411-candidate campaign is active. Never update
its source/config/helper or replace its ledger with later targeted results.

Nine early candidates are reviewed on current development tests: five default-
feature behavior distinctions caught (adaptive independent bounds, voltage versus
current error budget, both CLI1MiB comparisons); Intel-only CLI dispatch caught
separately with intel-opencl and actual device tests. Three guard mutations are
reviewed rejection equivalents: later AC/adaptive checks still reject with
InvalidInput before provider work. Message text can differ and is not a stable
API identifier. Raw misses remain visible. The Intel guard is compiled out in
the default epoch, not equivalent or covered there.

Native stages: first6=2caught4missed, followup2=2caught, relative-selector1=1caught, Intel1=1caught.
Full49unit653integration pass/6explicit skips;3new integration+2private unit
contracts;4aggregation checks;StrictDoc108/610;Intel15routine and separateSpMV
pass. Selected line coverage ac103/142,adaptive15/54; branch coverage unavailable.
The CLI child and private cfg(test) helper have behavior tests but no measured
main/helper coverage in this library-only scope. First incorrectly configured
Intel proof was stopped and retained as unavailable evidence.

Ignored work/mutation-survivor-triage.json tracks lease/event, results issue,
processed names and E: artifacts. Continue pending new survivors in coherent
batches while preserving the frozen campaign and other projects. Do not rerun
reviewed cases as new fixes or infer whole4411 qualification from these scopes.
Canonical main/unknown resistor work stay unchanged. Push verified checkpoints
only on fix/deck-blocker-implementation; no main merge or CI. Fifty original-
deck objective remains2/50. All new artifacts/TEMP/cache outputs stay on E:.

# Completed checkpoint: November18 backlog survivor findings

This supersedes older headers below that say273 candidates are unattempted.
Read docs/backlog-findings-20261118.md, docs/backlog-findings-20261118.sdoc and
evidence/backlog-findings-20261118.json. The original frozen old-production
cohort completed273/273:159caught,21survived,93invalid,zero pending/timeouts.
Original source0face58 had an explicit qualification-only overlay; do not call
it a clean-main run or change its historical outcome counts.

On the current development-source counterparts, all21 are dispositioned:
19caught by meaningful regressions and2reviewed numerical equivalents (MOS1
zeroVds mode choice; redundant DC damping OR). Raw native MissedMutant counts
remain visible; never call equivalents killed. Two supplementary netlist
step/stop field mutants initially survived the focused run, then2/2were caught
by the new public import-to-simulation fixture. Exact names/diffs/source hashes
and both native runs are in the evidence. No production numerical expression
changed and no original corpus deck increment. Fifty-deck target remains2/50.

All93 compiler-invalid logs were reviewed:91unsupported SimResult alias
constructor shapes (42new,24from,25from_iter),2missing Default capability
replacements. .cargo/mutants.toml narrowly filters the impossible alias shapes
for pinned cargo-mutants27.1; the framework now snapshots that config. Filtered
is not caught; requalify on tool/alias changes. Do not derive Default just to
make a mutant compile or hide other candidates.

Final checks:47unit+650integration passed,6explicit skips;14new focused
integration+2private unit contracts;64case Proptest seed2026111802; Pester
4aggregation+1alias+12controller checks; StrictDoc107documents/607UIDs; Intel
15routine checks and separate SpMV passed. Selected LLVM line coverage is in
evidence; stable Rust branch coverage and C# adapter coverage are unavailable.
The backlog UTC-Z deadline regression failed4cases before typed timestamp
conversion and passed afterward. The original completed worker had noFinishBy
and was unchanged. All raw outputs/temp/cache data remain under the ignored
work/backlog-findings-artifacts.txt E: pointer. Keep mutable mutation and normal
targets separate; Windows manages RAM, mutation-only runaway observation.

Preserve canonical main and unknown changes. No main merge or CI. Publish
verified checkpoints only on fix/deck-blocker-implementation. Issue62can record
this completed selected-cohort follow-up; broader corpus/current-source
qualification remains separately scoped. Do not rerun the completed273 or
start random fresh shards instead of persisting a qualified new source epoch.

# Completed checkpoint: issue62 diode-current survivors

User requested addressing the two survivors from the November18 nightly.
Work stays in J:/dev/spice-deck-next on fix/deck-blocker-implementation; preserve
canonical main and its unrelated local changes. No main merge or CI. Artifacts:
read ignored work/issue62-artifacts.txt. Product current expressions already use
Vp-Vn; the gap was missing nongrounded-terminal observation tests. Exact old
native api327:21/352:21 map to current351:21/388:21; bind actual native diffs.

New analytic DC/raw-BE/complex-AC and64case Proptest(seed2026111801) checks pass
on LU/Faer. New authored ngspice RC fixture uses three common-mode offsets,
operating-point startup and a differential PWL ramp,with unchanged numerical
bounds. Earlier authored UIC attempts aborted ngspice and are failed reference
coverage,not passing numerical evidence. Final checks require full reference/
native stop coverage and explicit requested-time proximity; no nearest-surviving
sample substitution. No original corpus deck increment; fifty target stays2/50.

Issue61 is CLOSED with complete selected-cohort dispositions in commit66d7f74.
Its workers are finished; do not resume them or recreate their campaigns. The
November18 nightly tested old main0face58,not this development branch. Issue62
also retains273unattempted Rust candidates; that separate replay is not completed
by killing the two current survivors. Let Windows manage memory/paging; only
mutation runaway observation,never blanket RAM caps or free-RAM gates.

Final issue62 checks: exact current native replay2/2caught in
E:/Artifacts/Spice-issue61-20261117T133906Z/current-audit-lean/20261118T150618Z-211baa90;
45unit+636integration pass/6explicit skips,13focused diode tests,2explicit
ngspice oracles,Intel15routine checks and separate SpMV pass. StrictDoc105/598.
API mapped line257/393,SPICE diode63/85 in selected test scope; Rust branch
coverage unavailable. Read docs/issue62-diode-survivors.md and paired evidence
JSON. Review timestamp/sample-count gaps were fixed and final checks rerun.
No production current expression changed. This coherent test checkpoint is verified; issue62 stays open for273unattempted candidates. Preserve original
nightly survivor outcomes and failed UIC reference attempts as history.
# Current task: fifty further original-deck agreements

This new user authorization supersedes the expired hourly campaign, its 8am deadline and all older active-campaign headings preserved below as history. Do not restart that automation or a cancelled soak. The target is incomplete: two newly agreeing originals on explicitly selected Faer, forty-eight remain. Read docs/fifty-more-decks-plan.md, docs/fifty-more-checkpoint.md and evidence/fifty-more-checkpoint.json first.

Continue inline in J:/dev/spice-deck-next, fix/deck-blocker-implementation; verify actual status/history/remotes before changes. Preserve canonical main and unrelated resistor changes. Keep bulk outputs/TEMP/builds/logs on E:. Let Windows manage memory and paging; mutation-only runaway monitoring, no general host caps or free-RAM gates (user correction 2026-11-17). No CI or main merge. Publish small verified checkpoints on the existing development branch.

SANDLER8 and SANDLER9 now agree with ngspice across all original AC frequencies on Faer; SANDLER9 also agrees on LU, SANDLER8 still fails LU AC residual. Intel qualifies neither. BUG_1152 Butterworth originals now execute but fail the unchanged transient comparison's TSTART coverage requirement; do not count them. Scope broad model refusals accurately: the twelve historical unsupported_jfet1_profile rows are largely HFET/MESA/MES families, not twelve ordinary JFET level-1 omissions. Do not substitute a different model to inflate counts.

Next prioritize shared ordinary model/geometry and numerical blockers from the actual inventories, retaining original inputs and all analyses. Exclude previously passing files and duplicate hashes; authored tests and parser/preparation acceptance never count as newly agreeing originals. Keep ngspice/RSpice/ours timings and build-mode/preparation limits explicit. Read docs/preparation-reuse-results.md and evidence/preparation-reuse.json for the latest request-local recognition optimization and qualified warm timing limits. Read docs/ac-performance-results.md and evidence/ac-performance.json: repeated AC bias solves are removed and numeric literal preparation uses the generated lexer. Native child timing improved; full preparation still trails the measured RSpice probe. Keep timing boundaries explicit. Numerical requirement Draft status and review follow-ups remain open. Raw checkpoint: E:/Artifacts/Spice-fifty-residual-20261117T031043Z; managed logs/runtime snapshots: E:/Artifacts/Spice-hourly-20261116-b03-152359. No current workload is authorized to extend an expired deadline.

# Historical handoff notes — inactive campaign schedules below

Memory policy update: the user's 2026-11-16 canonical rules now require configured per-tree and aggregate runaway watchdogs before future intensive workloads. Free/available RAM is telemetry, never a startup or termination gate. This supersedes old no-cap text; preserve historical evidence as run.

# Latest hourly checkpoint: B02, zero additional agreements

Read docs/hourly-20261116-b02-results.md and evidence/hourly-20261116-b02.json first. Twenty additions are frozen; four B01 agreements remain four. B02's ten still refuse preparation. A real LU tiny-current Newton correction is verified; RCA3040 still fails its later LU AC residual. Final native650 passed/5 ignored plus one explicitly enabled diode DC/AC/transient oracle passed; three scoped mutants caught; StrictDoc86/572. Actual Intel original B01 attempts0/4 agree, despite13 small gates passing. Windows Intel only; no full compatibility qualification.

Next prioritize MOS1 effective geometry/defaults and SCALE, then SOI level10 parameter/port/provider lowering and refused TIMEINT forms. Preserve all original inputs and tolerances. The report records misrouted debug/release attempts separately; only explicit verified-release-* runs select the built release engine. Reuse the existing coordinator with explicit paths. The ignored hourly queue carries the actual commit/push state. The 8am Pacific hard deadline and tonight's cancelled soak remain unchanged.
# Active campaign — eighty-deck target and hourly work until 8am

User requested fifty ADDITIONAL decks beyond the frozen thirty: eighty total.
The target remains incomplete. Tonight (Nov15–16) midnight soak is cancelled;
hourly ten-new-deck work is scheduled9pm–8am Pacific, hard deadline
2026-11-16T16:00:00Z. Preserve serialized in-progress work; never fabricate a
batch quota. Read ignored work/hourly-decks-20261116.json for queue/provenance.

Read docs/thirty-decks-first-fixes.md and evidence/thirty-decks-first-fixes.json.
Current thirty:7 prepared,6 execute on LU/Faer,0 strict stock agreements;
5 differences,1 native INT rejection,1 SQRT-zero derivative failure and23
preparation refusals. Intel original execution0; separately authored capacitor
model AC agrees on CPU/Intel and is not an original increment. Ten additions are frozen; four execute and strictly agree on Faer. See docs/hourly-20261116-b01-results.md. Forty additions remain to be selected.

Shared math/linear capacitor semantics and explicit corpus maxPoints were added.
Model CAP is numeric; model C is a marker. Final sqrt slope dx/(2*sqrt(x)) has
subnormal and large-slope red/green tests. Full frontend1099 passed/42 skipped;
syntax541/1. Earlier full native648/5 predates final edge corrections; current
focused native10 pass. Four scoped earlier-snapshot mutants caught. StrictDoc
84 documents/570 UIDs. Scope/coverage/timing limits are in report; no full SPICE,
Linux or GPU acceleration qualification. First diagnostic times are not speedup
proof. Raw E:/Artifacts/Spice-thirty-fixes-20261116T030107Z; engine-current and
runtime-reviewed identify current CPU results. Main/unknown work preserved.

---
# Active selected cohort — thirty blocked originals

Read docs/thirty-decks-plan.md, docs/corpus-cohort-qualification.sdoc,
compat/ngspice/thirty-decks-inventory.json and evidence/thirty-decks-baseline.json.
Thirty unique new originals are frozen: eight math, eight behavioral/time/control
and fourteen passive-model cases. All thirty structurally parse and refuse
requested-analysis preparation. Zero new numerical executions or agreements.
The baseline completed with valid provenance in 16.9401797 seconds using the
previous verified frozen runtime-reviewed/engine-final artifacts, not a fresh
publication-source rebuild. Raw E:/Artifacts/Spice-thirty-20261116T014236Z.
Implementation is pending; start with shared math/control blockers, then passive
models and IC semantics. Do not replace the cohort with already passing files,
omit requested analyses, weaken bounds or call this thirty working decks.
Collect complete ngspice/RSpice correctness and scoped timing evidence after
execution becomes available. Preserve main/unknown work, use E: artifacts and
Windows-managed ordinary memory. This checkpoint changes data/docs only; no new
solver, GPU, code coverage or mutation qualification is claimed. StrictDoc parsed
83 documents / 567 unique UIDs. Selection validation rechecked all thirty hashes.

---
# Current checkpoint — another twenty originals execute on Faer

Read docs/another-twenty-decks-results.md and evidence/another-twenty-decks.json.
Twenty additional original files execute all ordinary analyses on Faer: six
stock-ngspice agreements, seven differences, seven native model-lookup failures.
LU executes eleven; Intel eight; each has six agreements. No overlap with the
previous twenty and no increase claimed for the historical 113-file core cohort.

Shared work: generated whole-card TIMEINT options, DEVICE temperature, explicit
reporting omissions, bounded sharp-switch rejected-trial recovery and grounded
memoryless BE B-voltage laws with directly driven controls. AC/storage/passive-
mediated/cyclic behavioral startup and explicit state/continuation remain refused.
Legacy Rust transient admission remains unchanged. Read six Draft requirements
in docs/requested-timeint.sdoc before extending numerical or model scope.

Native suite 644 passed/5 ignored. Frontend 1073 passed/42 skipped; syntax 541
passed/1 skipped. Six selected native admission mutants caught. Managed line/
branch coverage 81.97%/69.75%; targeted native line coverage and limits are in
manifest. StrictDoc:82 documents/566 UIDs. No fresh Stryker or Linux qualification.

Raw E:/Artifacts/Spice-another-twenty-20261115T233944Z; final engine-final and
runtime-reviewed, reviewed-faer/lu/intel. Preserve earlier failed/trial artifacts.
Six agreeing originals have final three-way process timings with one warmup,
three repeats. Ours excludes SPICE preparation; RSpice core is unoptimized dev.
Do not claim an overall speed ranking. Six-point DC launches six workers and is
slower: persistent/batched dispatch is a measured target, not a promised speedup.
Next: LU execution failures, waveform differences, dispatch overhead, release
RSpice comparison, native nested-model lookup failures. Main and unrelated sheet-
resistor work preserved. Artifacts E:. Ordinary RAM managed by Windows; only
observed runaway mutant growth may trigger targeted intervention.

---
# Current manual checkpoint — twenty originals execute

Read docs/twenty-decks-results.md and evidence/twenty-decks.json first.
Twenty new RSpice-retained Xyce originals execute all 21 ordinary requested
analyses on LU and Faer. Four stock-ngspice agreements; fifteen numerical
disagreements and one failed native reference remain. These are outside the
historical 113-file core cohort. Never call this twenty agreeing decks.

Shared additions: magnetic coupling, winding IC/UIC, bounded unary expressions
and integer powers, prepared Faer residual refinement, bounded DC coordinate
roundoff. Prepared-only Faer scope is intentional; legacy direct contract stays
unchanged. Five Draft StrictDoc requirements describe limits. Independent
inverse-trig equations do not replace a failed stock-default oracle comparison.

Final native suite: 638 passed/5 ignored. Frontend: 1047 passed/42 skipped;
syntax: 541 passed/1 skipped. Six selected mutual mutants caught. Intel actual
circuits run, but only 3/20 originals execute and 2 agree; 17 execution failures
remain. No GPU speedup claim. Keep CPU defaults.

Raw: E:/Artifacts/Spice-twenty-20261115T163235Z. Final engine-checkpoint and
runtime-refined; checkpoint-lu/faer/intel have valid provenance. File hashes
identify tested dirty bytes before commits. Preserve prior failed attempts.
Next: coupled transient differences, inverse-trig stock discrepancy, reciprocal
power native startup failure and Intel failures. Canonical main and unknown
sheet-resistor work preserved. Bulk artifacts stay E:. Windows manages ordinary
RAM; only observed runaway mutants may receive limits.

---
# Current manual checkpoint — five controlled-current originals

Read docs/controlled-current-sources-results.md and evidence/controlled-current-sources.json.
Five unchanged RSpice-retained Xyce VCCS programs now agree with stock ngspice
on LU and Faer, all 12 DC points/four physical observables each. They are outside
the historical 113-file ngspice cohort; no new passing count for that cohort is
claimed. Two originals also agree through the actual Intel backend. RSpice's
existing live-reference runner agrees on the same five, with zero mismatches.

Generated G M= and affine G CUR= profiles reuse existing scalar/affine lowering
and native VCCS/current stamps. A declared formal M is ordinary scoped data:
unused nested M does not introduce Xyce implicit scaling. Only positive explicit
multiplicity and affine current laws are qualified; nonpositive M, general
nonlinear CUR, E VOL and implicit hierarchy multiplier semantics remain open.
The nl fixture names do not establish nonlinear-model execution.

The authored controlled-current-multiplier.cir separately agrees for OP/DC/AC
and all 1001 transient samples; it is not another original count. Frontend 996 pass /
40 skips, syntax 531 pass / 1 skip; new 128-case property seed 2026111501. Microsoft
coverage includes captured bodies. Stryker killed one selected operator mutant
and rolled back the other as compile-invalid; the precise skipped fault was
independently compiled and detected by two tests, restored 19/19. Keep these
counts separate and retain the raw 2,809 compile-error entries rather than calling
them killed. No Rust equation/wire change, CI dispatch or new soak. Canonical
main's sheet-resistor work and VeloSim remain untouched. Keep bulk outputs on E:.

## Previous checkpoint (historical)

# Current manual checkpoint — RC/RLC reference qualification

Read docs/rc-rlc-transient-results.md and evidence/rc-rlc-transient.json first.
Both unchanged RC/RLC fixtures agree with independent closed forms at every
free-running sample, and both agree with fresh ngspice on an explicitly replayed
native accepted-time grid using LU and Faer. Pinned RSpice's pointwise runner
uses that controlled-grid approach too. Keep the original coarse-reference
interpolation disagreements visible: zero new stock-default agreeing decks are
counted. Ordinary adaptive control and R/L/C equations were not replaced.

The optional linear accepted_times_s control rejects malformed/incomplete grids,
missing source corners, nonlinear replay, adaptive conflicts and storage-budget
violations. Report integration.time_control and require exact returned times
before qualification comparison. The JSON boundary now uses serde_json's pinned
float_roundtrip feature (26879bf); fixed-step storage admission now correctly
permits the inclusive two-million-scalar limit. See the bounded evidence for
actual tests, coverage, mutation scope, source hashes and E: reproduction paths.
Keep Intel circuit and physical sparse-kernel checks in numerical checkpoints.
Canonical main, unknown changes and VeloSim were preserved. No full-SPICE,
production GPU, Linux hardware or global adaptive-error guarantee is claimed.

## Previous checkpoint (historical)

# Current manual checkpoint — Intel circuit execution and two original decks

Read docs/intel-circuit-results.md, docs/two-original-decks-results.md and their
bounded evidence. The optional Intel OpenCL/ViennaCL provider runs real DC/AC
requests without CPU fallback, but is slower on the measured small circuits.
Keep CPU solvers as default. GPU transient and behavioral AC deadlines remain
open; RC/RLC CPU transients also disagree with ngspice while RSpice passes fresh
references. Investigate shared integration/reference sampling without relaxing
bounds. This is not full-SPICE, production GPU or Linux qualification.

Two unchanged original programs now complete and agree: saved-source/indexed
bugs-2 (1ab34d0) and negative scalar resistance (1b2d5ab). The latter is from the
RSpice Xyce fixture group, outside the historical 113-file ngspice inventory.
Do not inflate whole-corpus progress. Canonical main's sheet-resistor work and
VeloSim remain separate and untouched. Current physical source is J:/dev;
C:/dev is a junction. Keep bulk artifacts, builds, shader caches and scratch on
E:. All requirements remain Draft and coverage scopes/failed attempts explicit.

# Previous manual checkpoint — artifact flush survivor triage

Read docs/artifact-flush-equivalence.md/.sdoc. Issue47's raw LimitedFile::flush
survivor is equivalent on the assessed pinned Windows File target; keep raw count
one and do not call it killed or suppress all future flush mutants. Four finite
readback probes passed on rustc1.99.1 Windows; sync_all remains untouched. Existing
publication coverage/regressions passed five tests; artifact module90/99 lines,
owned library1899/8011 in that narrow scope; Rust branch metrics unavailable.
Pester4passed, two-helper command coverage76/228. Coverage helper now accepts a
validated absolute-normalized working directory so relative artifact paths stay
on E:. Current-source/docs hashes and outputs are in the assessment. Canonical
main and its sheet-resistor work remain untouched; C++ migration is deferred.
Schematic LU/QR/Faer selection belongs to the VeloSim project, not this checkout.

# Previous manual checkpoint — coupled forward Early BJT charge

Read docs/bjt-coupled-charge-results.md and evidence/bjt-coupled-charge.json.
VAF-only low-injection NPN/PNP now use native transport and coupled forward
charge across DC, AC and BE/trapezoidal histories. No general GP claim.
The sparse complex provider retains tiny reverse-junction sensor currents using
bounded homogeneous-row evaluation of every coefficient, with the unchanged
all-row 1e-10 gate and original three-correction budget. A 24-correction experiment
failed and was reverted. New authored OP/AC/transient example agrees.
Original RCA3040 now executes AC/DC/transient and its 101-frequency AC (21 signals,
2121 complex signal-points) agrees. DC grid and transient still fail; RTL inverter
and full diffpair requested programs remain blocked. Issue46 tracks the results.
Historical campaign original count remains five; no new original is counted here.
Current engine E:/Artifacts/Spice-bjt-coupled-8c54991-20261113/target/debug/circuit-simulator.exe
SHA256 c3caf38a08fa03c4cb375408d96ddbcf984fe4e1ef19f34b2e3c4fedce46888b.
Evidence retains 77 native integrations, 8 provider unit/property cases,
929 frontend passes/40 skips and 10 targeted integration checks, actual coverage,
mutations, seeds and 70 parsed StrictDoc files. No push/merge/CI. Canonical main
and its unrelated sheet-resistor changes remain untouched. Sol automations ended.
Separate current schematic/package/book work belongs to C:/dev/VeloSim, not this
checkout. Author-controlled layout unlocking was selected; readiness/WALLY
requirements are drafted, and standalone packaging is still being completed.

## Historical campaign checkpoint (not the current BJT admission state)
# Sol campaign ended — November 13: five originals, final replay verified

Read docs/sol-campaign-final-handoff.md and evidence/sol-campaign-final.json.
Cumulative Sol count is five; final wake adds zero. Current native source 697bfea
passes all five unchanged originals on LU/Faer, ten complete reporting programs,
198 observer signal-points and five full stock-original programs. Final StrictDoc
parses 69 documents. BJT voltage-scaled CCCS is a prerequisite only; coupled charge
and admission stay open. MOS/RC/temper2 stock-default mismatches remain open.
Runtime/corpus/assembly hashes, exact scope, historical coverage/test distinctions
and original implementation commits are in the handoff. No push/CI/merge.
The ignored progress records actual campaign shutdown; completion means the
bounded authorized campaign ended, not full simulator compatibility. Do not
restart the hourly campaign or work past its hard stop 2026-11-13T12:49:29Z.
# Sol checkpoint — November 13: native transport prerequisite, no new original

Read docs/voltage-scaled-cccs-results.md and evidence/voltage-scaled-cccs.json.
Sol count stays five. Native voltage-scaled CCCS supplies exact branch-current
and voltage partials, typed Rust/.NET wire, Newton/AC stamps and physical audits.
Actual public-client/stock authored OP+two AC drives agree on all5 observers,
LU/Faer,30 comparisons. This is a prerequisite, NOT complete BJT VA: pinned
RSpice charge.rs161–186 requires coupled TF/qb charge and Vbc derivatives.
BJT producer/admission stays unchanged; rtlinv still refuses. Temper-1/3 already
passed baseline and are uncounted; temper-2 stock-default voltage disagreement
persists despite ratio assertion success. Refined diagnostics are never counted.
Final native49, client1, frontend926/40skip, Pester2, StrictDoc69;3 manual mutants
detected/restored, measured scopes and exact seeds in evidence. Normal Clippy
still reports4 findings in unchanged files. New native runtime path/hash is in
ignored progress; preserve campaign hardstop12:49:29Z and no-memory-cap policy.
# Sol checkpoint — November 13: voltage-controlled behavioral resistance

Read docs/behavioral-resistance-results.md and evidence/behavioral-resistance.json.
Original regression/misc/asrc-tc-2.cir now completes OP+AC, eight observers each,
all four original1e-9 assertions (errors0) and full stock ngspice on LU and Faer.
Sol total five. Native I=Vout/R(Vcontrol) uses exact DC/AC partials, high-impedance
control, owned expression metadata and requested TC1/TC2 scaling. The nonzero-AC
control/TC2 authored example also agrees, but is uncounted. Requested transient
and pole-zero remain refused; native nonlinear AC audit is explicitly unavailable.
Fresh Rust runtime built from current source is in the new unique E artifact target;
do not substitute the old cdd engine for this slice's new claims.
Final native41, syntax531/1skip, frontend926/40skip, StrictDoc68. Stryker selected13
killed after survivor-driven test additions; native sign mutant detected/restored.
Measured coverage and exact hashes/seeds are in evidence. Strict Clippy still
fails4 findings in unchanged files; normal Clippy reports the same4 warnings.
No MOS stock closure, pushes or CI. Preserve campaign hardstop and no-memory-cap
policy in ignored work/hourly-deck-progress.json.
# Sol checkpoint — November 13: post-OP pulse parameter state

Read docs/source-pulse-alter-results.md and evidence/source-pulse-alter.json.
Unchanged original regression/misc/alter-vec.cir now completes OP (two observers,
zero error), original 1e-15 assertions and full stock ngspice. Sol total four.
Scope is metadata/reporting only: no new physics or future-analysis source alter.
Single-analysis failed terminal assertions now prevent whole-program agreement;
authored negative retains numerical agreement but fails program status.
Final syntax531/1skip, frontend916/40skip, StrictDoc67; Stryker selected8 killed
plus stale-read and failed-assertion gate mutants detected/restored. Exact coverages/provenance in
evidence. No native rebuild, MOS stock closure, pushes or CI. Preserve campaign
hard stop and no-memory-cap policy in ignored work/hourly-deck-progress.json.
# Sol checkpoint — November 13: affine behavioral temperature

Read docs/behavioral-temperature-results.md and evidence/behavioral-temperature.json.
Original regression/misc/asrc-tc-1.cir now completes OP+AC, all six observables per
analysis, and original 1e-9 assertions against full stock ngspice. Sol total three.
Requested affine TC1/TC2 and one qualified literal root .temp reuse existing
linear stamps; conditional early quit 1 now preserves assertion failure before
later reporting. Successful/unconditional early exits remain unsupported.
The authored false assertion is correctly refused as program agreement; the TC2
example agrees separately. Final syntax 520/1 skipped, frontend 905/40 skipped,
66 real StrictDoc docs; clean-baseline Stryker span 18 killed, 0 survivors, plus
3 killed boundary mutants. Initial failed-baseline attempts remain failed evidence.
No native rebuild, MOS stock closure, pushes or CI. Preserve current campaign
hard stop and no-memory-cap policy from ignored work/hourly-deck-progress.json.
# Sol checkpoint — November 13: resistor temperature sweep

Read docs/resistor-temperature-results.md and evidence/resistor-temperature.json.
The unchanged original regression/temper/temper-res-1.cir now agrees on all six
signals at all ten DC temperature points, with original 1e-14 assertions and full
stock-ngspice program both passing. One additional original; Sol total is two.
Requested TC1/TC2/TCE and model TNOM use existing per-point preparation; bounded
real power and control-only AND/OR aliases complete its original reporting.
Final syntax 518/1 skipped, frontend 875/40 skipped, 65 real StrictDoc documents.
Stryker selected span: 18 killed, 2 invalid, zero survivors; two reporting mutants
killed. See exact coverage, hashes, raw evidence and bounded limitations there.
No new native build or MOS memory stock-default closure. Keep current user campaign
deadline and no-memory-cap policy from ignored work/hourly-deck-progress.json.
No push or CI; canonical main remains untouched.
# Sol checkpoint — November 13: complete real-vector reporting

Read docs/real-vector-echo-results.md and evidence/real-vector-echo.json.
Original regression/model/special-names-1.cir now executes its full assertions
and agrees on all nine OP observables with stock ngspice. One new original
completion in the newly authorized Sol campaign, reporting-only repair;
physical OP already agreed before this change. Earlier ac-zero and PZ baselines
already passed and were not counted. Stock mosmem agreement remains open.
Keep the current campaign authorization/deadline from the user and ignored
work/hourly-deck-progress.json; old expired campaign instructions below are
historical. No push or CI. User removed custom memory caps/RAM admission for
this campaign; keep serialized jobs with timed process-tree cleanup and E: outputs.

# Manual two-deck checkpoint — November 12

The user explicitly resumed work to finish ac-resistance and mosmem after the
hourly campaign expired. Do not restart that automation. Branch
fix/deck-blocker-implementation remains isolated; canonical main is untouched.

Read docs/ordered-control-results.md and evidence/ordered-control-ac-resistance.json
for verified commit 9427e23: the original ac-resistance OP/AC/PZ program executes,
its original assertions return success_count=3, and mapped results agree with
ngspice. Read docs/mos-memory-results.md, docs/mos-memory-execution.sdoc and
evidence/mos-memory-execution.json for the subsequent MOS execution checkpoint.
The original memory transient now completes with explicitly selected Faer;
all 13 signals agree against two separately labelled refined numerical ngspice
profiles, but its stock/default ngspice comparison remains failed. Do not call
this two stock-reference closures. Dense LU still fails the later memory ramp.

Keep all bulk artifacts under the recorded E: run root. Preserve failed trials,
the default-reference mismatch, hashes, refined input identities and coverage
limitations. No push or CI dispatch is authorized by this manual checkpoint.

# Historical hourly campaign closure — November 11

The hourly automation spice-hourly-deck-fixes-20-hours is PAUSED. Do not resume
it automatically or extend the hard stop 2026-11-11T23:53:39Z. Resume engineering
work only from a new user instruction. No campaign workers remain running.

Read docs/hourly-campaign-final-20261111.md and
evidence/hourly-campaign-final-20261111.json. A fresh clean-source replay at
e1cf193 confirmed exactly two newly agreeing original decks: if-elseif.cir
(two observables) and log-functions-1.cir (14 observables), with actual reporting
exit 0 for each. mosmem still fails source-continuation initialization at scale
0.4188232421875; ac-resistance still refuses its multi-analysis control program.
The authored loaded-RC PZ example is not counted as a new original deck.

The branch fix/deck-blocker-implementation contains the verified checkpoints
and final handoff; canonical main is untouched. Nothing was pushed and no CI
was dispatched. Bulk artifacts stay E:. Final raw replay is under
E:/Artifacts/Spice-hourly-final-e1cf193. Preserve the pinned E: NuGet packages,
source/binary hashes, earlier failures, coverage scopes and actual limitations.
The final replay changed no implementation, so it adds no new coverage or
mutation claim beyond the checkpoint evidence linked below.

# Latest checkpoint — loaded RC and AC-resistance poles, November 11

Read docs/pole-zero-ac-resistance.sdoc, its results document and
evidence/pole-zero-ac-resistance.json. The bounded analytical PZ helper now
uses validated requested passive preparation, retains the DC circuit and
substitutes AC resistances only in its local root calculation. A grounded
loaded RC section has pole -(Gseries+Gshunt)/C and no finite zeros. The corpus
coordinator preserves this preparation instead of strict OP fallback.

All 33 focused PZ cases and 828 full frontend tests pass, with 40 prerequisite
skips. The FsCheck property runs 64 cases (5001,20261111), one wrong AC-factor
mutant is killed, the restored suite is rerun, and 61 StrictDoc files parse.
The authored examples/loaded-rc-pz.cir passes through the normal coordinator
and agrees exactly with ngspice at -500000 inverse seconds. This is NOT a new
agreeing original RSpice deck. The unchanged original ac-resistance.cir still
refuses control preparation: ordered analysis phases, complex reporting and
control PZ dispatch remain open. Campaign new-original total stays two.

Former pinned NuGet runtime/analyzer files were absent from C:. A locked restore
now lives under E:/Artifacts/Spice-ac-resistance-a984f11/packages, with HTTP
cache and scratch also E:. Build assets use that path; do not silently switch
back to the missing former cache. Keep the serial watchdog and OS headroom.
The hard campaign deadline is 2026-11-11T23:53:39Z. The next hourly wake is the
last expected before it: disable the hourly automation before returning from
that final bounded session, and leave no workload running at the deadline.
No pushes or CI; preserve canonical main and unknown work.

# Latest checkpoint — bounded behavioral voltage DC, November 11

Read docs/behavioral-voltage-op.sdoc, docs/behavioral-voltage-results.md and
evidence/behavioral-voltage.json. The generated requested-analysis compiler
now preserves one differential control voltage in a typed expression tree;
the Rust engine stamps its real constitutive residual and analytic Jacobian.
A linear-constraint seed establishes source voltages before domain-sensitive
logarithms, followed by full physical convergence and independent auditing.

The unchanged original regression/misc/log-functions-1.cir now agrees with
ngspice on all 14 mapped observables. Its complete control assertions exit zero
on our reporting evaluator and on the separate full ngspice execution. This
adds one original agreeing deck; campaign total is two. Verified restored-source
checks: 109 native tests; 819 managed tests with 40 prerequisite skips; 13 focused
cases; 64 Proptest cases seed 2026111101; one killed slope mutant; 60 StrictDoc files.
Measured coverage, exact source/binary hashes, tolerances and raw E: paths are
in the evidence. This is DC-only single-control voltage behavior; dynamic,
current-valued and arbitrary multi-control behavioral sources remain open.

The final restored engine snapshot is under
E:/Artifacts/Spice-behavioral-cdd4560/verified-engine. Earlier mutation-built
executables and guard-killed runs are not final verification. Preserve the
hourly campaign deadline 2026-11-11T23:53:39Z; no pushes or CI. Next revalidate
regression/pz/ac-resistance.cir against this checkpoint, then continue shared
circuit behavior and the unresolved mosmem convergence mismatch. Keep all bulk
outputs and scratch on E:, with admitted process-tree/aggregate memory guards.

# Latest checkpoint — bounded compose-values reporting, November 11

Read docs/control-compose-values.sdoc, docs/control-compose-values-results.md
and evidence/control-compose-values.json. Generated control syntax and the real
reporting evaluator now support ordered scalar compose-values, ln/log/log10 and
integer vector indexing. Unresolved bound-name subtraction uses the existing
arithmetic lexer before expression parsing; exact vectors and probe terminal
names retain priority. A rejected atom-level prototype changed division
precedence; its failed qualification output is preserved on E:.

Final verification: 495 syntax tests pass with one explicit platform skip;
806 frontend tests pass with 40 external-prerequisite skips. The composition
property runs 128 cases, replay 385,20261111. One wrong-log-base manual mutant
was killed and source restored. All 59 StrictDoc files parse. Coverlet measured
syntax 6927/10656 lines and 2563/4421 branches; the broader frontend run measured
19967/25578 lines and 5813/9262 branches. Generated code is included and these
different scopes are not comparable project-wide coverage scores.

The unchanged examples/compose-values.cir qualification fixture has two OP
observables agreeing with ngspice and both complete reporting programs exit
zero. Its explicit relative assertions remain 1e-15. Check the actual
control-report.json exit and diagnostics: row-level individual-analysis
agreement alone does not establish reporting/assertion success. The final raw
report is E:/Artifacts/Spice-compose-68c67e6/replay-certified. Earlier numeric
agreement with failed reporting is retained as failed program evidence.

The unchanged original regression/misc/log-functions-1.cir is still refused at
non_affine_behavior; compose is no longer a blocker. No additional original
deck is counted. Campaign cumulative completed-and-agreeing originals remains
one. Native src/expression.rs already has a bounded single-input AD experiment
including logarithm but is explicitly not integrated as a nonlinear device.
Trace and reuse its contracts before implementing behavioral source physics;
do not silently fold arbitrary node-dependent expressions to constants.

All raw artifacts are E:/Artifacts/Spice-compose-68c67e6. Shared-host memory
remains scarce. Use measured budgets and OS headroom, serialized builds and
optional dotnet/qualification-serial.runsettings. Direct VSTest needs the
existing Coverlet collector's explicit TestAdapterPath for coverage. Initial
admission refusals, watchdog terminations and collector-discovery failures are
not passing campaigns. Canonical main and unknown changes remain untouched.
Do not push or dispatch CI. Hard stop remains 2026-11-11T23:53:39Z.

# Previous checkpoint — MOS1 forward body behavior, November 11

Read docs/mos1-forward-body-results.md, docs/mos1-forward-body.sdoc and
evidence/mos1-forward-body.json. MOS1 now supports positive effective body bias:
exact piecewise Newton slopes, a separately named ngspice-compatible AC body
convention in both assembly and reporting, matching Meyer threshold and
independent current audit. The bounded backtracking candidate limit is24;
correction/provider budgets and acceptance tolerances are unchanged.

Actual Windows checks:102 named native tests pass;22 independent ngspice
channel-isolation references yield52 passing signal comparisons on LU/Faer.
The128-case MOS property seed2026110202 includes positive body bias. One manual
public-AC-reporting mutant is detected. Scoped mos1.rs coverage134/141lines;
stable Rust branch coverage unavailable. All58StrictDoc documents parse.
Raw files and final engine stay E:/Artifacts/Spice-mos1-forward-66158d4.

The memory circuit now completes101 samples through2us with an explicitly
selected strict Faer/Gmin profile, but its default original request still fails
source continuation near0.4188232421875. Default-current Gmin initialization
also leaves residuals that independent auditing refuses. The selected full
waveform does not agree on all13 available default-ngspice signals: maximum
voltage difference3.40mV and source-current difference0.586mA. Do not count this
as another fully agreeing original deck. Next investigate bounded initialization
recovery and residual/update tolerance consistency, then integration/default
charge differences with explicit reference uncertainty. Completed-original count
remains1; preserve main, no push/CI, hard stop2026-11-11T23:53:39Z.

# Previous checkpoint — MOS startup convergence, November 11

The phase-specific reverse-junction limiter is qualified in
docs/newton-reverse-limiter-results.md and evidence/hourly-mosmem-startup.json.
Strict Faer/Gmin startup of the original mosmem topology now finishes with a
50-correction stage ceiling: first stage9 instead of101, total109 instead of201
linear solves, identical physical state and final Gmin removal.99 named native
checks pass, including the retained startup fixture and switch/PNP/sparse
regressions. One manual gate mutant is detected by two integration regressions.
Current newton.rs LLVM scope is740/1000lines; stable branch maps are unavailable.
All57StrictDoc documents parse. Raw data stays E:/Artifacts/Spice-hourly-mosmem-e3395dd.

This does not unlock the full original mosmem transient. Its source continuation
still fails near scale0.4188232421875; diagnostic Gmin startup reaches a later
transient line-search failure. Locate the failing time/step next. Default-ngspice
time-zero comparison agrees9/13, with four voltage discrepancies up to2.45mV.
The separate tight OP reference agrees13/13 within1.28pV and0.025fA; retain both
results and do not substitute the secondary reference for default conformance.
Campaign completed-original-deck count remains1. Preserve canonical main and
the20-hour hard deadline2026-11-11T23:53:39Z; local verified commits only, no CI/push.

# Previous checkpoint — hourly original-deck campaign, November 10

Use C:/dev/spice-deck-next, branch fix/deck-blocker-implementation. Preserve
canonical main and unknown changes; this campaign authorizes local verified
commits, no pushes or CI. It has a hard stop 2026-11-11T23:53:39Z.

Read docs/netlist-conditionals-results.md, docs/netlist-conditionals.sdoc and
evidence/hourly-netlist-conditionals.json. Original RSpice
regression/misc/if-elseif.cir now selects its nested 300-ohm branch, executes OP,
agrees on voltage/current with ngspice, and executes its original assertions with
out=300, INFO success and exit zero. Captured test.log is owned data, not a file
write. Root branch selection reuses generated arguments and ParameterEvaluator;
name#branch aliases reuse the signed numerical source-current signal.

One newly executing/agreeing deck in this campaign. Syntax 477 passed/1 platform
skip; frontend 802 passed/40 external-prerequisite skips; 80 FsCheck cases replay
883,20261111; one deliberate truth-inversion mutant killed by seven regressions.
Scoped class coverage and resource-killed/stale-expectation attempts are retained
honestly in the results. Artifacts remain E:/Artifacts/Spice-hourly-if-36dd277.

Next select another genuinely failing original deck. mosmem source-continuation
failure, ac-resistance mixed control/PZ dispatch and log-functions behavioral
evaluation remain open. Conditional parameters, instance-scoped decisions,
conditional includes and temperature-dependent netlist branches are outside the
new bounded profile. Do not count syntax acceptance as numerical progress or
rerun prior passing decks as newly unlocked. See ignored
work/hourly-deck-progress.json and recheck resources/active jobs before dispatch.

# Previous work — shared controls and grammar implementation map

This section supersedes older next-step directions below. Execute issue34 using
 docs/shared-control-plan.md. Branch feature/issue34-shared-controls in
 work/simulation-bridge. Artifacts are recorded in ignored work/control-artifacts.txt
 (E:/Artifacts/Spice-controls-20261104T011818Z).

Generated let/define/unlet metadata now supports a bounded reporting suffix after
 the final analysis/run, explicitly postprocessing_not_executed. Root/axis
 clobbering, nonlocal deletion, earlier/interleaved declarations and unsupported
 effects refuse atomically. Display/listing and literal xbrushwidth are reporting
 omissions. No arbitrary control interpreter/vector evaluation is claimed.

The grammar implementation inventory enumerates 93 actual productions and includes
 a separate 111 historical control-heading view. 90 reviewed associations include
 structural infrastructure, bounded profiles, refusals and unexecuted observations;
 they are not 90 fully implemented features. Concrete unmapped headings remain visible.
 The historical capability labels were reconciled with current generated routes.

Read docs/shared-control-results.md and evidence/shared-control-corpus.json.
 The clean bb19799 census completed 928 paths: 85 prepared, 25 executed and 12
 native agreements. Thirteen numeric discrepancies remain. Prior 26cfad9 had
 23 executed/11 agreements. Next reached control blockers: if14, earlier
 declarations12 and unsafe/unsupported tokens9. Do not infer gains from syntax reach.

The separate user-authorized two-hour soak stays pinned 6411105, with its own E:
 output/cache and canonical lock; new frontend work does not qualify that run.
 Preserve canonical main's seven unrelated WIP files; CI stays off.

# Active work — issue34 implementation

The user now authorizes execution of issue34's prioritized plan, superseding the
measurement-only scope below. Read docs/issue34-execution-plan.md,
docs/issue34-progress.md and evidence/issue34-ground-checkpoint.json.
Active branch: feature/issue34-common-semantics-nov3 in work/simulation-bridge.
Artifacts: E:/Artifacts/Spice-issue34-20261103T195804Z.

Ground normalization now has explicit default/PSpice/disabled policies and exact
zero-control reductions. 53 focused checks, 498 broader frontend passes and 42
native OP/AC comparisons pass (20 broader prerequisite skips). GroundBinding
Stryker: 76 killed / 3 survived / 1 uncovered / 3 compile errors / 7 filtered. Coverage limitations
and unqualified ground contexts remain explicit. Original ground corpus replay
and a new full census are pending; keep the 928/81/21/9 baseline historical.

Next: original-ground replay, then explicit initial-OP Newton policy and original
BJT waveform qualification, keeping LU refinement failures separate. The public
BJT diagnosis still shows initial source recovery and later LU refusal; faer warm
transient completes. An isolated native breakpoint-clock experiment fixes the
analytical sine interpolation discrepancy, but production-oracle integration needs
isolation/budget/invariance tests before use. Continue shared-control, model-family,
XSPICE and resource work under the issue plan; do not claim all are complete.

Preserve canonical main's seven unknown sheet-resistor/documentation files. No CI.

# Previous handoff — November 3 full requested-analysis census

User authorized measurement/prioritization steps 1–2 only. Read
docs/requested-corpus-fc5db25.md and evidence/requested-fc5db25.json first.
Results checklist: https://github.com/jeffadickson/Spice/issues/34.
The complete 928-input immutable fc5db25 census took 957.417 seconds, provenance
valid: 916 syntax accepted, 81 physically prepared, 21 original requested
executions, 9 ngspice agreements. Four original BJT transient executions still
fail Newton; 12 completed comparisons remain unqualified. No simulator feature
was changed. Raw artifacts: E:/Artifacts/Spice-census-20261103T191728Z.
Source checkout: C:/dev/spice-census-fc5db25. Keep both immutable; bulk stays on E:.

The bounded readiness ranking observes 218 MOS-profile, 206 active-XSPICE,
180 options-policy, 116 BJT-profile and 71 diode-profile roots; groups overlap.
89 graphs are incomplete and 22 observation lists truncated. These are not
predicted unlocks. Ground normalization and original BJT initialization remain
near-executable follow-ups; analysis/directive semantics and explicitly named
model profiles are shared work. Do not restart old iteration quotas or claim
full compatibility. Reporting helper tests/coverage/mutations are separate from
simulator qualification. Preserve the seven unknown canonical-main sheet-resistor
files listed in the older handoff; no CI was dispatched.

# Previous handoff — November 3 overnight recovery

Read docs/overnight-recovery-results.md and docs/overnight-recovery-plan.md first.
This section supersedes older next-step directions below. Preserve the active M1
objective and the seven unknown canonical-main sheet-resistor/documentation files.

All new bulk artifacts are under E:/Artifacts/Spice-fix-20261103T140559Z.
Three targeted Rust survivors are caught by new boundary/independent-physics
regressions. Physical E work roots, real fixture preflight, shared cancellation
and shared absolute parent/child deadlines fix the Windows campaign failures.
No registry/global build-root migration or existing artifact removal occurred.

The preflight exposed a reversed-switch Newton failure. Final globalization uses
frozen dimensional row merit while linear voltage constraints are infeasible,
then legacy descent after feasibility; strict final tolerances, iteration budgets
and mandatory final Gmin removal are unchanged. The rejected unconditional-merit
prototype regressed PNP Gmin recovery and remains recorded, not hidden.

Final actual checks: 532 Rust passed/2 explicitly ignored; 479 frontend/native
oracle tests passed/9 external-prerequisite skips; original NPN/PNP source/Gmin
recovery passes with eight-correction stages on LU/faer. Final engine42835c20...
agrees with ngspice47+ and the analytical minimized switch voltage/current.
Scoped coverage and mutation reports retain compiler-invalid/filtered/unattempted
candidates and unavailable stable-Rust branch maps. Do not claim full mutation
closure from the three-survivor replay or narrow Stryker proof.

Run outcomes: issue30 original failed night; issue31 failed switch-property
preflight; issue32 partial outer-deadline run; issue33 final clean property-only
preflight. The last returned normally at its effective time budget: 44 completed
batches/101376 completed requested cases, no pending batch or recorded numerical
failure. This is bounded evidence, not a full overnight or production qualification.
The previously pinned8ecc0ab soak does not qualify current main. Keep CI off and
raw artifacts local; use existing results-branch policy for authorized remote runs.

---
# Latest handoff — five-area compatibility checkpoint, November 3

This section supersedes capability counts and next-step directions in the older
historical checkpoints below. Read docs/corpus-compatibility-implementation-plan.md
and evidence/five-area-integrated-verification.json. Generated preparation now
connects F/H, active globals, AM/SFFM, scoped constant/sheet R, affine B, analog
XSPICE gain/summer and bounded D/Q/M models to original requested OP/DC/AC/TRAN.
The diode and bounded BJT/MOS1 profiles include actual storage; intrinsic MOS
Meyer charge, broad Gummel–Poon and arbitrary control/event programs remain gaps.
Explicit unsupported parameter contracts remain intentional.

Product checkpoint f64edbd: full Rust521 passed/2ignored, frontend465 passed/
10skipped plus one previously skipped original-control test passed separately,
syntax433 passed/1exFAT symlink skip. Component coverage/mutations/property seeds
and limitations are retained; do not describe outer bridge coverage as complete
captured-helper coverage. Supplemental stop-grid replay passed8tests with native.

Read docs/requested-corpus-20261103.md and issues27/28: the first full928 requested
campaign executed18 and agreed4; its separate identity-fixed18cohort agreed7 and
retained11 numerical discrepancies. These are different analysis scopes from
older selectedOP counts. Ten stateless sine/gain failures are diagnosed oracle
interpolation effects; primary statuses remain unchanged. One RC-ramp BE accuracy
gap remains. The supplemental stop-grid POC changes native internal step history
and does not qualify arbitrary charged/nonlinear comparisons.

The final frozen full928 campaign at f64edbd completed834.140seconds with matching provenance:85prepared,23completed requested executions and9native agreements;14unqualified comparisons and4additional Newton-failed amplifier transients remain. Read issue29 and evidence/requested-final-f64edbd.json. Subsequentadd9c12corrects two accepted floating-GND circuits by explicit unsupported_ground_alias refusal; both original files replayed with zero executed operations. The full23/9counts remain historical before this guard. Fullfrontend now479passed/9unavailable skips, with8stopgrid tests included. See evidence/ground-alias-admission.json. CurrentStrictDoc45documents/394IDs/369parents and Sphinx/APIbuild passed. Reproduce original amplifier failure separation with scripts/Diagnose-BjtInitialization.cs and docs/bjt-corpus-initialization.md: source50 OP recovers, LU later fails residual, explicit faer warmstart completes200steps.25calls freshly replayed; no new native-agreement claim. Its raw evidence is under
E:\Artifacts\Spice-compatibility-20261103T043926Z\requested-final-f64edbd.
Read its actual summary/provenance before reporting results. Running or exhausted
work is not a passing run. Use scripts/Run-RequestedDeck.cs for bounded standalone original-deck execution; see docs/requested-deck-runner.md. The earlier23:00–06:00 soak stays pinned at8ecc0ab;
do not retarget or confuse it with new-feature qualification. Preserve canonical
main's seven unknown sheet-resistor/documentation files. No CI dispatch, GPU,
Linux or production qualification is implied. Bulk artifacts stay on E:.

---
# Current handoff — November2 five-checkpoint simulation work

Read AGENTS.md, docs/implementation-plan.sdoc, architecture.sdoc,
development-standards.sdoc, git status/history and the named result evidence.
Active objective remains convergence hardening, direct sparse assembly/CPU
provider qualification, bounded model-contract expansion and named ngspice
corpus/oracle growth with StrictDoc traceability. Prioritize real simulation
progress over mutation-score detours. Syntax acceptance is not simulation support.

Approved next-five plan: docs/next-five-execution-plan.md. Checkpoints1–4 pushed:
-86d193d original928-input readiness census:38solves/37native matches/10AC.
-2fb0699 waveform slice:51solves/50native matches/14selected AC files.
-5ac67e5 independent third reference:36agreeing OP files (12withAC),13unavailable,
 1parameter associativity discrepancy. Named bug883 separately agrees in three-way
 OP/AC. Reference-only long-IL-branch patch is explicit; no production dependency.
-9a434d0 named transient/current comparisons:3of4 fixtures agree across all three;
 delayed phaseSIN retains a1V/1mA SpiceSharp discrepancy.58checks/54boundpasses/
 4discrepancies; control-load analytical KCL and step refinement are explicit.

Read docs/corpus-waveform-results.md, third-reference-results.md,
transient-current-results.md and their evidence JSON. Frozen928 inventory has
8pinned exclusions,30resource refusals,839lowering refusals and1solved zero-port
case lacking root observables. No complete original control/sweep programs,
whole-corpus transient, fullSPICE/GPU/production qualification is claimed.

Checkpoint5 preflight: docs/verified-soak-window.md and
 evidence/verified-soak-preflight.json.16Pester contracts passed, including shared
actual-worker locking, outer bootstrap deadline and post-dispatch reporting
failure cleanup; six clock contracts;18Proptest methods at256requested cases,
seed88320261103. Latest full frontend142passed; syntax406passed/1exFAT skip;
Rust full482passed before the additional2property methods. StrictDoc21documents/
342IDs/331parents. Sphinx/API documentation builds with warnings as errors.
Actual overnight420-minute completion remains pending for authorized11pm–6am
Pacific window. Resolve scheduler metadata and ignored work/verified-soak-active.json;
read real E: summary, mutation logs, source hashes, actual duration and replay seeds.
Scheduled/startup status is never a completed run. Preserve any active campaign.

Use PowerShell/C#/F#, small verified commits/pushes, E: bulk artifacts, no CI.
Preserve main's seven unrelated sheet-resistor WIP paths. Do not reset/discard them.
Next evidence review should distinguish third-reference defects/unavailable inputs,
actual simulator gaps, explicit skips and budget exhaustion. Prioritize recurring
XSPICE/model-family/physical-option/resource blockers from readiness reports.

# Archived checkpoint notes (historical; counts superseded above)
## November 2 PSpice VSWITCH bug883 implementation

Smooth bounded S/VSWITCH now lowers through generated model binding and retained
lexical parameter snapshots to Rust DC/Newton and sparse AC. Read
`docs/pspice-switch-results.md`, `docs/pspice-switch-plan.md`, requirements
SEM-VSWITCH-001/002 and `evidence/pspice-switch-results.json` for exact scope.
Original named two-file bug883 reproducer is under compat/ngspice; expected
DC OUT0.05V and AC gain0.5+j0. Control-input AC derivative is also qualified.
High-impedance control differs from ngspice default1TOhm input loading; only
ideal-control-source output-voltage comparisons are qualified. No hysteretic SW,
general XSPICE, temperature/noise or broad transient qualification is claimed.
Configured initial-state checking now uses complete nonlinear residuals before
observers, fixing a missing-device-current hazard found in static review.
CLI selected-static-op is accepted; selected-linear-op remains a legacy alias.
No original928-row census rerun: historical35 DC solves/34 native matches/7 AC
files remain historical counts. SpiceSharp third-reference switch run is pending.
Do not launch more mutation-score work in preference to simulation progress.
Preserve unrelated main sheet-resistor WIP and keep bulk artifacts on E:.

## November 2 runtime readiness checkpoint

Pending full corpus rerun: linear E/G generated metadata now lowers through the
public Vcvs/Vccs wire types; CircuitReadiness reports multiple known structural
blockers with explicit incomplete/truncated/nonexhaustive flags. Read
`docs/runtime-readiness-controls-plan.md` and
`evidence/runtime-readiness-checkpoint.json` before claiming corpus growth.
Last completed corpus counts remain35 DC solves/34 native matches/7 selected AC.
Next: full corpus readiness census, controlled-source AC comparisons, model
families; bug883 PSpice VSWITCH is an important named end-to-end milestone.
SpiceSharp third-reference recurring integration remains pending. Preserve main's
unrelated sheet-resistor WIP. No new soak has been started by this checkpoint.

# Current continuation — November 2 corpus runtime priority

User priority: make more corpus files simulate; do not substitute mutation-score
work for runtime implementation. Read docs/corpus-source-execution-results.md,
evidence/corpus-sources-results.json and issue#21.
35 files solve selected DC on LU/Faer (up17),34 match native ngspice,1zero-port
has no root reference.29upstream paths+6repo examples;30distinct root hashes.
Seven of these also match selected1/100/1000Hz AC probes (138complex checks).
Generated DC/AC source clauses, explicit all-source AC replacements and qualified
acct/noacct/noinit reporting flags now feed retained Rust solvers. StrictLower
unchanged. No original control/sweep/transient/fullSPICE qualification.
928-row final census:34compared,1no-root,855lower refused,30resource refused,
8exclusions; no observed discrepancy/unfinished inputs.482.NET tests pass,1exFAT
skip. Coverage incomplete886/898lines98.6%,1074/1220branches88%; captured locals,
CLI coordinators and fresh native coverage unavailable. No new mutation/soak.
StrictDoc21docs/332IDs/320parents; SEM-SOURCE/REPORT-OPTIONS/ACPROBE remainDraft.
Raw artifacts E:/Artifacts/Spice-corpus-sources-20261102T152846Z.
Next runtime gaps: controlled/model families, waveform/transient execution and
explicit physical-option/global-node semantics. Continue native comparisons and
report unique solved/compared file counts. Preserve unrelated main sheet-resistor
WIP. Older checkpoint notes follow.
# Current continuation — November 2 Rust survivor follow-up

Read docs/rust-survivors-20261102.md and evidence/rust-survivors-20261102*.json.
Original overnight shard10/16 cohort:17 Rust survivors replayed;16 killed and
one raw AC guard survivor retained as conditional stable-InvalidInput equivalence,
not a formal proof. Two separately tracked importer time-grid field deletions
also killed. No invalid/timeouts/unattempted in this scoped replay; the original
whole shard's71 invalid and51 unattempted candidates remain unavailable evidence.
Production numerical/parser behavior unchanged; new independent tests cover
branch-current units, inclusive AC residual bound, BE intervals, VCVS/audit merge,
validation operands, window knots, tree node budget, log/interpolation endpoints,
PWL initialization, Newton defaults/identity and nominal-source negative times.
Final Rust regression475 passed/1 ignored endurance batch. Clippy -Dwarnings,
owned rustfmt, StrictDoc21 docs/329 IDs/317 parents, and5 paired ngspice fixtures
pass. Focused integration coverage1989/6142 lines32.38%; branch/private-unit/full
suite coverage unavailable. Proptest seed2026110201;256 cases per property in
regression/coverage,128 in mutation replay. Raw evidence E:/Artifacts/Spice-rust-survivors-20261102T142355Z.
Source/test checkpoint79caf69. Preserve unrelated main sheet-resistor WIP.
Next actual simulation work remains source DC/AC excitation profiles, selected
linear AC/transient and bounded models via generated frontend plus native oracles.
The17-file selected-DC frontend census is unchanged. No new long soak, .NET
mutation, Linux/GPU/NativeAOT/full-SPICE qualification. Earlier notes follow.
# Current continuation — actual frontend execution, November 1 Pacific

Read docs/frontend-corpus-simulation-results.md and evidence/frontend-execution-*.
Generated frontend now executes17 files on both Rust LU/Faer:13 ngspice sample
paths +4 repository examples,14 distinct root-byte hashes.16 independently match
native root voltages (96 provider/node checks); one zero-port file solves but has
no exposed root reference and remains unqualified. This is selected static DC,
NOT execution of original control/AC/transient programs.17 is not a direct update
to the old numerical importer's separate3-file comparison cohort.
OperatingPointSelection.Select explicitly prepares ideal R/C/L and constant V/I,
records all omissions with scope/range/reason and refuses unqualified directives
including globally physical effects in unused bodies. Strict Lower remains R/V/I.
Harness Run-FrontendCorpus.cs accepts an explicit profile/admission budget, hashes
actual source/assemblies/inputs, never executes original controls, and compares
expanded original source to typed requests. Native17-digit print fixes echo6-digit
rounding; zero root observables are unavailable, not mismatch. Bad provider data
are retained per backend; six synthetic fault modes never qualify Rust.
Final928-row census:16 compared,1 no-root-reference,873 lower refused,30 resource
refused,8 prior exclusions; no unfinished inputs or observed discrepancies.
Next:source DC/AC excitation profiles, selected linear AC/transient through this
path, then bounded model families using actual failures/ngspice oracles. Avoid
another grammar-only campaign unless a concrete execution case requires it.
406 Syntax +57 Frontend tests pass,1 exFAT skip. FsCheck907/908,20261101 each128
cases. StrictDoc328 IDs/316 parents and Sphinx pass. Coverage incomplete (captured
functions omitted); file-app coverage unavailable. Stryker initial22 kills/2survive,
zero-L guard replay catches89 (4kills);75 remains conditional equivalent under
internal Supported iff Value invariant, not formal proof.13compile errors remain.
All bulk artifacts E:/Artifacts/Spice-frontend-simulation-20261102T025251Z.
Preserve unrelated main sheet-resistor WIP. No CI,soak,new Rust build,GPU/Linux,
NativeAOT,full SPICE or production qualification. Older notes follow.

# Current continuation — November 1, 2026 Pacific

TABLE and explicit numerical-count checkpoint: read docs/table-syntax-results.md
and evidence/table-*.json. Contextual generated E/G TABLE recognition now supports
native coordinate separators, including MCP6041 wrappers. Syntax gate920/920;
resources890/920 (up11), vendor recognition13/14. TL072 terminal DOS EOF remains
inferred Draft PRS-EOF-001. TABLE adds no interpolation or model runtime.
Fresh numerical importer corpus:3/910 execute selected analyses;1 compared pass,
2 partial,666 unsupported,230 import rejected,11 input/resource refused. No
unfinished inputs or observed numeric mismatches; issue#18. Whole-corpus execution
through the generated frontend remains UNMEASURED. Next numerical integration must
measure that path instead of re-reading accepted decks through the old importer.
Repeat numerical matrix and named ngspice checks at each completed gap checkpoint;
lead with unique file counts and separate syntax/resource/binding/fixture metrics.
Named DC4 fixtures/12 comparisons/24 solves and repeated benchmark5 cases pass;
native TABLE10/10 values match. Debug process timings are not release rankings.
Delivery536 tests pass,1 exFAT skip; StrictDoc325 IDs/313 parents and Sphinx pass.
Coverage remains incomplete: captured functions/callbacks omitted; benchmark CLI
entrypoints have zero collector coverage despite executed CLI runs. Selected
Standard observer mutations3 killed,683 compile errors,1056 ignored; earlier
strict-grammar snapshot, byte-identical observer, no grammar/ATN mutation closure.
All bulk artifacts E:/Artifacts/Spice-table-20261102T015724Z; preserve unrelated
main sheet-resistor work. No CI, soak, full SPICE/GPU/Linux/production claim.

## Historical checkpoint notes

Older next-step/count statements below are superseded where the current checkpoint differs.

Semantic corpus results/fix checklist: https://github.com/jeffadickson/Spice/issues/14
Latest semantic frontend checkpoint: read docs/semantic-frontend.md,
docs/semantic-frontend-results.md and evidence/semantic-frontend-verification.json.
Instance/port binding, bounded parameter environments and opt-in include/library
resolution are implemented as separate operations; no Rust importer replacement,
topology flattening or model/device-value lowering. All920 required valid inputs
parse across928 inventory inputs,4 explicit legacy replays and8 exclusions.
Observed reference counts:76632 total,3220 bound,73070 deferred,264 unsupported,
48 missing,30 invalid. These include unused definitions and are not active solves.
Root parameter profiles:35 evaluated,232 deferred,7 unsupported,646 no observations.
Next: resource-backed bulk rebinding, then the supported typed Rust bridge and
named primitive-equivalence oracles. SEM-BIND/PARAM/RESOURCE-001 remain Draft.
339 tests pass,1 exFAT link-test skip; handwritten line739/750 and branch883/1016.
14 named ngspice checks pass; StrictDoc315 IDs and Sphinx358 XML entries pass.
Stryker snapshots retain survivors/uncovered/invalid/ignored outcomes; no broad
mutation closure. Raw artifacts and all new build/temp/report outputs on E:.
Keep source worktrees on their existing filesystem; do not assume NTFS on exFAT.
Preserve unrelated sheet-resistor work; no CI or new soak. Full SPICE, Linux,
NativeAOT, GPU and production qualification remain unavailable.
Latest native survivor follow-up: see docs/rust-survivors-20261101.md and
evidence/rust-survivors-20261101.json. The November 1 fourteen-mutant cohort
now has 13 actual kills and one retained raw survivor, reviewed equivalent only
to the stable measurement InvalidInput/no-extrapolation contract (context text
and scans differ). Tests changed; production behavior did not. Final Windows
MSVC regression: 459 passed, one explicitly ignored endurance batch; proptest
seed 2026110101, requested cases 256. Focused line coverage 1071/6211 (17.24%),
branch coverage unavailable. StrictDoc: 19 documents, 312 IDs, 300 parents.
Original 99 unviable and 19 unattempted candidates remain unavailable evidence.
No whole-shard score, Linux/.NET/GPU/production qualification or new soak is
claimed. Preserve unrelated sheet-resistor work and engineering-docs evidence.
Latest declaration-catalog checkpoint: read docs/semantic-frontend-plan.md,
docs/declaration-catalog.md and evidence/declaration-catalog.json. All 916
required inputs exported catalogs; 903 have unambiguous observed definitions
and 13 retain conservative duplicate-definition ambiguity. There are 30070
scopes, 29154 subcircuits, 1591 models, 578 scope parameters, 17817 assigned
model parameters, 293 unresolved resources and 189 deferred contexts; 31323
self-lookups had zero inconsistencies. These are not instantiated topology,
parameter values, bound references or simulation support.
DeclarationCatalog provides immutable source-located metadata and nearest-scope
lookup. Parameter candidates remain ordered syntax. Resource/condition deferral
is globally conservative, not a qualified ngspice visibility policy. SEM-CAT-001
and SEM-CAT-002 remain Draft. See declaration-catalog-verification.json and the
mutation ledger for actual verification and remaining gaps.
Next: explicit typed X-call/model-aware instance headers and bounded reference/
port binding with named ngspice fixtures, before expression evaluation, resource
loading or numerical/model expansion. Rust and drop-in solvers remain retained.
Preserve unrelated sheet-resistor work and engineering-docs evidence; no CI or
new soak. Check source/history and scoped hashes before claiming qualification.
Latest capability-inventory checkpoint: read docs/capability-inventory.md,
docs/capability-inventory-results.md and evidence/capability-inventory.json.
The opt-in generated-tree observer inventories all 916 declared valid inputs
from the 924-row scope, with eight hash-pinned exclusions and explicit legacy
replay; 3618 feature kinds are observations, not execution support. Source and
binary identities remain in the bounded report. Registry assessments pin the
committed bc48c64 baseline, excluding unrelated sheet-resistor edits.
Next implementation priority is typed/source-located semantic binding and
parameter/subcircuit elaboration with an explicit external-resource policy,
then representative model/LEVEL/parameter profiles. Includes are not expanded,
control bodies and quoted languages remain opaque, and no numerical model was
added. The new assessment SVG is a baseline, separate from numerical burndowns.
See capability-inventory-verification.json and capability-inventory-mutations.json
for actual tests, scopes, coverage, replay outcomes and remaining mutation gaps.
Preserve unrelated sheet-resistor work and engineering-docs evidence. No CI,
new soak, Linux, GPU, NativeAOT or full SPICE qualification is authorized by this
inventory checkpoint. Check actual git history/status before continuing.
Latest authorized parser-only work: read docs/parser-only-results.md,
docs/parser-only-plan.md, docs/parser-grammar-inventory.md and
evidence/parser-only-corpus.json. Compared ngspice, XDM C++ and SpiceSharpParser C#;
selected pinned ANTLR 4.13.1 generated C# lexer/parser. Rust and solver adapters
are retained. Production numerical importer is not replaced. Syntax parsing never
loads includes, resolves models, invokes solvers or executes control commands.
Final checkpoint campaign: 924/924 attempted (910 upstream plus 14 repository),
493 structurally accepted (479 upstream plus all 14 repository), 181 explicit gaps,
231 current-grammar rejections, seven resource refusals, eight timeouts, four UTF-8
refusals. No numerical support/conformance follows from structural acceptance.
Previous replay had 494 accepted; the final 3-second profile timed out on one
previously accepted input and four deep inputs before their resource checks.
Input/source/DLL hashes and actual corpus revision are retained; tested source
base is 054c3ee plus scoped uncommitted runner bytes. See current Git history for
the final publication checkpoint rather than treating the base as the entire tree.
Sixty tests passed; FsCheck generated 128 valid / 512 malformed cases with replay
192,20261031 / 362,20261031. Handwritten coverage 107/107 lines, 83/90 branches;
generated 2066/2983 lines, 303/454 branches. CLI coverage is separate.
Broad Stryker: 123 killed, 34 survived, three uncovered, one timeout, 28 compile
errors, six ignored. Focused stronger guard replay killed four of five selected
mutants; retain separate scopes. Ledger leaves 33 survivors, two uncovered and
one timeout open; do not call these all passing or dismiss them as equivalent.
StrictDoc intended snapshot: 16 documents / 299 IDs / 287 parents; Sphinx passed.
PRS-001..004 remain Draft. Unrelated sheet-resistor draft and artifacts remain
local/unqualified and must not be swept into parser commits.
Next grammar priorities: XSPICE percent-typed ports/A devices, identifiers,
directive/source expression families and P/Y/U/N device productions. Adjudicate
grammar rejections before calling upstream samples malformed. Expand the bounded
worker profile deliberately when investigating unavailable evidence. Normal
scripts/Test.ps1 includes syntax tests; -SyntaxOnly avoids numerical execution,
and -SyntaxCorpus opts into the upstream sample campaign. Java 11+ is required
for regeneration; scripts/Initialize-SyntaxParser.ps1 verifies the generator.
No fresh Rust numerical, Linux, GPU, NativeAOT or performance qualification.
GitHub's push workflow was found active; use [skip ci] checkpoint messages to
honor the instruction not to dispatch CI. Do not change CI settings or restart
historical iteration quotas. Raw logs/decks/binaries remain local.

Previous user-directed reuse assessment: read docs/assessments/spicesharp-evaluation.html
and docs/spicesharp-evaluation.md. Canonical guidance and project AGENTS now require
reuse-before-build evidence. The user explicitly retains Rust and drop-in solvers;
no production migration or parser replacement was authorized by this assessment.
SpiceSharp 3.2.3 / parser 3.4.1 trial: 488/910 structurally accepted with processors
disabled; nine owned numerical groups have seven analytical passes and two retained
disagreements. Direct API confirms correct RL complex current; parser IR export is
wrong for that case. Diode drift is explained by legacy constants, not silently
accepted under the original bounds. BSIM4 level 54 rejects. Engine has June 2026
maintenance but October 2024 engine release; parser has October 2026 documentation
activity and July 2026 release. See exact snapshots/provenance, not timeless claims.
Next priority is grammar/AST/elaboration plus selective reuse/reference integration,
not more string-card exceptions. Uncommitted sheet-model work remains preserved and
unqualified. No fresh Rust/GPU/Linux/NativeAOT/performance or upstream mutation proof.
Ordered follow-up checkpoint: rollback reverified (78efbe2), V/L/E/H MNA-current
comparisons implemented (c33de35), optional transient syntax/default-stop mutation
gap and UIC classification corrected (cfba1ce). Read docs/corpus-followup-contracts.md,
evidence/ordered-followup-review.md, analysis-cards-verification.json and
resistor-model-verification.json. NGC-CORPUS-008, NGC-037 and NGC-038 remain Draft.
The new named R family accepts only positive constant R=; geometry, temperature,
noise, multiplicity and semiconductor families remain unsupported. Model inventory
counts overlap: NMOS 91 decks, PMOS 82, NPN 77, VDMOS 50. Minimize LEVEL/parameter
profiles before selecting the next semiconductor implementation.
Final corpus run 20261031T055611Z-019f8631 / issue #10: one full selected-profile
pass, two partial, 666 unsupported, 230 import-rejected, 11 input/resource rejected.
909 remain; v4 is a separate comparison scope. Intermediate issue #9 is preserved;
12 UIC cases are now correctly Unsupported rather than malformed scalar input.
Full regression before final UIC diagnostic correction: 440 passed, one ignored.
Final correction: seven parser checks and 95 managed checks passed; final clippy,
StrictDoc (289 IDs) and Sphinx passed. Scoped coverage and exact native mutation
replays are linked in the evidence; no native Rust branch or fresh Linux result.
Current user authorizes normal checkpoint pushes; no CI dispatch/new soak.
Raw artifacts remain local. This does not establish full SPICE/model qualification.
Latest parser checkpoint supersedes the NGC-034 pending note below. NGC-034/035/036
are implemented with bounded tests; remain Draft rather than broad acceptance.
Read docs/ngspice-source-metadata.md and evidence/ngspice-source-metadata-verification.json.
Corrected release suite: 434 passed, one ignored; managed 89 passed. Initial
2mA regression and interrupted debug attempts are preserved honestly. Exact scalar
division replay killed after an initial compiler failure. Corpus issue #8 records
one pass, two partial, 694 unsupported, 202 rejected, 11 resource/input rejected.
No increase in full-pass count. Prioritize shared model/directive/source grammar
blockers using per-deck diagnostics; retain fail-closed behavior and add StrictDoc
requirements for newly discovered missing behavior. Push completed checkpoints;
CI remains undispatched. Raw artifacts local; no full SPICE/GPU/Linux qualification.
Current source-current checkpoint: NGC-CORPUS-005/006/007 and NGC-034 are
recorded in ngspice-compatibility.sdoc. Read corpus-preflight-verification.json,
corpus-current-verification.json and corpus-current-mutation-replay.json.
Preflight CS0165 is reproduced and fixed; the three selected native mutations
are killed. The 378-identity Runner rollback is gone. 104 other CompileError
statuses remain distinct; three exact examples independently reproduce ordinary
C# type/pattern failures. Do not report them as kills or a blanket remaining bug.
Current profile v3 compares node voltages and independent voltage-source currents
with units and dimensional bounds, including exact source#branch aliases.
Issue #6 records one profile pass, two partial, 693 unsupported, 203 rejected,
11 resource/encoding-rejected (909 remaining). res_simple matches all seven
-100 microampere points on both CPU providers. Broader currents remain unqualified.
The 86-test managed suite passes; 57 corpus tests plus an eight-row offline CLI
matrix supply scoped coverage. Four real-oracle facts explicitly skip if tools
are absent. Current-scope mutation identities compose 83 original kills plus
seven new replay kills, five conditional survivors and two uncovered overflow
guards; do not invent a combined whole-run score or close older scopes.
NGC-034 remains unimplemented at this checkpoint; it is the next bounded source
syntax gap. User authorized pushing completed Spice checkpoints in this task.
CI remains undispatched, raw artifacts local, and no full SPICE/GPU/production,
fresh Linux or full-soak qualification is claimed.

Latest bounded checkpoint: 427 Rust tests pass (one ignored), 75 managed tests pass;
StrictDoc parses 280 IDs. Final Reference mutation scope: 46 killed, two conditional
survivors, one liveness timeout; separate scope from the 74-killed policy replay.
Final corpus policy v2: one node-voltage profile pass, two partial, 693 unsupported,
203 import-rejected, 11 resource/encoding rejected; 909 remain. Issue #5 contains
the updated priorities and new policy baseline. Current requirements stay Draft.

Current corpus common-cause follow-up: read docs/corpus-common-failure-priorities.md,
evidence/corpus-common-causes.json and evidence/corpus-common-mutation-replay.json.
The focused policy replay catches 34/36 prior survivors and all three uncovered
mutants; two survivors retain conditional equivalence assumptions, not proof.
378 Stryker SafeMode compile errors remain unavailable evidence outside this
selection. Rust scalar mutation replay catches two arithmetic mutants; ten
constructor replacements are unviable. Prior broader mutation cohorts stay open.
Bounded s/Hz scalar decorations (NGC-033) advance first diagnostics for 129 of
910 tracked decks in the scalar-only run, exposing deeper blockers. The next
transient endpoint fix (NGC-CORPUS-004) uses an explicit four-ULP bound and policy
v2, with separate history series. Read the finalized run evidence for actual
pass/failure counts rather than inferring original-deck support from imports.
No new full soak, Linux execution, CI dispatch or source/main push is implied.
Raw logs and upstream deck bodies remain local; default corpus invocations publish
one results issue each. Preserve all earlier failure runs and policy histories.

Current handoff: inspect the actual git status/history and
`docs/five-area-completion-plan.md` before continuing. The five bounded feature
checkpoints and their exact source/verification limits are in
`evidence/five-area-*.json`; use those newer reports over the historical managed
counts below. The execution ledger is local `work/five-area/progress.md`; raw
logs remain local. No full SPICE, GPU, universal convergence, complete mutation
coverage or production qualification is claimed. Preserve unknown work and the
repository's existing CI policy. Task-specific push/upload permission must be
checked against the current user request.

Historical handoff follows.
Latest October 30 managed follow-up: read evidence/managed-20261030-review.md and
its stable 19-outcome manifest before proceeding. Final Windows Stryker: 202
candidates, 181 killed, three survivors, three timeouts, one compile error,
one uncovered, 13 ignored. Focused Linux replay kills all four selected cleanup
mutations, including the exit-wait deletion that survives Windows. Across both
scopes, eight of the original ten survivors and three original timeouts are caught.
Current 80-test suite passes Windows/Linux. Coverage: client 171/179 lines,
112/114 branches; synthetic fixture Windows 54/56 lines, 48/50 branches.
Open: three deliberate liveness timeouts, interactive Windows console evidence,
conditional decode-only BOM equivalence, defensive startup-null branch, and
pre-ack startup-fault fixture cleanup qualification. Compile errors are not kills.
Source guard changed equivalently; original compile-error identities are not
relabeled killed. No full soak, push or CI dispatch occurred. Older counts below
are historical. Keep the existing scheduled campaign/review and broader M1 scope.
October 30 follow-up: see evidence/soak-20261030-fixes-review.md before continuing.
The historical fd34c53 six-hour soak completed; current finite fixes add bounded
CSC liveness evidence, independent waveform checks, exact Rust selector support,
managed mutation guard initialization, and inherited-pipe/owned-worker cleanup.
Final managed replay: 201 generated, 169 killed, 10 survived, six timeout, two
compile error, one uncovered, 13 ignored. Retain the outstanding error-envelope,
lifecycle and diagnostic-contract gaps; do not report all mutants resolved.
A full-duration run on this new checkpoint is still pending. No push or CI was
authorized for this follow-up. Older counts below retain historical scope.
# Spice qualification handoff — survivor triage after completed campaign

October 29 follow-up: read evidence/overnight-20261029-review.md and the stable
24-survivor inventory first. Source/test checkpoint 3e6d8f0 adds 17 tests: 22
original identities are caught across recorded GNU/MSVC replay scopes; one
defensive ID guard is masked downstream and one pulse guard is conditionally
equivalent. Both platforms passed 396 tests with one ignore. Coverage remains
qualified by LLVM mapping warnings. Managed EOF timeout/Stryker rollback remain
open. The coverage fix from origin/main was merged locally; no push/CI dispatch
was performed. A new five-hour run of this test checkpoint is still pending.

October 28 follow-up: read evidence/overnight-20261028-review.md and its linked
native replay/source-hash evidence first. Of the new 22 Rust survivors, 20 are
caught and two retain conditional-equivalence dispositions. Managed EOF mutation
182 is killed in isolation but still times out in the full suite; Stryker's
103 SafeMode compile errors and the adaptive LLVM mapping discrepancy remain
explicit verification gaps. This work does not restart the completed quota.

The October 27 follow-up addresses overnight results; it does not restart the
completed iteration quota below. Read evidence/overnight-survivor-triage.json,
evidence/overnight-managed-survivor-triage.json and the triage evidence reports.
Stable IDs retain original source/run identity and actual replay outcomes.
Resource failures and unattempted work require replay; they are not kills.
Raw artifacts remain in ignored work/. No new full overnight run or source push
is implied by the follow-up. Preserve the existing scheduled campaign and review.

Follow-up source checkpoints are d77bd6d (campaign/publication controls) and
216859d (nonlinear initialization solve accounting plus 22 regression tests).
The original 35-survivor cohort now has 31 caught and four retained conditional
equivalents; two supplemental importer mutations are caught by existing tests.
Read evidence/overnight-survivor-review.md and evidence/triage-survivor-replay.json
for exact scopes, hashes, interrupted work and limitations. Use the current-name
selection in docs/mutation-frameworks.md; historical subsets have different scope
or locations. Reopen equivalence dispositions when source/preconditions change.
The next scheduled campaign must supply fresh full-duration confirmation.

The user-authorized five-area campaign is complete under the documented 100+1
interpretation: repository iterations 335–434 plus final review/fixes 435. Read
AGENTS.md, docs/implementation-plan.sdoc, docs/architecture.sdoc,
docs/development-standards.sdoc, docs/qualification-campaign.md, current Git state
and evidence/final-435-review.md before new changes. Do not restart the completed
quota or infer full M1 closure from this finite campaign.

The active engineering objective remains convergence hardening, direct sparse
assembly/CPU-provider qualification, bounded model contracts and selected ngspice
corpus/oracle growth. Use PowerShell and C#/F#, small verified commits, StrictDoc
stable IDs/traceability, meaningful mutation/property/malformed-input checks and
honest coverage. Preserve unknown local work. GitHub CI remains undispatched.
Future push/iteration cadence must follow the new task rather than replaying this
completed request. The existing Spice results-branch workflow remains authorized
only within its documented scope; raw artifacts stay local.

Implemented finite slices:

- Source/Gmin continuation validates nested policies, finite scales, correction
  shapes, terminal failures and representable progress; staged Gmin always ends
  with the unregularized physical solve. Preserve the tight bridge counterexample.
- Direct canonical CSC AC/linear BE/trapezoidal, genuine complex excitation,
  independent residuals, owned faer real factors and exact-step cache. Prepared
  complex reuse and general rank qualification remain open; dense references and
  nonlinear Newton retain the bounded reference path.
- Explicit diode_with_capacitance composes Shockley conduction with positive
  constant Q=C*V. Independent derivatives, history/domain/unit/audit, generated,
  composition and named ngspice checks exist. i_conduction(id) excludes displacement.
  No depletion/transport/series or general temperature-scaled IS is implemented.
- The ngspice importer now preserves DC bias independently of AC excitation and
  assigns zero AC drive to DC-only sources. CJO/CJ0 requires explicit M=0 and
  zero supported RS/TT. Original diode AC/transient oracles retain nominal
  temperature, interpolation/rounding/BE bounds; UIC importer support is not implied.
- Typed C# profile/phasors preserve legacy diode shape and Ac constructor and
  deconstruction signatures. Core serialization uses explicit generated metadata;
  trimming/AOT analyzers pass and a Windows x64 TypedCharge native publish/run
  asserts independent equations. Whole-SDK/Linux AOT remains unqualified.

Final measured evidence:

- 345 Rust tests, 29 managed conformance checks, 70 Windows and 70 Linux xUnit cases.
- Proptest: 16 properties at 4096 requested cases each, 65536 total requested;
  default seed 0x5350494345333535, replay/shrink work counted separately.
- Owned Rust lines 5342/5783 (92.37%); native branches unavailable. All 77 LLVM
  warnings match five attributed dependency symbols, no owned/unclassified symbols.
- Owned client Coverlet: 166/174 lines, 109/112 branches. Helper/vendor scopes are
  separate. Coverage alone is not correctness or qualification.
- Final Stryker: 200 candidates, 88 caught, one survived, one timeout, 103 compile
  errors, seven ignored. The BOM-flag survivor is likely equivalent for decoding
  only, not formally proved. Do not count timeouts/invalid/ignored as caught.
  Client/test snapshot hashes match final source; the frozen native dependency
  has a distinct recorded binary hash from a later ordinary build. Do not equate
  binary identities or infer deterministic builds from source identity.
- Earlier native selections remain source-scoped: charge ten caught/four unviable
  of fourteen, initial signs three caught of three, dynamic operators twenty caught
  of twenty. Preserve historical AC/Newton survivors and all outcome categories.
- StrictDoc 0.30.4: 14 documents, 256 unique IDs, 243 resolved parent relations.
  scripts/ValidateRequirements.cs runs the real parser plus global identity checks;
  successful parsing does not establish behavioral closure. Sphinx 9.1 projects
  230 compiled XMLDoc entries with warnings as errors.
- Nine synthetic remote-publication Pester tests pass. No new full-hour/five-hour
  campaign or full remote workflow is claimed by these short checks.

For reproduction, locate the existing checkout on this host; verify its directory
before changing into it. From that checkout, use scripts/HostTools.ps1 and the
pinned runtime, then scripts/Checkpoint.cs -- 435, scripts/ManagedCoverage.cs and
scripts/ValidateRequirements.cs -- --python <configured StrictDoc Python> --report
<existing evidence directory>/requirements.json. Native coverage uses
scripts/Test-Coverage.ps1 with the existing WSL native checkout/toolchain. Keep
Windows/Linux outputs isolated. Read docs/mutation-frameworks.md, property-testing.md
and remote-runs.md for replay, setup, configurable budgets and result publication.

The historical e85c1e2 one-hour campaign completed 3599.04 seconds and 50,987,008
custom seeded cases, 22/22 selected custom mutants, with its own published results
branch. Preserve the two failed partial predecessors. Never relabel that hour as
cargo-mutants/Stryker evidence. Nightly midnight five-hour scheduling is unchanged.

Concrete future work: broaden difficult topology/oracle evidence, triage retained
mutation survivors/invalid generation, qualify additional numerical/provider error
paths and native branches where supported, add prepared complex reuse or general
rank diagnostics only with requirements/evidence, then consider further explicitly
bounded semiconductor models. That historical checkpoint preceded AUD-AC-001
and AUD-CONFIG-001: automatic linear AC and fixed configured profiles are now
implemented. Nonlinear AC bias-dependent audits, adaptive midpoint-dependent
physical audits, full DAE qualification, coverage-guided fuzzing, broad SPICE
syntax/devices, GPU and production release gates remain open. The unitless legacy absolute_tolerance is
validated compatibility data; actual convergence uses voltage/current tolerances.

## Parser-only continuation (2026-10-31, issue #11)

The user confirmed keeping ANTLR after the bounded Sly comparison. Read
docs/sly-trial.md and evidence/sly-trial.json before revisiting framework choices.
The Sly experiment is isolated research for possible future .NET DSLs; do not
turn it into a production parser migration without a new user decision.

Read docs/parser-gap-results.md, docs/parser-grammar-inventory.md and
compat/ngspice/parser-input-adjudications.json before further parser work.
ANTLR 4.13.1 remains the selected framework. Keep generated syntax acceptance
independent of the Rust importer, simulation capabilities, model resolution,
include loading and control execution. Use the authoritative inventory and the
completion gate rather than inferring invalid syntax from a parser rejection.
Strict UTF-8 and explicit legacy-byte results are separate input profiles.
The bounded reports retain exact source/input/binary hashes; raw campaigns and
coverage/mutation artifacts remain local. Do not treat profile-only mutation
kills as closure of the historical broad survivor ledger or claim complete
ngspice grammar/semantic conformance from structural acceptance.

Current frontend bridge checkpoint: see docs/simulation-bridge-plan.md,
docs/simulation-bridge.sdoc and docs/semantic-frontend.md. The generated frontend
now has a separate Simulator.Frontend R/V/I DC adapter to existing typed requests;
keep syntax, resource resolution, binding, lowering and numerical evidence apart.
Use faer as the wire backend key. No model/AC/transient bridge support is implied.
Continue bulk verification artifacts under CODEX_ARTIFACT_ROOT / E:\Artifacts.

Resource-policy checkpoint (550365f + evidence): see docs/resource-policy-results.md
and issue #16. Explicit parser budgets now reach resources/expanded parsing;
csparam exports alone no longer block unconditional includes. 876/920 valid root
decks resolve; 44 explicit resource refusals remain. Root syntax gate is920/920,
not vendor-fragment or numerical qualification. Next shared grammar target is
inferred Draft PRS-REF-001: punctuated node arguments in voltage references,
such as V(VC+,VC-), in reached vendor libraries. Keep syntax, resource, binding,
parameter and simulation results separate. Captured-function coverage still
unmeasured; all bulk artifacts remain on E: under the configured artifact root.

Voltage-reference grammar checkpoint: see docs/voltage-reference-results.md and
issue #17. Generated v(...) node contexts now preserve punctuation and physical
continuations. Root syntax remains 920/920; resources resolve 879/920. Next shared
grammar target is inferred Draft PRS-TABLE-001 (E/G TABLE tails), with separate
legacy MCP6041 grouping and TL072 DOS EOF adjudication. Native syntax agrees on
11 named probes; ten numeric values match, one scaled LIMIT result remains
unqualified. Existing DC regression still passes 12 comparisons/24 Rust solves.
Do not equate these stages or claim signal evaluation/behavioral support. Keep
bulk artifacts on E: and retain captured-function/lexer-ATN coverage limitations.

November2 waveform checkpoint: original928 inventory now51 selected static solves/50 native matches and14 selected AC files. Read docs/corpus-waveform-results.md and evidence/corpus-waveform-results.json. Original programs and broad transients remain unqualified; third-reference/current-transient work is next. Preserve main's sheet-resistor WIP.

Third reference checkpoint: read docs/third-reference-results.md. Original928 cohort:36 OP agreements (12withAC),13 unavailable,1 associativity discrepancy. Named bug883 independently three-wayOP+AC passed. Patched-reference flavor is explicit, never stock or production. No silent numerical equation patches.

Current/transient checkpoint: read docs/transient-current-results.md and evidence/transient-current-results.json. Four named fixtures executed16Rust+8native+8Sharp requests; three agree across all engines, delayed-phaseSIN retains1V/1mA Sharp discrepancy.58checks/54boundpasses/4discrepancies. Switch control-load analytical checks and step refinement are explicit. This does not increase original928 static/AC counts.

Overnight window: docs/verified-soak-window.md and evidence/verified-soak-preflight.json describe the pinned clean-checkout launcher and16contract tests. New18-method property campaign includes delayed-phaseSIN and analytic switch divider. Actual420-minute completion remains pending; read real E: summary, seeds, mutations and duration. Preserve canonical worker lock and existing main WIP.

Issue34 current checkpoint: see docs/issue34-progress.md and
 evidence/issue34-initial-bias.json. Optional transient initial_newton is now a
real Rust/client feature; rebuild the engine before executing newly selected
nonlinear transient requests (the earlier ground-only engine cannot accept that
field). Both retained original BJT requests complete200steps on faer without
injected warm state; LU still fails later componentwise refinement. Full native
waveform agreement remains open. Do not promote this replay into frozen corpus
counts. The clean26cfad9 ground census is85prepared/23executed/11agreements among
928paths and is tracked in issue35. Next: resolve faithful native transient-grid
comparison and the LU failure, then bounded shared controls (prepared refusal
observations let16/define8/unsafe9), named model/XSPICE subsets and resource triage.
Artifacts: E:/Artifacts/Spice-issue34-20261103T195804Z. Preserve canonical main's
seven unrelated sheet-resistor/WIP files and all historical/raw evidence. CI off.

Manual two-deck checkpoint (hourly automation remains paused): original ac-resistance now agrees for OP/AC/PZ and original assertions. Read docs/ordered-control-results.md and evidence/ordered-control-ac-resistance.json. Next finish original general/mosmem.cir startup and full transient comparison, without altered inputs or weaker tolerances. Preserve canonical main; local commits only; E: artifacts.

2026-11-14 ten-deck checkpoint: docs/scalar-functions-results.md and evidence/scalar-functions-decks.json record ten additional retained Xyce originals agreeing with stock ngspice on LU/Faer/Intel. Four quoted B current laws and six scalar-function parameter programs; zero increment to historical tests/ngspice. Preserve explicit dynamic-function/model and Stryker instrumentation gaps. Bulk artifacts remain under E:/Artifacts/Spice-ten-more-20261115T045430Z. Canonical main and unknown sheet-resistor work remain untouched.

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

## December 5 committed execution checkpoint

Read docs/four-execution-checkpoint-20261205.md and
 evidence/four-execution-retention-20261205.json before continuing. Clean d77393f
frozen fifty: 37 executing, 24 policy agreements, 23 ordinary agreements; all prior
24 retained. Four former execution failures now run every requested analysis,
but none fully agrees with stock-default ngspice. Three-way full-map diagnostics
and repeated timing evidence are on E:. Ours remains substantially slower on all
four; retain error-control/build/output differences when comparing timings.
Next: LTRA trajectory accuracy and nonlinear charge LTE; CPL/TXL and digital
XSPICE are still unqualified. Do not recount execution as numerical agreement.
