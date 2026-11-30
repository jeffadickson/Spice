# Additional fifty blocked originals - 2026-11-30 baseline

**0 repaired / 50 remaining.** This checkpoint selects and reproduces failures;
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
