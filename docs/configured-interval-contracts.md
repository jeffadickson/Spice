# Configured audit interval contracts

Three original interval-guard survivors are caught by new direct public-audit
contracts. The fourth retains its native MissedMutant result and is reviewed as
equivalent for the exact retained guard composition under standard binary64
semantics. No production equation, predicate or numerical tolerance changed.

The independently specified domain is an ordered pair within [0, stop], with
strictly increasing timestamps. A steady 0.75 V / 2 ohm circuit gives exact
voltage and source current at both endpoints. Empty overrides avoid downstream
waveform-time checks, and a memoryless trapezoidal circuit avoids a secondary
storage-step validator. Those other gates would mask missing negative-start or
nonpositive-step admission. Explicit controls include negative starts, zero and
reversed steps, nonfinite timestamps, inclusive stop and the least positive
binary64 step. Proptest checks 64 mixed raw-bit and valid dyadic pairs with fixed
seed 2026112907 against ordered ranges and partial ordering.

## Scoped review of guard 71

Let A mean nonfinite previous time, B negative previous time, C nonfinite current
time, D nonfinite h=current-previous, E h<=0, and F current>stop. The original is
A OR B OR C OR D OR E OR F; mutant71 replaces C OR D with C AND D.

If A or B is true, both predicates reject. Otherwise previous time is finite and
nonnegative. If C is true, h is nonfinite, so D is also true. If C is false, both
times are finite: h cannot be NaN or positive infinity, since subtracting a
nonnegative finite previous value cannot overflow upward. A nonfinite h can only
be negative infinity, already rejected by E. Therefore the remaining predicates
make this exact transformation observationally equivalent at the interval gate.
The argument depends on retaining the other guards and ordinary binary64
semantics; it does not justify a generic OR-to-AND rewrite.

The managed C# witness checks 2645 corner/stop combinations against an independent
ordered-domain specification, and all 54 Boolean assignments satisfying the
stated implications. A concrete dependency counterexample removes B: previous
=-MaxValue and current=MaxValue produce positive-infinite h; without the negative
start guard, the original and mutant predicates disagree. This counterexample
is outside the present admissible domain. These are finite checks supporting a
manual source argument, not a formal IEEE proof; no Dafny verifier ran.

## Executed verification

Native replay: four exact file-filtered candidates, three CaughtMutant and one
MissedMutant, zero timeout/unviable/supplementary cases. The three catches fail
intended chronology/range assertions. Guard71's raw miss is retained separately
from its scoped equivalence disposition. Source prefixes and complete native
diffs are checked against the frozen originals.

The final baseline passed 59 library and 765 integration tests, with seven
explicit integration ignores. Three focused tests passed. Actual baseline test
executable hashes were captured before required cache invalidation. The LLVM
scope exercised 73/170 audit_configured.rs lines; Rust branches/main/vendor and
other test scopes are unmeasured. This focused scope is not cumulative coverage.
The C# helper's line/branch coverage and Stryker mutation coverage were not
collected. Its successful managed run and three rejected CLI argument cases
are retained; existing output and missing-parent state were preserved.

StrictDoc 0.30.4 parsed 146 documents with 696 unique requirement IDs. The trusted
Intel routine suite and separate FP64 probe are recorded in bounded evidence;
they do not qualify these complete fixtures on GPU or other platforms.
No new original deck, ngspice comparison, Linux, performance or long fuzz run
is claimed. The separate fifty-deck task remains at two new agreements.

An initial multiword title was outside the bounded legacy parser's title profile,
so the new fixture failed before audit admission. It was corrected to a comment;
the failed source/log are retained and excluded from semantic qualification.
The C# helper's initial literal-syntax compile failure is also retained separately
from its successful run. Neither is counted as a product defect or a mutant kill.

Requirements: AUDIT-CONFIGURED-INTERVAL-001 and
MUTATION-CONFIGURED-GUARD-REVIEW-001 (Draft). Bounded evidence:
evidence/configured-interval-contracts.json. Raw sources, commands and native
reports: E:/Artifacts/Spice-configured-interval-20261129T113400Z.

Reproduce the source contracts through the existing mutation_suite target or the
standalone configured_interval_contracts target. The raw Verify.ps1 records exact
selection expressions, separate clean target caches, profiles, timeouts, coverage
and hardware commands. Run evaluation/ConfiguredIntervalWitness.cs with dotnet's
file-app entry point, a run-specific E: --artifacts-path and one fresh absolute
JSON output under an existing directory. It executes managed, without NativeAOT.

The hardware checks passed 15 routine Intel tests plus the separate UHD630 FP64
probe (driver 31.0.101.2141). All 52 current/archived Rust source texts matched
after LF normalization; five raw hashes differed only by line endings, retained
without a byte-identity claim. Frozen config/inventory/helper hashes, the clean
source pin and all 293 configured input hashes were also revalidated.

The old unrelated logging-capture failure was not reproduced in 112 fresh
processes: 64 adaptive-group parallel runs, 16 serial, 16 capture-only, and eight
full-library runs at each of one/two threads. These dev-profile diagnostics are
not additional baseline passes or a fix; the original failure used mutants
profile. Its root cause remains open. Full-library diagnostic children had a
15-second deadline; no timeout or process termination occurred. Per-mutant peak
memory and executable hashes were not captured; ordinary baseline/witness hashes
are retained and no RAM caps were imposed.

Three causal catches and one scoped equivalence disposition leave 293 raw missed
identities outside the reviewed index, 38 in configured audits. Frozen raw totals
remain unchanged: 3660 caught, 684 missed, 12 timeout, 55 native Unviable.
