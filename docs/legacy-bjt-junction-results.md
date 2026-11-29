# Legacy BJT import checkpoint — 2026-11-29

This advances the existing fifty-original-deck task from source 54f23c9. It adds
**one original execution, zero new complete agreements**. The increment remains
2/50 agreeing, with 48 open. Preparation acceptance is not numerical qualification.

`PE/ME/PC/MC` now resolve to `VJE/MJE/VJC/MJC` before duplicate and physical
validation. Both cases of every spelling retain junction voltage/grading values;
alias/canonical collisions refuse rather than selecting an arbitrary value.
The ordinary model bridge, solvers and charge evaluator are reused unchanged.
The reference is the explicit alias table in ngspice `bjt.c` at the retained
ngspice checkout. No reference simulator code or new dependency was imported.

The obsolete literal `LVLCOD=0/1/2` option is recorded as a nonexecuted omission.
Despite its historical "Generate machine code" description, ngspice's `cktsopt.c`
has no IF_SET handler for it. This does not implement a code generator or admit
other numerical settings. Expressions and unknown/physical companions refuse.

## Original-deck results

| Original | Faer | CPU LU | RSpice upstream comparison |
|---|---|---|---|
| general/rtlinv.cir | DC and transient execute; both disagree | Both operations fail numerically | DC comparison fails, three mismatches |
| general/schmitt.cir | Refuses Q1 OFF instance profile | Same preparation refusal | Transient passes its upstream comparator |

The RTL inverter previously stopped at physical-option preparation. Its maximum
recorded DC voltage disagreement is 3.53 mV and transient voltage disagreement
0.337 V. No original, requested analysis, signal map or tolerance was edited.
Its results require further numerical/model investigation; execution alone earns
no agreement. RSpice's selected comparison scope is distinct from our complete
mapped-observer comparison, so its Schmitt result is useful guidance, not proof
that every native observable agrees.

A JFET investigation reproduced four retained default-reference differences but
found this had already been adjudicated: the prior tight-reference comparison
agrees while stock defaults remain outside bounds. It was not counted or used to
change device equations. Inspect existing evidence before repeating that work.

## Verification

The new red run had 5 failures and 12 passes. Final focused verification passed
46 tests with zero skips, including 64 FsCheck cases (replay `3841,20261129`),
malformed/collision cases, and actual LU/Faer NPN/PNP DC, complex AC and coarse/fine
BE transients against the independent ngspice oracle. Those authored fixtures
use refined oracle controls and are not original-default corpus gains.

The full frontend regression passed 1200 tests with 45 explicit prerequisite
skips. Its initial run exposed two stale test expectations for the already
committed linear-TRAP retry floor (1e6 versus 1e9); only those expectations were
corrected to the documented startup policy, without runtime/tolerance changes.
Syntax tests passed 563 with one platform prerequisite skip. StrictDoc SDReader
parsed 141 documents with 688 unique requirement IDs.

Coverlet's focused class scopes measured BJT preparation 54/57 lines and 128/146
branches; prepared BJT assembly 40/41 lines and 57/64 branches; declaration
extraction 186/258 lines and 232/446 branches. These are class scopes, not global
or native solver coverage. No new Rust branch or line coverage was collected.

Stryker.NET 4.16.0 killed all eight generated string mutations inside the exact
four-alias character span; IDs/locations and source hash are retained. Its broader
pre-filter compilation generated 3192 compile-error candidates outside that
selected span and ignored 3633; the native report retains all 6833. This is not a
full-library mutation score. A first bootstrap lacked the pinned ANTLR jar;
that failed attempt is retained separately. No runaway mutation intervention was
needed. No new long fuzz campaign ran.

Intel routine checks passed 15 tests on UHD Graphics 630 plus the FP64 probe.
The affected whole decks were not GPU-qualified. The native engine is reused
from the immutable release/intel-opencl snapshot after matching native source
hashes; this change does not claim a fresh native rebuild or Linux qualification.

The two-deck Faer qualification took 9.052 seconds including frontend work and
reference comparison. RSpice processes took 1.031 and 0.571 seconds including
their own reference work. These scopes differ and ran alongside verification;
**they are not a solver speed comparison**. Retain three-way timing requirements
for the next agreeing checkpoint; do not infer a speedup from these figures.

Raw commands, inputs/outputs, reports and pinned tool identities remain under
`E:/Artifacts/Spice-fifty-next-20261129T043637Z`. Bounded evidence is
[legacy-bjt-junction-review.json](../evidence/legacy-bjt-junction-review.json),
and requirements are in `legacy-bjt-junctions.sdoc` (Draft).

Reproduction uses the existing `Run-RequestedCorpus` entry point with the retained
two-original inventory and explicit engine, backend and ngspice paths. The raw
`Run-Affected.ps1` records exact arguments; `Compare-RSpiceDecks.ps1` records the
separate upstream comparator. Focused test filter: `Legacy_junction_names` OR
`LegacyBjtJunctionTests` OR `Signed_collector_and_base` OR `AccountingOptionTests`.
Enable native fixtures with SPICE_SEMICONDUCTOR_ENGINE, SPICE_NGSPICE and an
existing E: SPICE_SEMICONDUCTOR_ARTIFACT_ROOT. All supported build, test, mutation,
TEMP/TMP and cache outputs must stay in the unique E: subtree.

## Reconciled full-corpus regression

All 202 original identities were rechecked: 50 agree, 43 execute without full
qualification, three fail execution and 106 refuse preparation. Every previous
agreement is preserved; zero new agreements were found. The initial full replay
exhausted its 120-second total budget. A separate 600-second-budget continuation
rechecked only the 29 unfinished identities (including one unfinished reference).
The completed chunks were reconciled by exact ID/input hash, keeping original
budget-exhausted logs. One rejected continuation inventory had missing unattempted
hash fields and launched no valid qualification; that guard failure is retained.
The combined result is not a single uninterrupted passing run. Raw reconciliation
is `reconciled-full.json`; its hash and both constituent hashes are in evidence.

The updated [burndown](assessments/next-fifty-execution-burndown.svg) separates
2/50 new agreements from the 50/202 cumulative regression agreements. Syntax
acceptance, partial execution and refused inputs do not lower the open target.
