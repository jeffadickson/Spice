# Current replay:16 agree,34 remain — original rounding checks execute

Complete frozen50 Faer replay493.866s:21execute,16agree,5executed-unqualified,
1fourbitadder timeout and28preparation refusals; exact source-content provenance
is valid with no changed paths. The only new gain is original xpressn-3:87mapped
root voltages and all29cases/87original control comparisons agree on Faer and LU.
RSpice's fresh analysis comparator also reports zero mismatches. All15previously
agreeing originals remain agreeing. The five unqualified diode cases have actual
ngspice numerical disagreements; they are not missing-evidence skips or passes.

![Current burndown](assessments/blocked-fifty-20261130-current.svg)

See [implementation and limits](nearest-even-rounding.md) and
[bounded evidence](../evidence/nearest-even-rounding-20261201.json).
Literal-name loops/templates and complete linear sensitivity remain next shared
control blockers. The rejected TTL convergence experiments are still rejected.

Earlier checkpoints below are historical.
# Earlier replay:14agree,36remain — grounded junction and expression fixes

Completed full50Faer643.601s:19execute,14agree,5unqualified,31refused.
Zero new original gain. Grounded RC authoredOP/AC/TRAP agrees on Faer and Intel.
Fourbitadder reaches node_budget; bxpressn reaches unsupported_expression.
[Evidence](../evidence/grounded-junctions-20261201.json). Earlier checkpoints follow.

# Current replay: 14 agree, 36 remain — one additional original runs

The unchanged xpressn-1 original now agrees on all472mapped OP observables and
executes its118control checks with zero failures and exit0. Raising the bounded
node/CPU-system envelope exposed and then removed reporting-cardinality blockers.
Final full50Faer replay396.708s:19execute,14agree,5executed-unqualified,
31notexecuted,36remaining; valid source-content provenance. RSpice's fresh
upstream comparison also reports0mismatches. No large-case GPU claim: its explicit
256unknown profile remains unchanged.

![Current burndown](assessments/blocked-fifty-20261130-current.svg)

[Requirements, limits and tests](node-capacity.md) and
[bounded evidence](../evidence/node-capacity-20261201.json).
Next original blockers include same-node diode binding in fourbitadder and
quoted-expression whitespace, then further behavioral gaps, in bxpressn.

Prior checkpoints below are historical.
# Current replay: 13 agree, 37 remain — requested TF executes

Full frozen50 replay418.260s:18execute,13agree,5unqualified,32refused.
Authored OP/TF/AC/TF agrees against ngspice on Faer and actual Intel.
No original gain: diffpair still requires unsupported SENS. See
[bounded evidence](../evidence/requested-transfer-functions-20261201.json).

Prior checkpoints below are history.

# Current replay: 13 agree, 37 remain — analytic result delivery corrected

The repeated full50Faer run completed437.759s with unchanged counts:18execute,
13agree,5executed-unqualified and32requested preparation refusals. Source-content
provenance is valid. Shared API and normal command now retain explicit analytic
results and reject unbound empty operations. This is a delivery correction with
**zero new original-deck gains**. Existing ac-resistance OP/AC/PZ is rechecked.
See [evidence](../evidence/requested-analytic-archive-20261130.json) and
[requirements/architecture](requested-analytic-archive.md).
TF/SENS integration and the remaining37originals remain open.
# Current additional-fifty status: 13 agree, 37 remain

Complete full50Faer replay:18execute,13agree,5unqualified,32requested preparation
refusals, valid unchanged source-content provenance. Affine physical-probe
functions add original regression/func/func-1.cir: requestedOP with68mapped
observables agrees onLU/Faer/Intel, and RSpice reports0upstream mismatches.
This is individual-analysis agreement, not whole control-program parity.
See [evidence](../evidence/affine-runtime-functions-20261130.json) and
[requirements/implementation](affine-runtime-functions.md).
Authored OP/AC/transient checks add evidence, never original-deck gains.

![Current additional-fifty burndown](assessments/blocked-fifty-20261130.svg)

Earlier checkpoints below are history.
# Current stock-ngspice-default status:12agree,38remain

Full50 replay:17execute,12agree,5unqualified,33refused. Physical resistor-current
reads repair BUG_801/leadExp.cir in the selected stock-ngspice-default scope; no
Xyce conformance is implied. See [evidence](../evidence/resistor-current-20261130.json).
Authored fixtures earn no original-deck gain. Prior checkpoints below are history.

# Current additional-fifty status: 11 agree, 39 remain

