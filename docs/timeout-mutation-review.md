# Frozen mutation timeout review — 2026-11-29

All twelve raw native Timeout records are now reviewed. **Their frozen outcomes
remain Timeout. No production fix or new mutation kill is claimed.** Eleven
mutate `CscPattern::union`; one mutates the homogeneous-constraint root walk.

Every mutant built successfully in roughly20–33 seconds. Every native test phase
then exhausted its roughly120-second deadline. These are test-phase stalls,
not the four separately reviewed Windows executable-removal failures. The raw
cohort still contains3660caught,684missed,12timeout and55nativeUnviable outcomes.

## Common non-progress mechanisms

CSC union maintains two sorted-column cursors. A correct iteration must consume
at least one remaining row, decreasing `(left_end-left)+(right_end-right)`.
The eleven operator edits each have a small canonical-pattern witness where
the loop guard remains true but both cursors remain unchanged:

- Reading at an empty column's end can incorrectly consume the first smaller
  row belonging to a later column. Neither current-column cursor then advances.
- Replacing an advance guard or row equality can skip the only cursor update.
- Multiplication by one in place of increment leaves that cursor unchanged.

The retained finite checks cover both cursor directions with four input shapes.
Normal one-step controls reduce the rank; mutant one-step states are fixed
points of cursor selection. Appending the selected output row does not alter
that selection state, so such a mutant can repeat and grow its result until
interrupted or resource failure. This is source-level reasoning plus bounded
transition models, not a native rerun, formal proof or captured historical
stack/memory diagnosis. A mutant may panic on one input and stall on another.

The root-walk predicate edit changes `parent[i]!=i` to equality. The initialized
reachable state `parent=[0,1], i=0` terminates normally, but the mutated path
compression leaves both parent and index unchanged while its condition stays
true. The retained model checks precisely this self-root state.

Every model identity/operator was checked against the actual native unified
diff, with original/mutated lines and checksums retained. Current `sparse.rs`
matches the frozen module hash. The normalized extracted root helper matches
the frozen helper; no whole-module identity is claimed for `backend.rs`.

## Why a failed test still became Timeout

Two native logs printed explicit `test ... FAILED` lines before the aggregate
process timed out. One includes the existing three-second owned CSC liveness
probe. Other in-process callers in the same aggregate can continue or stall
after a failure has been recorded. The bounded probe therefore does not bound
whole-suite termination. Native Timeout must not be relabeled Caught from those
lines alone. Remaining timeout logs had no such exact failed-test marker.

MUT-PROGRESS-001 remains Draft. The existing subprocess probe/set-oracle property
is useful evidence, but aggregate caller isolation/termination remains an open
runner-qualification gap. Do not change the correct CSC algorithm just to stop
arbitrarily non-progressing mutated algorithms, or intentionally run an
unbounded reproducer to fill a score.

## Evidence and limits

`evidence/timeout-mutation-review.json` records all12native identities, phase
outcomes/durations, log/diff hashes, exact operator matches and eleven CSC plus
one root transition witness. Original raw data and model source are under
`E:/Artifacts/Spice-timeout-review-20261129T042512Z`. A fresh bounded model check
and its inputs/output hashes are under
`E:/Artifacts/Spice-timeout-publish-20261129T051939Z`.

The previously executed unmutated baseline is referenced explicitly as prior
evidence:59library and751integration tests passed,7ignored, including the
bounded CSC probe; the property configuration uses256cases, seed2026103001.
This publication adds no fresh native test, coverage, GPU, Linux or whole-deck
qualification. Only StrictDoc parsing, native artifact/source integrity checks
and finite PowerShell witness checks ran here. Historical stacks and mutation
memory growth remain unavailable.

All12timeout review names are now indexed separately from raw missed mutants.
The index still has311raw missed identities outside `processed_names`; some
have preliminary notes. Reviewing a timeout cause is not resolving its aggregate
runner gap or reducing frozen counts. Continue survivor triage in issue63.
