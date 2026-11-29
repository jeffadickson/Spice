# Native Unviable outcomes: compiler errors versus build infrastructure

The frozen cohort has **55 native Unviable outcomes**, not 55 demonstrated
compiler-invalid mutations. Reviewing every native log found 51 generated-code
compiler failures and four Windows build-infrastructure failures. The earlier
report label was too broad; native outcomes and totals have not been rewritten.

| Cause | Candidates |
| --- | ---: |
| Rust type/trait/exhaustiveness diagnostics | 49 |
| Rust parser ambiguity introduced by an operator mutation | 2 |
| Executable-removal access denied, OS error 5 | 4 |

Compiler failures include generated `Default` bodies for types without that
trait, removal of dereferencing/negation that changes borrowed iterator items,
and deleting exhaustive match coverage. They are not unmutated product build
failures or test kills. No `Default` implementation or exclusion was added to
make an unsuitable mutation compile.

All four operational failures say Cargo could not remove the historical
`framework/rust-target/mutants/circuit-simulator.exe`. Their locking owner was
not identified. Neither antivirus nor memory pressure nor a particular process
is established as the cause. These candidates lacked usable native test
outcomes at that time, even though their attempts were terminal.

## Isolated follow-up

A committed-source snapshot at `7f7ac6887abbddaf47fd7801a641b3e259e9d7b3`
was replayed in an isolated target after owned-package invalidation. The three
affected production modules match the frozen modules; exact native diff hashes
match for each retry. The snapshot was checked against committed Git blobs,
accounting for working-tree versus archive line endings, and mutation restoration
was verified after execution.

| Original infrastructure case | Current-source result |
| --- | --- |
| Native netlist parser's inclusive byte-budget boundary | Caught |
| Complex backward-error finite-value guard negation | Caught |
| CSC slot iterator replaced by a constant singleton | Caught |
| CSC combination finite-scale guard negation | Caught |

The tool also selected two supplementary netlist transient-field mutations.
They were already caught in the frozen cohort, and both rechecks were caught;
they are not new gains. The final explicit selection therefore has six native
results: four infrastructure retries plus two supplementary rechecks, all caught.
The initial four-only selection guard rejected that six-name listing before any
mutant ran; the retained working-tree/archive byte-comparison failure likewise
admitted no mutations. Neither failed preparation attempt is qualification.

The fresh baseline passed 59 library and 751 aggregate integration tests, with
seven optional ignores. Replay used cargo-mutants 27.1.0, profile `mutants`,
feature `mutation-suite`, library plus aggregate targets, seed 2026112902,
two compiler/test workers and one mutant at a time. No production code or
numerical tolerance changed. No new coverage was measured for this evidence-only
review; earlier scoped coverage does not become whole-cohort coverage.

[Bounded diagnostic/replay evidence](../evidence/unviable-mutation-review.json)
contains original names, compiler codes, native log/diff hashes and separate
current-source mappings. Raw data, snapshots, failed preparation attempts and
replay provenance remain under
`E:/Artifacts/Spice-unviable-review-20261129T032242Z`.

All 55 native-Unviable records now have diagnostic review entries. The 51 real
compiler-invalid cases remain invalid, and the four current-source catches do
not retroactively become frozen catches. The 684 raw survivors and 12 timeouts
remain separate; their actionable review continues in issue #63. Automated
structured cause extraction in the framework helper remains an open Draft
requirement, MUTATION-BUILD-CAUSE-001. No full SPICE, GPU or Linux qualification
is claimed.