Full50 Faer replay completed:16execute,11agree,5executed-unqualified,34refused,
valid source-content provenance. Passive X-call multiplicity adds unchanged
ISSUE_267/test_a2.cir: complete DC root map agrees with ngspice onLU/Faer/Intel;
RSpice also passes its fresh reference comparator. This is11cumulative and
individual requested-analysis agreement, not whole control/output-program parity.
See [bounded evidence](../evidence/subckt-multiplier-20261130.json) and
[profile/limits](subcircuit-multiplicity.md). Authored refined fixtures earn no gain.

Previous checkpoints/baselines below remain historical evidence.
# Current additional-fifty status: 10 agree, 40 remain

The latest full50 Faer replay completed:15execute,10agree,5executed-unqualified,
35preparation-refused. Geometry-bin resolution and native VERSION aliases add
one unchanged original, regression/model/binning-1.cir. All four OP voltages
agree with stock ngspice on LU, Faer and Intel. This is individual requested
analysis agreement, not full control/output-program parity. No tolerance was
weakened and no model was simplified. See [bounded evidence](../evidence/model-binning-20261130.json).

The historical baseline and failed trials below remain preserved.
# Additional fifty blocked originals - 2026-11-30 baseline

**0 stock-default agreeing repairs / 50 remaining.** Five sidewall originals now execute (four with61DC coordinates, one with53) and expose physical capacitance. Five refined-reference diagnostics agree, separately from the failing stock-default comparisons. See [sidewall evidence](../evidence/diode-sidewall-20261130.json). The baseline below is historical. This initial checkpoint selected and reproduced failures;
it changes no simulator behavior. Previous incomplete cohorts are not retired. See the [baseline burndown](assessments/blocked-fifty-20261130.svg).

The hash-frozen inventory contains 28 original ngspice-tree inputs and 22
original Xyce-tree inputs. None occurs in the previous tracked inventory files;
all fifty have distinct SHA256 identities. Public requested qualification with
Faer reports fifty preparation refusals, complete with a valid source-hash gate.
Source base is ae7f2ae. Unrelated unfinished Endurance/support changes are
preserved and are not part of this checkpoint.

Selection initially exposed empty files, intentional malformed tests and inputs
which already agree. Those do not earn repairs. A separate screen of fifty
Xyce-tree candidates returned 22 stock-ngspice exit-zero/RAW results, 27 errors
and one five-second timeout. Only the 22 successful screens enter this cohort.
RAW existence is an oracle availability screen, not numerical qualification.
The 28 ngspice-tree originals still need independent original-program oracle
availability checks as their blockers are removed. Stock ngspice accepting a
card does not prove it implements every Xyce-specific option.

## Shared work, in priority order

1. Five diode sidewall profiles: explicit PJ geometry, JSW/CJSW current and
   charge, and NS/PHP/FCS/MJSW/NBV behavior. Reuse validated current/charge laws
   where exact; retain total terminal current and requested observables. Do not
   ignore parameters just because a particular DC point is insensitive.
2. BSIM4 model admission and provider availability. Distinguish native model
   physics from RSpice's explicitly simplified-model opt-in. Approximation does
   not qualify original BSIM4 physical comparisons.
3. Six distributed transmission-line cases: first identify exact line families,
   delay/loss/initialization semantics and existing library/provider reuse.
4. Shared sensitivity/plot execution and nonlinear/controller options. Four
   decks stop at setplot; accepting its spelling is not executing sensitivity.
5. Remaining VBIC, XSPICE, multiplicity, expression and resource-budget cases.
   These are separate physical/program contracts, not a single parser repair.

Diagnostic counts overlap: twelve unsupported physical directives, seven MOS
profiles, six active-card line cases, five diode profiles, four setplot cases,
three XSPICE profiles and three node-budget cases are observed. The bounded
JSON evidence retains all fifty individual paths, hashes and diagnostics.

## Reproduction and limits

Raw evidence: E:/Artifacts/Spice-fifty-new-20261130T093000Z.
The exact scripts select.ps1, screen-original-oracles.ps1 and launcher logs are
retained there, alongside final-fifty-baseline/summary.json and mirrored oracle
inputs. The public runner is scripts/Run-RequestedCorpus.cs, invoked with the
checkout, pinned RSpice source root, explicit native engine and oracle paths,
frozen inventory, fresh E: output, 900-second admission, faer and 100000 points.
The engine/oracle executable hashes are in the evidence JSON; the summary binds
managed assemblies and relevant producer source. This uses an existing optimized
engine, not a newly rebuilt binary.

This baseline has no production-code change, so no new line/branch coverage,
mutation, property, fuzz, Intel or Linux qualification is claimed. Earlier test
coverage remains historical. RSpice comparison is pending for this cohort.
Original-ngspice screen timings are retained as individual child-wall values;
there is no comparable successful execution from ours yet, so no speed ratio is
claimed. Full requested-program/output compatibility is not implied by the
existing individual-analysis qualification runner.

