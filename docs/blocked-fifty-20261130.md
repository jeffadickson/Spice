# Additional fifty blocked originals - 2026-11-30 baseline

**0 stock-default agreeing repairs / 50 remaining.** Four sidewall originals now execute all61DC coordinates and expose physical capacitance. Four refined-reference diagnostics agree, separately from the failing stock-default comparisons. See [sidewall evidence](../evidence/diode-sidewall-20261130.json). The baseline below is historical. This initial checkpoint selected and reproduced failures;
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
