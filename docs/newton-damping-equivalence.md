# Newton damping-flag predicate review

Two frozen survivors are reviewed as runtime flag equivalents under the current
limiter: newton1070:39 (DC solve_from_rhs) and1438:63 (solve_dynamic_step), each
changing `attempt > 0` to `attempt < 0` in `damped || attempt > 0`.
**Raw MissedMutant outcomes remain unchanged; neither is a new test kill.**

The complete normalized bodies of limited_candidate, solve_from_rhs and
solve_dynamic_step match frozen30a5a9a and currentc3685ea. Exact native diffs/log
hashes, function lengths/hashes and finite witnesses are retained in
`evidence/newton-damping-equivalence.json`; raw data remain under
`E:/Artifacts/Spice-damping-equivalence-20261129T062017Z`.

The limiter begins at1 and is updated only by minimum with its current value;
Rust f64::min retains the numeric operand for a NaN companion. Thus the returned
limit cannot exceed1 or becomeNaN. For attempt>0, alpha=2^-attempt is positive
and at most0.5 across the24 backtracking trials. Therefore scale=alpha*limit<1,
and limited_candidate already reports damped=true. At attempt0, both comparison
predicates arefalse. The OR expression, candidate values, acceptance decisions
and returned damping count are consequently unchanged in these callers.
The comparison with zero is otherwise alwaysfalse because attempt is unsigned.

This is a source-invariant argument about the current reachable runtime flag,
not a universal expression identity or formal floating-point verification.
Changing the limiter/callers invalidates the disposition. A deliberately
unreachable limit2,attempt1 control makes the two predicates differ and shows
why the invariant is necessary. The separate `||` to `&&` and damping-counter
increment mutations were not covered at that checkpoint; the later newton-dynamic-boundaries.md qualification catches both with nonzero damping witnesses. The equivalence argument is not extended to those mutations.

The retained C# checker enumerates192 combinations (24attempts/eight boundary
limits, including zero,subnormal,minimum normal,one and its predecessor). All
current-domain flag pairs agree, while the unreachable control distinguishes
them. Its source is versioned as `scripts/evidence/DampingPredicateReview.cs`.
Run Add-Type on that file in a fresh PowerShell process, invoke
`[DampingPredicateReview]::Check()`, and serialize its result to an existing
unique E: directory after checking both source and output parents. Set TEMP/TMP
to that E: directory before compiling. This is an in-memory C# evidence helper,
not a native-AOT executable or numerical production dependency.

Both historical native logs end successfully with650integration tests passing
and6ignored. Those are old mutant runs, not fresh qualification. No native
mutant replay, product change, new kill, production coverage, long fuzz campaign,
Intel/GPU, Linux, ngspice or new deck execution is claimed. Helper line/branch
coverage is unmeasured. Real StrictDoc parsing validates the linked requirement
comments without changing their Draft acceptance status.

An initial header-prefix correspondence check encountered an early cfg(test)
import and was rejected as insufficient. It was replaced by the complete-function
comparisons above before disposition; no header-only equivalence claim remains.
