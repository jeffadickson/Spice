# Storage temperature-pair checkpoint

The existing fifty-original campaign remains **2/50 newly agreeing**, 48 open.
A generated-token adapter now resolves capacitor/inductor instance `TC=a,b`
into the already implemented scalar `TC1`/`TC2` fields. Both terms retain their
original source slices and scoped evaluation. No solver or temperature law changed.
The adapter consumes exactly a complete generated pair; malformed tails and
alias collisions continue to refuse the whole requested plan.

Four positive tests failed before the change (five negative controls passed).
The final frontend regression passed 1210 tests with 45 explicit prerequisite
skips, including 64 FsCheck cases, replay `3951,20261129`. Focused initial green
passed 31 tests with one unavailable native fixture. The full regression scope
is managed frontend/syntax, not Rust physics or independent native qualification.
Coverlet measured PrimitiveExtraction 78/78 lines and branch rate 0.9482 in that
full suite. Separate long fuzz and Stryker campaigns were not run for this slice.

The untouched `TEMPIND/tempind_instance2.cir` now executes its transient through
our Faer backend. Default ngspice rejects the original with `unknown parameter
(tc)`, so reference agreement is **unavailable**, not passing. RSpice likewise
reports an unavailable local-reference comparison. The two scalar TEMPIND
originals still execute and agree against ngspice over all five mapped signals
and all 208 accepted reference coordinates; no startup samples are excluded.
No altered scalar-spelling twin is counted as an original gain.

RSpice's case-runner timing includes its own reference work and is not a
solver speed comparison. No new comparable three-way benchmark, Intel whole-deck,
Linux, Rust line/branch coverage or global SPICE compatibility claim is made.

Requirements: STORAGE-TC-PAIR-001/002 (Draft), storage-temperature-pairs.sdoc.
Implementation: Simulator.Syntax/PrimitiveSyntax.cs, StorageFields; existing
CapacitorModelLowering and InductorModelLowering consume the normalized fields.
Tests: Simulator.Frontend.Tests/StorageTemperaturePairTests.cs.
Raw evidence: E:/Artifacts/Spice-tc-pairs-20261129. Retain the initial missing-jar
build failure, rejected wrong-scope inventory and missing-final-newline StrictDoc
failure separately from the successful reruns. All scratch/output stays on E:.

The complete 202-input replay retained all 50 prior agreements: 50 agree,44
execute without complete qualification,3 fail execution,105 refuse preparation.
The new original execution passes all 2155 analytical value checks over431
retained samples (maximum9.282nV and26.134pA errors). This does not turn its
reference rejection into an ngspice agreement. Syntax regression:563pass/1skip.
StrictDoc SDReader parsed143documents. Bounded evidence records exact hashes.

Intel bounded checks passed15tests and the UHD630FP64probe; these do not qualify
the new whole deck on GPU. An initial analytical helper failed on a reserved
PowerShell variable and then a status spelling; those attempts are excluded.
The corrected helper validates successful completion and exact observer identity.
