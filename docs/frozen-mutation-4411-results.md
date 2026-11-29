# Frozen 4,411-candidate mutation epoch

The frozen campaign completed on November 29 at 01:30:52 UTC (November 28,
5:30:52 p.m. Pacific). All 4,411 inventory identities have terminal native
outcomes. **Findings remain open; this is not a passing qualification.**

| Native outcome | Unique candidates |
| --- | ---: |
| Caught | 3,660 |
| Raw survivors | 684 |
| Timeout | 12 |
| Native Unviable | 55 |
| Pending | 0 |

![Terminal outcomes and remaining review](../evidence/frozen-mutation-4411-results.svg)

A subsequent [native build-cause review](unviable-mutation-review.md) corrects
the initial compiler-invalid label: those 55 native Unviable outcomes comprise
51 generated-code compiler failures and four Windows executable-removal
access-denied failures. All four infrastructure cases were caught in separate
current-source replays. Frozen totals remain unchanged.

The independent audit reconciled every candidate in the immutable inventory
against 140 native outcomes reports and the cumulative summary. It retained
18 consistent repeated native rows without double-counting them; there were no
conflicting outcomes. All 293 configured input hashes matched, and the frozen
checkout was clean at `30a5a9aab91effadefb3f0860b408b1269eb7dff`.

The last resumed invocation ran from November 28 16:27:08 UTC to November 29
01:30:52 UTC: 9 h 3 min 43 s. Earlier invocations supplied much of the completed
work. This duration is not the total active runtime for the cohort, and the
campaign's calendar span includes long idle periods.

The maintained runner used cargo-mutants 27.1.0, Rust 1.99.1, profile `mutants`,
library plus `mutation_suite`, feature `mutation-suite`, replay seed 2026111901,
two compiler/test workers and one mutant at a time. This is not an Intel-enabled
mutation cohort. Separate bounded Intel circuit/probe checks in follow-up
checkpoints do not establish GPU coverage of these 4,411 mutations.

## Findings and next work

At the terminal audit, the ignored triage bookmark had 311 raw survivor identities outside its
processed-name index, plus 20 native-Unviable and 11 timeout identities outside
their review-name indexes. Some have preliminary open notes; these counts do not
mean nobody has inspected them. Bookmarked dispositions mix targeted catches, reviewed
equivalents and other findings; they must not be summed as killed mutants.

Prioritize shared causes: Newton and sparse acceptance contracts; transient and
AC audit integrity; MOS1 model behavior; then waveform timing and parser gaps.
Do not weaken numerical bounds or alter correct physics to kill mutations.
Investigate timeout logs rather than assuming a numerical hang, and classify
compiler errors separately from unmutated product failures.

Recent verified follow-ups caught 24 original counterparts across power reporting
(`0eac608`, nine), bias/RHS admission (`05016d5`, two), sampling (`a9a15fa`, five),
sweep reporting (`93fbaa2`, three) and switch admission (`0c9009c`, five).
These are distinct targeted current-source replays, not a rerun of this frozen
cohort; its 684 raw survivors remain unchanged. Exact source/diff mappings and
scoped tests/coverage are in each checkpoint's evidence. Equivalence reviews are
not catches and do not establish formal proof.

Keep the hourly automation in triage mode: no new frozen campaign or shard is
needed. Pause only after remaining findings have evidence-backed dispositions.
The canonical main branch, unknown work and other projects remain outside this
report's mutation-fix scope. No CI was dispatched.

## Evidence and limitations

Bounded ledger: [JSON evidence](../evidence/frozen-mutation-4411-results.json).
Raw audit, including all native report hashes:
`E:/Artifacts/Spice-4411-final-audit-20261129T022052Z/audit.json`.
Raw campaign: `E:/Artifacts/Spice-mutation-epoch-30a5a9a-20261118T203254Z`.
Results and prioritized fixes remain in GitHub issue #63.

This documentation-only audit ran no new code coverage or numerical tests.
Per-checkpoint line coverage has explicit scopes; Rust branch coverage remains
unavailable. All-terminal candidate accounting is not code coverage, full SPICE,
Linux, arbitrary GPU, production qualification or proof that every survivor is a
product bug. The separate fifty-deck work remains incomplete at two new gains.