## Sidewall checkpoint, November30

The latest full50 Faer replay has a valid immutable-source gate:50 syntax
accepted,9 circuits prepared (40 refusals,1 unavailable),4 complete requested
analyses,0 stock-default numerical agreements. See the
[current burndown](assessments/blocked-fifty-20261130-current.svg).
The four executable originals are diode_with_sidewall_ns/php/fcs/mjsw;
each retains all61 requested DC coordinates, voltages, monitored currents and
junction capacitance. The NBV case also declares BV=15 and sweeps through
breakdown; it remains refused rather than treating NBV as inactive.

The four stock-default comparisons exceed the established1e-9A+1e-4 relative
current bound at four coordinates each. The new capacitance bound is1e-24F+
1e-6 relative. A separately labelled ngspice diagnostic with reltol=1e-8,
abstol=1e-14 and vntol=1e-10 has zero current/capacitance failures on all244
coordinates; this is evidence about default-oracle convergence and is not
counted as an original-default agreement. No input or tolerance was silently
changed in the original comparisons. The largest refined current discrepancy
is9.803e-10A; largest capacitance discrepancy is1.793e-24F.

The native observation API reuses the existing charge evaluator; no separate
C# semiconductor equation was added. Its optional typed request leaves old
wire/result shapes unchanged when absent. Rust callers constructing the public
ExperimentSpec directly must now initialize its observables field (or use
Default). Charge-only sidewall terms reuse declared bottom parameters with TT=0.
Active sidewalls currently require explicit supported geometry,27C,TT=0 and
root ASCII instance names; no general avalanche/temperature/transport claim.

Native library60 and aggregate818 tests pass, with7 ignored. Frontend1307
pass/45 skip;14 targeted tests and the managed typed-client test pass. The
14-test scoped Coverlet run measured3107/30306lines and1064/11850branches
across its loaded assemblies; this is deliberately not full-suite coverage.
The first full-suite coverage collection failed because a concurrent reference process
held an instrumented DLL. A subsequent isolated full-suite run passed1307tests/45skips and
measured24299/30306lines (80.17%) and7841/11850branches (66.16%). Targeted LLVM coverage measured32/35lines in the new
junction-observation module and32/154 in experiment.rs; stable branch metrics
are unavailable. Actual Intel circuit gates and the separate FP64 probe pass on
UHD630; this does not qualify these nonlinear sidewall originals on the GPU.
AC bias-scalar API tests pass; independent sidewall AC/transient oracle witnesses,
avalanche, general geometry and default-oracle qualification remain open.
A seeded Proptest run (seed2026113001,256cases) passes the independent
depletion-derivative property. A single cargo-mutants27.1 replay caught the
parallel-terminal guard mutant after a fresh passing baseline. This is one
scoped replay, not a new completion claim for the frozen4411 campaign.

## Bounded avalanche checkpoint

BV/IBV/NBV now executes the fifth original on LU and Faer, including all53points and requested junction capacitance. The current47+ ngspice profile uses merged saturation for knee calibration and separate effective avalanche scaling for omitted NS. This differs from older ngspice and Xyce; no other dialect is implied. Both CPU comparisons retain10current-coordinate and16capacitance-coordinate stock-default failures, so the stock-default burndown remains0/50. Tighter-reference diagnostics agree at unchanged comparison bounds, separately from original qualification. See [bounded evidence](../evidence/diode-avalanche-20261130.json).

The rerun of all50 reports5executed-unqualified and45preparation refusals with valid source provenance. No source/model family is silently approximated. Three-sample contended DEBUG child medians: ours2179.13ms (53processes), ngspice136.70ms, cached-debug RSpice97.18ms. This exposes CLI dispatch cost, not comparable solver-core speed or complete RSpice-value conformance.

Final verification:60library+826combined native passes (7ignored),8targeted avalanche tests including256Proptest cases,1328managed passes (47skips),166real StrictDoc parses. Managed line/branch coverage24455/30475 (80.24%)/7904/11918 (66.31%); focused native8test scope1416/7994lines (17.71%), not full-suite coverage, branches unavailable. Initial mutation run2caught/1survived/7unfinished; independent reverse-cubic regression then catches both scoped replay mutants, with causal failure retained. No frozen-campaign results rewritten. Review findings (forward ceiling and NBV default) have red/green regressions. Actual Intel circuit checks/FP64 probe pass; nonlinear avalanche originalGPU remains unqualified.

## BSIM4 reuse checkpoint

