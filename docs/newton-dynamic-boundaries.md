# Newton dynamic boundaries — 2026-11-29 UTC

Four frozen raw survivors are now caught in current-source targeted replays:
1308:77 history-bound strictness;1318:81 MOS model-admission inversion;
1438:52 damping OR-to-AND;1449:26 lost damping-count increment.
**No production equations, tolerances, solver policy or model support changed.**
Raw frozen totals remain3660caught/684missed/12timeout/55nativeUnviable.
These are test/qualification improvements, not four fixed production defects,
a whole4411current-source rerun or new original-deck gains.

The new tests use actual LU/Faer corrections and an independent inverse-Shockley
voltage/current check. A large first correction must be limited even at full
line-search alpha, and its accepted damping must be reported. A zero-residual
stationary case independently verifies zero provider calls and zero reports.
A separate admission sentinel checks exact equality versus the next binary64
value at an algebraic-history boundary before provider work. Its exact3/16
scale uses absolute1/8 and relative1/2 with a zero reference; those broad
settings isolate admission and are not recommended physical tolerances.

## A shared test-masking cause

The first six-candidate replay caught three original survivors and two already
caught supplementary netlist-field mutations, but still missed model admission.
The existing negative test changed only the first MOS in a multi-channel fixture.
Both `any(oxide!=0)` and `any(oxide==0)` were true in that mixed collection, so
both implementations rejected and the test could not distinguish them.

The final fixture isolates a single zero-charge channel (admitted stationary
state), a single positive-charge channel (Unsupported before provider work),
and then retains a mixed control. Its separate replay catches the original
admission mutant. This pattern matters for other collection predicates: a
mixed fixture alone can mask an inverted condition despite executing the line.
Intrinsic Meyer/native trapezoidal charge remains unqualified; this adds no
new device execution capability.

## Verification and scope

Final unmutated qualification passed59library and756integration tests, with
7explicit optional prerequisites ignored. An extra fresh baseline retained
actual unit/aggregate/CLI executables and SHA256/profile/features metadata;
it binds tested source to executable bytes rather than relying on a cache name.
Mutable mutation snapshots/caches were separate from immutable qualification
source. Owned packages were cleaned before each separate mutation invocation
and normal/coverage root reuse. Every current native diff matches the frozen
diff hash, with full logs and failure names retained.

Initial replay:6native candidates,5caught/1missed. Final admission replay:3native
candidates,3caught. Across those stages, four distinct original raw survivors
are caught; the same two supplementary fields were already caught historically
and must not be counted as new gains or combined into a synthetic score.

Proptest ran64cases per configured test invocation with explicit seed2026112904.
Minimized mutant failures were n=28,t=20 for the OR-to-AND predicate and n=1,t=20
for the lost increment (amps=n*1e-5,Vt=t*1e-3). The raw regression file and logs
are retained; bounded evidence records both inputs. The coverage helper's
88320261103 environment seed is overridden by that explicit module seed.
No new long fuzz campaign is claimed.

Five standalone focused tests passed under instrumentation, measuring
419/1111owned Newton lines (37.71%). Stable Rust branch coverage is unavailable.
This is a focused scope, not coverage of the full passing suite or repository.
Intel routine15tests plus the UHD630FP64 probe pass; they do not qualify these
whole decks, nonlinear GPU parity or a speed benefit. No new ngspice/RSpice,
Linux, new circuit-deck or production qualification is claimed. Scalar diode
witnesses have zero charge and do not establish general transient-Q correctness.

The initial boundary fixture omitted the relative tolerance's absolute floor
and failed one assertion (754integration passes,7ignored). That failed attempt
is retained. Only the test oracle was corrected to the exact documented scale;
no product bound was relaxed. The first missed admission replay is likewise
preserved rather than overwritten by the final catch.

## Reproduction and evidence

Source changes are tests/newton_dynamic_boundary_contracts.rs and its existing
mutation_suite registration. QUAL-NEWTON-DYNAMIC-001 remains Draft. The precise
inputs, tool versions, source/test/executable hashes, outcomes and failure
names are in [bounded evidence](../evidence/newton-dynamic-boundaries.json).
Raw artifacts and both replay snapshots remain under
E:/Artifacts/Spice-newton-dynamic-contracts-20261129T072238Z. The retained
Verify.ps1 and Verify-Final.ps1 contain exact native commands; baseline-binding
retains tested executable hashes and compiler artifact records. Production
newton.rs in the qualified Git archive matches the frozen module byte-for-byte;
the current working copy differs only by line endings.

To repeat the five focused tests, use an existing pinned checkout and an existing
writable E: artifact root; validate both directories, create a unique run child,
set supported CARGO_TARGET_DIR and TEMP/TMP within it in a fresh PowerShell
process, then run `cargo test --locked --offline --test newton_dynamic_boundary_contracts`.
The full matching baseline is `cargo test --locked --offline --features mutation-suite --lib --test mutation_suite`.
This checkpoint uses cargo's existing mutation aggregation, not a cargo-nextest
or managed Stryker run. No CI was dispatched.
