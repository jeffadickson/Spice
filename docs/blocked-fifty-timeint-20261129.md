# Fifty blocked originals: first implementation checkpoint

**One of fifty now executes its requested numerical analysis and agrees; 49
remain blocked.** This is implementation progress, not another fifty-input
qualification of existing capabilities. The hash-frozen inventory is
`compat/ngspice/blocked-fifty-timeint-20261129-inventory.json`. All fifty were
preparation refusals in a fresh baseline at `0b59fbe`; their input hashes are
distinct. Earlier two-of-fifty and qualification-only cohorts remain separate.

[Current burndown](assessments/blocked-fifty-timeint-20261129.svg).

The new agreement is the unchanged original
`tests/xyce/Netlists/Certification_Tests/BUG_584_SON/bug_584.cir`.
Its five DC points and all three mapped voltages/current agree on LU, Faer and
Intel against ngspice at 1 uV / 1 nA absolute plus 1e-4 relative. RSpice's pinned
runner also passes this example. It intentionally declares a transient method
in a DC-only circuit. That method is now explicitly reported inactive. The
caller-selected backend overrides its KLU preference visibly; this is selected
backend numerical agreement, **not execution or qualification of KLU**.
The final oracle report retains these exact policy disclosures; a review-found
generic-label loss was reproduced by two failing tests and corrected.

## Shared preparation changes

Whole root TIMEINT cards can dispatch `METHOD=trap`, `trapezoidal` or `7` to the
existing trapezoidal implementation while retaining supported tolerance/step
settings. The adapter refuses unknown companions, Gear, duplicate/conflicting
methods, scoped settings and mixed analysis contexts. The selected public
backend remains authoritative for a whole `LINSOL TYPE=KLU` preference, with an
explicit override observation. No new device equations, step controller,
factorization library or changed comparison bounds are implied.

This reuses the generated parser and typed integration policy; no handwritten
lexer or reference implementation is copied. Interpretation references are in
`timeint-method.sdoc`. Requirements remain Draft.

## What blocks the other 49

The final original-deck replay has 49 preparation refusals: all report an
unsupported physical directive, and two additionally report a nonlinear-core
card. The reached, first diagnostic cards group into 33 `NONLIN-TRAN RHSTOL`
settings, six device minimum-capacitance settings, three alternate breakpoint
controllers, two nonlinear search policies, two nonlinear magnetic cores and
three other option/controller settings. These are the next implementation
priorities; accepting their spelling would not implement their behavior.
Additional model/analysis gaps may become visible after those barriers.

The RSpice run has seven upstream passes, 26 failures, 16 unavailable reference
comparisons and one unavailable process result. One of those failures was an
include-mirror setup error; copying both exact hashed dependencies and retrying
reveals that this RSpice build lacks the requested exact BSIM-CMG108 builtin.
The initial setup failure is not evidence of a parser/model defect. Its seven
passes prioritize shared residual policy, capacitor initial conditions and
MOS/BJT behavior; its comparator scope differs from our mapped physical signals.

## Verification and limitations

Final managed tests: 1,253 passed, 45 prerequisite skips. The new suite includes
64 FsCheck cases with replay `3841,2026112933`, invalid/unknown/duplicate inputs
and atomic refusal checks. Red runs reproduced method and DC-policy refusals.
Initial fixture mistakes (decimal equality and an inadmissible generated work
budget) are retained separately, not product defects.

Final Stryker scope: the TIMEINT adapter and exact backend-admission character
span. A clean 70-test baseline precedes 22 kills, zero survivors/timeouts,
five compile-invalid candidates and three ignored duplicates. Invalid candidates
are unavailable mutation evidence, not kills. Broad instrumentation also creates
out-of-scope compile-invalid candidates; those are not selected outcomes. The
earlier snapshot with three unrelated baseline failures is excluded.
The mutated producer files are byte-identical to the final producers. The later
report-label correction has red/green regression and coverage evidence, not an
additional claimed mutation score.

Final full-suite Coverlet class scopes are: TIMEINT adapter 34/35 lines and 43/44
branches; requested coordinator 253/262 and 458/506; declaration extractor
267/270 and 423/494; oracle projection 51/52 and 94/150. These do not measure
native/vendor code or establish semantic completeness. An earlier concurrent
coverage/runtime attempt prevented module restoration; it is excluded, and final
coverage and qualification use separate builds. No new long fuzz campaign ran.

The authored RC method witness is not an original-deck gain. Its coarse version
has 13 native-current disagreements. An explicit 100 ns refinement agrees on
both CPU providers at all 1,008 native coordinates across three mapped signals;
the Intel attempt times out with both development and optimized native binaries
and provides no full-waveform GPU qualification.
No tolerance, missing value or excluded sample earns these agreements.

Three-sample child-wall medians for the newly agreeing original are 130.11 ms
for our five prepared optimized native child requests, 97.70 ms for ngspice's
original deck/RAW path and 63.79 ms for the cached debug RSpice core probe. The
warmed managed public pipeline separately measures 141.50 ms; its separate
native comparison without RAW output measures 42.67 ms. These have different preparation,
reporting and build scopes; they show no speed advantage here and are not a
release ranking. The RSpice reference-comparison runner is excluded from these
solver timings.

The final optimized-native 202-original replay preserves all 52 preceding
agreements: 52 agree, 44 execute without full qualification, two fail execution
and 104 refuse preparation. BUG_458 advances to execution but still does not
agree and earns no extra deck. The development-binary transmission-line timeout
does not reproduce with the optimized binary; TL1X_mpi executes but retains its
prior numerical disagreement. Development and optimized replay artifacts remain
separate. Managed qualification assemblies are Debug builds; only the fresh
native engine uses Cargo's optimized release profile. Sixteen routine Intel
circuit/provider/lifecycle tests and the separate FP64 kernel probe pass on
UHD Graphics 630, driver 31.0.101.2141. This does not override the RC timeout.

Raw artifacts, unsuccessful attempts, exact commands, input/source/runtime hashes
and replay reports remain under
`E:/Artifacts/Spice-blocked50-20261129T230556Z`. Bounded evidence:
`evidence/blocked-fifty-timeint-20261129.json`. Preserve the pending Meyer mutation
tests and frozen 4,411-mutant ledger; neither is part of this deck count. Canonical
main, CI and previously archived artifacts remain unchanged.

RHSTOL implementation checkpoint: cohort remains 1/50, 49 blocked, zero new
original agreements. Full regression preserves 52/202. See
[the qualification report](transient-raw-residual.md) and
[updated burndown](assessments/blocked-fifty-rhstol-20261130.svg).

MOS1 process defaults now have bounded CPU DC/AC/first-order-Gear evidence;
original cohort stays 1/50 and 49 open. See [the checkpoint](mos1-process.md)
and [burndown](assessments/mos1-process-burndown.svg). Meyer TRAP and its independent
audit remain unimplemented; a temporary admission-only attempt was reverted.

Meyer trapezoidal execution checkpoint: the three original MOS1 TRAP decks now
execute, but remain numerically unqualified on source/terminal currents. The
cohort remains 1/50 agreeing, with 46 preparation refusals and three executed
current disagreements. See [the physical audit and exact first mismatch](meyer-trapezoidal.md).
The next shared target is source-corner current sidedness/dense output, not
removing coordinates or weakening comparisons.
