# Fifty-deck execution checkpoint — 2026-11-29

**Two additional original decks agree; this fifty-deck request is not complete.**
The full 202-original regression now has **52 agreements, 43 executions without
complete agreement, two execution failures and 105 preparation refusals**.
All 50 previous agreements are preserved. Nothing unattempted or reference-
rejected is counted as passing. The current fifty-circuit cohort is recorded in
`compat/ngspice/fifty-20261129-inventory.json`; already agreeing originals are
excluded. Empty/non-numerical fixtures remain in the full corpus but are not
used to earn a numerical circuit gain.

| Original | Before | Verified current result |
|---|---|---|
| `ngspice/resistance/res_array.cir` | OP/AC agree; transient interpolation differs by up to 1.59 mV | OP, transient and all 201 AC points agree; 12 mapped signals per analysis |
| `xyce/Netlists/ABM_ATAN_TAN/atan_tan.cir` | Transient differences up to 21.3 mV | All six mapped signals agree at all 59 native transient coordinates |

Both new agreements pass through the ordinary requested-analysis coordinator
with **LU and Faer**, original inputs and established comparison bounds. The
full 202-case run uses Faer. There is no native-grid replay, omitted analysis,
missing-data zero substitution or weakened comparison tolerance. The cumulative
52/202 figure is distinct from the two gains in this fifty-deck request.

## Shared fixes

A memoryless network can solve both a coarse and a subdivided endpoint exactly
while reporting an inaccurate curve between endpoints. Adaptive execution now
also compares its independently solved midpoint with endpoint interpolation.
This applies to linear networks without charge and the qualified grounded
R/V/I/behavioral-voltage subset. Nonlinear storage is explicitly excluded.
The report identifies the active interpolation control. The frontend selects
bounded output control for qualified sine/behavioral examples, respects the
authored step ceiling, limits known sine intervals to one eighth period and
preserves explicit fixed TIMEINT requests.

Behavioral point solves use separately tighter voltage/relative convergence
bounds so a nearly zero output is not sampled from a stale roughly one-volt
control. This does not equate ampere and volt tolerances. Authored VNTOL is now
evaluated and carried through the public request, initial/step Newton policy and
effective-bound report. Duplicate, invalid, mixed-analysis and unsupported
whole-card contexts refuse atomically. Numerical options do not silently enable
missing physical model families; the MOS amplifier still needs its MOS2 model.

A separate retry defect was reproduced at three seconds with a 100 ps minimum
step: floating-point addition produced the same candidate endpoint repeatedly.
Both local-error and nonlinear-failure retry paths now require a smaller
representable endpoint. The regression returns NumericalFailure instead of
exhausting its attempt budget on identical retries.

## Results that remain open

The exponential/natural-log and logarithm originals execute on both CPU providers
but remain outside the default-ngspice comparison bounds. Independent checks on
each solver's own recorded grid found zero engine constitutive-relation failures;
ngspice has eight EXP deviations (maximum 16.8746) and three natural-LOG deviations
(maximum 0.00359434) at the same established bounds. These are supplementary
diagnostics, **not extra native agreements or a demonstrated cause of the native
error**. The earlier LOG10 diagnostic was inappropriate for the actual default
ngspice natural-LOG interpretation and is retained as an invalid attempt. This
does not claim Xyce LOG10 dialect conformance.

RSpice's upstream comparator passes tangent/arctangent, EXP/LN and LOG. Its
resistor-array reference comparison is unavailable because its frequency table
contains no comparable data; this is not a numerical failure. Its scopes and
dialect adaptations differ from our complete mapped-observer comparison.

The two FD SOI sweeps in the full baseline have no configured optional provider.
Separate enabled-provider attempts were stopped incomplete and earn no gain.
The existing provider reproduces a roughly 1.38–1.50 second cold-process path
per single point. The complete upstream SOI comparator passes after copying its
model dependency; an earlier missing-include mirror attempt is unavailable
evidence, not an RSpice defect. Provider setup reuse and complete FD sweeps remain
open. The SQRT original now executes its full transient on LU and Faer, but remains outside default-ngspice agreement bounds.

## Verification and limits

Final-source Rust verification passed 63 library, 768 aggregate integration,
five interpolation/retry, three voltage-bound and three graph-boundary tests; seven optional tests
remain ignored. The .NET frontend passed 1,229 tests with 45 prerequisite skips;
19 focused contracts pass, including 64 FsCheck cases for each of the voltage
and frequency properties. Replay pairs are `3841,20261129` and
`3841,2026112921`; the initially invalid even-gamma property seed is retained
and excluded. The full Rust environment seed is `2026112921`.

