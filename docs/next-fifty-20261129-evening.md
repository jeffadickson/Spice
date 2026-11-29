# Another fifty original numerical inputs

Fifty additional byte-distinct inputs agree with ngspice on LU and Faer:
48 DC analyses, one AC analysis and one OP analysis, 181 mapped signals and
1,292 signal-coordinate checks per backend. Final source/resource/binary gates
pass. Bounds remain 1 uV / 1 nA absolute plus 1e-4 relative. No missing values,
excluded samples or altered numerical controls make up these passes.
Inventory: ../compat/ngspice/next-fifty-20261129-evening-inventory.json.
Results: ../evidence/next-fifty-20261129-evening.json.

**This verifies existing capabilities; it does not repair fifty blockers.**
The separate blocked cohort still has two agreements, 39 preparation refusals,
two execution failures and seven numerical/reference qualification failures.
Its implementation count remains 2/50, with 48 open. No new model equations or
original transient compatibility is claimed.

![Separate qualification and implementation counts](assessments/next-fifty-20261129-evening.svg)

The fifty comprise 26 related PARAMS2 variants, eight SUBCKT examples, seven
certification regressions, three XDM examples, two solution-dependent resistors,
two VCCS examples, one VCVS and one semiconductor resistor. They are not fifty
new physical models. Individual requested numerical analyses are qualified;
printed derivatives, output formats, measurements and all original assertions
and control behavior remain separate contracts.

## Selection and independent checks

Selection uses the retained 3,503-input preparation census, excluding hashes in
the retained historical-success bookmark and preceding fifty-input qualification.
History discovery is bounded, not a whole-drive proof. An exploratory 65-input
screen includes negative/output fixtures and is excluded from positive counts.
A separate 101-input circuit scan completed with 59 agreements, 41 unqualified
results and one execution failure. Fifty agreeing originals were confirmed on LU.

Five actual originals also agree on Intel: hierarchical controlled source,
solution-dependent resistor, expression-driven AC circuit, nonlinear VCCS and
semiconductor resistor. The fresh FP64 probe passes value, corrupted-value,
NaN and shape checks on UHD Graphics 630, driver31.0.101.2141. This is bounded
correctness evidence, not acceleration or arbitrary-deck qualification.

RSpice's pinned reference runner reports 45 upstream numerical passes. Two
solution-dependent-resistor examples refuse DDX output expressions; one hierarchy
example fails eight assertions; two lack an upstream validation oracle. One
initial missing include was a mirror setup gap: copying exact hashed dependencies
changes it to unavailable validation, not success. Initial reports are retained.
Its output/assertion contract differs from our physical-observer comparisons.

## JFET discrepancy investigation

The original sweep still fails four stock-default drain-current comparisons,
maximum difference3.097uA. At those points, an independent square-law/resistor
root agrees with our currents within2.79pA; stock ngspice differs0.315–3.097uA.
A separately labelled diagnostic with tighter native convergence settings agrees
on all four mapped signals at all104DC points, maximum drain-current difference
2.07e-13A. This supports default-reference convergence accuracy as the cause;
the original-default result remains failed. No product fix was justified.

Witness source: evaluation/JfetSeriesDcWitness.cs. Its finite profile is grounded
source, forward B=1 static JFET and drain resistor, with reverse-biased gate.
Picoamp leakage/shunts are explicitly omitted. Four disputed coordinates, zero
drain and invalid admission were exercised; this is not a general model/proof.
Its standalone .NET10 test project passes19tests, including64FsCheck cases with
replay2381,20261129 and invalid/nonfinite/overflow inputs. Coverlet10.1.0 measures
22/22lines and38/38branches of the witness alone; test code, simulator and native
oracles are outside this scope. No new product-code coverage, mutation or fuzz
campaign is claimed. Pending Meyer tests are separate and are preserved.

## Timings and reproduction

Three post-warmup median observations in milliseconds:

| Original | Our public pipeline, dev engine | ngspice original CLI |
|---|---:|---:|
| SUBCKT/subckt_h0 | 50.34 | 35.59 |
| SOLN_DEP_RES/solDepRes3 | 55.04 | 33.50 |
| ISSUE_543/acExpr1 | 46.88 | 32.89 |

Managed preparation is warm; the retained engine is a dev build. Native CLI
includes its original output work; concurrent qualification may contend. These
are observations, not a release speed ranking. RSpice reference-runner durations
include independent reference work and do not measure pure solver speed.

Raw: E:/Artifacts/Spice-next-blockers-20261129T201731Z. Run.ps1 invokes the existing
RequestedCorpus entrypoint with explicit engine/oracle/inventory/backend and fresh
outputs. Run-Intel.ps1, Measure.ps1, complete reports, trajectories and logs remain
there. Bounded evidence binds executable hash, dev profile and enabled features;
no fresh release-build attestation is inferred. Source/main, unknown pending work
and original input bytes remain unchanged. No CI was dispatched.
