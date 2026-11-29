# Fifty additional original numerical qualifications

Fifty additional byte-distinct original inputs agree with ngspice on both LU
and Faer: 54 requested analyses, 206 mapped signals and 6,338 signal-coordinate
comparisons per backend. The analyses are 11 AC, 39 DC and four OP operations.
All comparisons retain the existing 1 uV / 1 nA absolute and 1e-4 relative bounds.
There are no excluded startup samples, altered numerical controls or missing-data
substitutions. Inventory: `../compat/ngspice/additional-fifty-20261129-inventory.json`.
Per-input evidence: `../evidence/additional-fifty-20261129.json`.

This is additional qualification of existing behavior, **not fifty repaired
blockers or fifty model families**. The earlier implementation cohort remains
2/50, with 48 unresolved in issue #65. This cohort contains related regression
and output variants. No new transient, semiconductor equation or control-program
implementation is claimed. Printed output/reporting projections remain outside
the numerical coordinator's contract; these results do not establish full
original output-format compatibility.

## Selection and review

The 105-input first screen and a preparation-only census of 3,503 more input
identities broadened the previous 202-input selection. The census found 331
prepared, 1,707 preparation-refused and 1,465 resource-refused identities. A
330-input numerical scout was deliberately stopped after selecting the bounded
confirmation cohort; its partial running report is not completed or finally
source-gated evidence. Its process identities and interruption are retained.

Selection excludes the prior 202 input hashes, discovered historical successes,
and every hash mentioned anywhere in the repository's existing bounded JSON
evidence, including historical failures. Historical discovery itself was bounded,
not an exhaustive audit of every old artifact. Originals remain at corpus commit
29c28a022625fd7cc2c56ead1cce2d3066663074. Inputs were rehashed at collection.

Review excluded two deliberately invalid output fixtures, `BUG_718_SON/invalidNodes`
and `BUG_971_SON/invalid_parameter`, even though their projected physical circuits
agree. The positive replacements are EXPPRINT/expPrint and the series RLC/VCCS AC
example in GenCoupAPI. Both replacements agree on both CPUs. The original
50-input screen and the separate two-input confirmations remain immutable;
the final inventory selects 48 plus two, without rewriting those reports.

## Independent checks

RSpice's retained debug reference runner passes its upstream comparisons for
48/50 final inputs. BUG_407_SON/bug_407_dc reports four mismatches; the hierarchical
multiSubcktParRef example has no comparable reference table and remains
unavailable. Those upstream comparison semantics differ from our complete mapped
physical-observer comparisons. Four initial missing-include/library failures
were incomplete test mirrors. Copying the exact loaded dependencies and rerunning
all four produces passes; they are not RSpice defects.

Five selected original DC/AC decks also agree against ngspice using the Intel
provider. The separate six-case FP64 value/corruption/NaN/shape probe passes on
UHD Graphics 630, driver 31.0.101.2141, seed 18117. This does not qualify all fifty
on GPU, nonlinear storage, arbitrary acceleration or Linux.

## Measured time boundaries

One warmup followed by three samples; milliseconds shown are medians. Ours
includes warmed managed resolution, parsing, preparation and release native
child execution/reporting. ngspice is the original whole-deck CLI. These scopes
are useful user-entry measurements, not identical internal solver benchmarks.

| Original | Ours | ngspice |
|---|---:|---:|
| ABM_DB/dbTest | 34.86 | 35.99 |
| BSRC/bsrc1_m_baseline | 353.42 | 40.92 |
| BUG_1035_SON/RC_simple_baseline | 31.27 | 36.33 |
| BUG_347/diode | 30.08 | 33.14 |
| BUG_387/pnp | 36.94 | 32.89 |
| BUG_407_SON/bug_407_ac | 32.66 | 40.28 |

The twelve-point BSRC DC public pipeline is about 8.64 times slower here. Our
requested adapter dispatches point requests separately; batching DC requests is
a concrete performance follow-up, not an implemented optimization. The RSpice
process observations (230–642 ms for these examples) include fresh ngspice
generation/comparison and use a debug executable. They are retained in JSON but
cannot substantiate a solver-speed ranking against either release program.

## Reproduction and limitations

Raw root: `E:/Artifacts/Spice-next50-20261129T170449Z`. Reproduction uses Run.ps1,
Run-Fifty.ps1, Run-Replacement.ps1, Run-Intel.ps1, Measure.ps1 and the repository's
Compare-RSpiceDecks.ps1 with the retained frozen inventories. Each completed CPU
and Intel report has a successful source/resource/executable/DLL hash gate.
The engine is the previously qualified release executable, SHA-256
f02d268183c8d44736b0e4f04a61d697222aefee0e5d0c9226d6c75011acccb1;
production Rust and managed sources are unchanged from e42db9e through the tested
4dc02f4 checkpoint. This is reuse, not a new product build attestation.

No product code changed, so no new line/branch coverage, mutation, property or
long-fuzz measurement is claimed. Prior measurements are historical. Real
StrictDoc parsing is recorded in the bounded evidence. The initial scanner
file-sharing error and timing helper's incorrect declaration-collection flag
are retained and excluded. Raw artifacts and scratch remain on E:, canonical
main and the pending nonlinear mutual-audit tests are preserved. No CI ran.

![Separate numerical-coverage and blocker counts](assessments/additional-fifty-20261129.svg)

Results and follow-up checklist: https://github.com/jeffadickson/Spice/issues/66.