The full Client suite passed 95 tests, including the legacy fourteen-parameter constructor/deconstruction and optional metadata round trips.

The physical curve tests check 8,200 independently chosen off-grid coordinates
on LU/Faer, plus an exponential behavioral curve, constant controls, linear and
nonlinear storage exclusions and minimum-step failure. These are finite tests,
not a global accuracy proof. No new long fuzz campaign ran.

The unchanged VNTOL adapter has 18 Stryker kills and one raw survivor out of 19
tested candidates. The survivor is scoped-equivalent under the actual finite-
or-missing scalar producer: missing defaults to zero and is still rejected;
finite nonpositive/positive cases are unchanged. This is source reasoning, not
a formal proof. An ignored duplicate and broad pre-filter compiler errors are
retained and are not part of that score. Earlier whole-method instrumentations
did not produce a useful selected score and are not passing mutation evidence.
The earlier interpolation checkpoint caught all 11 selected native candidates. The later graph helper has its own frozen input/replay evidence; these are different scopes.
The historical frozen 4,411-mutant campaign is unchanged.

Latest six-case Coverlet collection measures source-resolution preparation at
15/16 lines and 33/40 branches. Earlier focused collection measures VNTOL preparation at 13/13 and 16/16, and the
broader declaration extractor at 187/265 and 238/464. The first full-run collector
contained zero eligible lines and is unavailable coverage. The separate native
five-test coverage measures `configured.rs` at 310/433 lines (71.59%); native
branches, vendor C/model internals and unexercised code remain unmeasured.

Intel routine verification passed 15 tests and the separate UHD Graphics 630
FP64/shape/corruption probe (driver 31.0.101.2141). This does not qualify these
whole decks on GPU. StrictDoc 0.30.4 parses 149 documents/703 unique UIDs in the
isolated checkpoint, excluding unrelated pending work. Requirements remain Draft.

All raw inputs, tool logs, failures, manifests, source overlays and executable
hashes remain under `E:/Artifacts/Spice-fifty-decks-20261129T124453Z`. Reproduction
uses its `Run-PointRelative.ps1`, `memoryless-inventory.json` and `Run-Full.ps1`
with explicit engine/backend/oracle paths. The ordinary source checkout remains
on its existing drive. No CI, main merge, dependency upgrade or full SPICE/GPU/
Linux/production qualification is claimed.

Bounded evidence: `evidence/fifty-decks-20261129.json`. Latest full replay: `full-seeded-faer/summary.json` (299.035 seconds under concurrent verification; not a comparative speed result). Burndown: [current request](assessments/fifty-20261129-burndown.svg).

## Follow-up: square-root source graph

SQRT(0) now returns zero with an explicitly selected zero Newton slope; negative
real inputs still refuse. This is a solver boundary convention, not a classical
derivative. Grounded memoryless source graphs are seeded in dependency order,
then solved with the selected real provider and checked against the original
nonlinear equations. Source order and terminal orientation are tested. Cycles
fall back to the existing Newton path, with a bounded child-process liveness
regression. Storage and other model families do not acquire this seed.

The original SQRT transient retains 7,457 engine samples and compares all six
mapped signals at 90 native coordinates. It executes, but ten root samples and
nine squared-output samples exceed the established comparison bounds. At its
own coordinates the engine has zero SQRT/square constitutive failures; the
native raw file has ten SQRT and 22 square-relation failures at the same bounds.
These diagnostics do not establish the cause or override strict disagreement.
This extra execution is not a third agreement in the fifty-deck request.

The final graph fixture checks a signed identity follower as well as the square,
so an incorrect internal sign cannot hide behind an even function. It checks
physical currents and one counted seed solve with no corrective Newton iteration
on its analytic fixtures. Initial tests checked only the corrected final answer,
allowing several seed defects to survive. The raw first mutation run and later
replay are kept separately: the first run caught seven, missed five and timed out once; the final replay caught all thirteen with no timeout. A replay attempted without the required owned Cargo
profile refresh reused stale artifacts and failed its baseline; it is excluded.
The clean rebuild and actual final replay are recorded in
`evidence/behavioral-source-graph-20261129.json`.

Focused graph tests cover 254/1,142 lines of the whole `newton.rs` file (22.24%);
seven scalar tests cover 72/112 lines of `expression.rs` (64.29%). These are
focused file scopes, not a product-wide percentage; Rust branches are unmeasured.
Full native/managed checks and the Intel divider/solver/lifecycle checks pass.
The prior native attempt without the configured Intel provider is retained as a
bootstrap failure. No new long fuzz campaign or arbitrary GPU-deck qualification
is claimed. Forty-eight new agreements remain open in issue #65.