The9BSIM4 originals remain unavailable in the native product. A pinned external SpiceSharpBSIM3.2.0/SpiceSharp3.2.3 candidate executes3300DC points with explicit native-grid replay;5all-map comparisons agree and4NMOS cases retain gate-current differences. RSpice passes9live-reference original print-column comparisons, which do not include gate current. No result is added to our repair totals. The exact official Berkeley4.8.2C archive hasECL2 terms and is the recommended model-only adapter starting point; no extracted kernel is yet compiled/executed. See [assessment](bsim4-reuse-assessment.md) and [evidence](../evidence/bsim4-reuse-20261130.json). Whole literal TEMP options are now prepared, but nondefault semiconductor thermal families remain separately gated. The fresh native50 replay stays5executed/45refused/0agree with a valid source-hash gate.

## Native BSIM4 DC checkpoint

The exact model is now connected through the typed C# frontend, full-node Rust
MNA/Newton and independent DC audits. RGATEMOD=1 retains its independent gate
unknown. The full original50 replay is14executed,5agreed,9executed-unqualified
and36preparation-refused, with valid source provenance;45remain open. This adds
nine executable originals and five agreements, not fifty completions.

The newly agreeing originals are BSIM4_v4p82/test8, test9, test10, test11 and
test12:1890coordinates in total. All nine BSIM4 decks execute3300coordinates.
The four NMOS decks retain gate-current differences; test1 and test3 also each
retain two drain-current coordinate failures. No signal was omitted and the
1nA+1e-4relative current bound was not relaxed. Existing diode default-oracle
differences remain open. Individual-analysis agreement does not claim complete
control-program or reporting parity.

The std-only host serializes real native calls and recovers failed one-shot
contexts from immutable configuration before a later trial. A real MODEL5 trial
followed by valid cloned replay passes; deliberate removal of recovery is caught.
Public dynamic audits explicitly mark missing charge evidence unavailable.
AC/transient/NQS, general topology, Linux and BSIM4-original GPU qualification
remain open. The actual Intel circuit gate16passes and separate FP64 probe pass
on UHD630; this is separate from nonlinear BSIM4 GPU qualification.

Verification:60library+826aggregate passes (7ignored);5core tests including
32Proptest cases, seed2026113017;1host unit+4real-native tests;1342managed passes,
47skips;167real StrictDoc parses. Scoped cargo-mutants27.1:4caught,1compile-invalid,
0survived. Managed coverage24908/30976lines and7926/11919branches; native host
106/120lines and new core model24/25lines. Core coverage is a four-test scoped
run,1313/8611owned lines; stable Rust branch metrics are unavailable. No new
complete fuzz campaign or frozen4411 rerun is claimed. Raw outputs stay on E:.
See [bounded evidence](../evidence/bsim482-rust-20261130.json).

## Model-lineage checkpoint: nine newly agreeing originals

The remaining four BSIM4 current mismatches were a model-lineage difference.
Pinned ngspice b4set.c:207 selects4.8.3 for the spelling4.82 via an earlier4.8
prefix check. The named compatibility provider preserves that dispatch; it does
not rewrite equations or relax tolerances. The exact Berkeley4.8.2 provider is
retained separately. ABI1.1 checks actual source lineage, and successful circuit
results expose it in a device_model_lineage information diagnostic.

All nine BSIM4 originals now agree on all3300 requested DC points on LU and
Faer, retaining every mapped gate/drain/body current. This is four further gains,
nine cumulative in this selected50. Logical Faer accounting is14execute,
9agree,5executed-unqualified,36refused:41remain open. The full Faer run exhausted
its budget at the final deck; its420-point tail was completed separately after
matching source, runtime and exact input identities. Raw budget-exhausted reports
remain intact; no unfinished row is labelled passing. LU completed all nine.

Negative ABI testing caught an actual invalid-geometry crash from an unbound
formatted fatal callback. Both fatal callbacks are now bound.16real ABI tests
pass for each lineage and the instrumented compatibility build. Independent
review found a missing owned-header hash; the builder now records headers and
compiler identity, and existing build snapshots were supplemented transparently.

Current checks:60library,828aggregate (10ignored),5core including32Proptest
cases,1host unit+5native per lineage,4Pester negatives,167StrictDoc parses.
Two scoped Rust ABI/lineage mutants are caught. Actual Intel full-node MOS
matches LU/Faer;16routine Intel gates and separateFP64 pass. Native C provider
coverage165/184lines and176/282branches; Rust host109/124lines and focused
five-test core1317/8615lines, branches unavailable. Coverage selection now uses
Cargo's actual dev-dependency graph, fixing stale/ambiguous proptest artifacts.
Unchanged managed coverage remains historical from the preceding checkpoint.

AC/transient/charge, NQS, broader topology, Linux, full originalGPU corpus and
speed qualification remain open. See evidence/bsim4-lineage-20261130.json.

