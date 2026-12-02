# Frozen 50: execution gaps versus reference differences

The final same-source full-50 replay has 30 executing originals and 21 agreeing
originals, with nine strict differences, sixteen preparation refusals and four
execution failures. It completed in 787.8378662 seconds, retained all twenty prior
agreements and passed the final source gate plus independent rehash of all 267
recorded inputs. No deck remains unattempted. This assessment does not turn
diagnostics into original-default gains. See the
[final checkpoint](../../evidence/blocked-fifty-20261202-final.json) and
[updated burndown](blocked-fifty-20261130-current.svg).

## New implemented behavior

BSIM1 level 4 now reaches the Rust-owned DC solver through the typed frontend,
full native model node inventory, Newton residual/Jacobian assembly, current and
power accounting, and module provenance. The original requests 501 coordinates
and contains five devices with ten private series-resistance nodes. Faer passed
all 12,024 mapped scalar comparisons. This is one CPU original-deck gain, not
whole-family AC, transient, noise, Linux or GPU qualification.

The complete Intel replay timed out on coordinate 1. A separate replay of that
unchanged coordinate succeeded in 36.2376531 seconds with two GPU solves. This
explains the 30-second child deadline without establishing the other 499 points.

## Nine retained numerical disagreements

These remain failures in the original-default conformance report. They should
not automatically become requests to change the product's physical equations.

* Four diode sidewall cases were checked against an independent monotonic solve
  of their series-resistor and parallel-exponential equations at 44 forward-bias
  coordinates. Product current error was at most 1.84e-15 A; default ngspice
  current error reached 1.04e-4 A. Analytic depletion capacitance also supports
  the product result within this population. Separate tighter native controls
  produced zero failures across all 1,220 mapped values on the four complete
  61-point grids, at unchanged comparison bounds.
* The fifth diode case, with NBV avalanche, also agreed with a separately refined
  native reference over all 265 mapped values on its 53-point grid. It was not
  included in the independent positive-bias circuit-equation experiment.
* The three VBIC cases were reevaluated through the actual same provider at all
  13 local coordinates over 909 points. Product internal residuals were below
  2.5e-16 A, while default native states left residuals up to 2.55e-5 A. Tighter
  native diagnostics approached the same state and passed all 1,818 tested
  collector/base comparisons. This is not a full refined all-signal deck claim.
* The remaining `ddt` case has two native startup currents equal to zero, at
  1e-7 and 2e-7 seconds, whereas the positive-time analytic derivative is nearly
  pi amperes. The product matches pi*cos(pi*t) over all 50,022 positive-time
  samples, with maximum error 4.16e-9 A. The initial operating-point sample is
  excluded only from this derivative diagnostic, never from the original report.
  Matching a reference's derivative-history startup convention is a separate
  compatibility question, not evidence to silently add a physical current delay.

The bounded evidence is in
[diode-reference-quality](../../evidence/diode-reference-quality-20261202.json),
[VBIC reference quality](../../evidence/vbic-reference-quality-20261202.json), and
[ddt reference quality](../../evidence/ddt-reference-quality-20261202.json).
All modified-reference controls and raw files remain on E:. No original was
changed, no bound was relaxed, and none of these diagnostics earns a deck gain.

## Measured execution-path overhead

The existing timing helper performed one warmup and one measured repetition.
The measured BSIM1 sweep used 501 cold prepared-JSON child processes: 178.492 s
total. Ngspice's complete original text sweep used one process: 0.195 s. The
pinned RSpice probe completed 501 points in 0.652 s, including its own parser;
that timing probe does not compare its numerical signals.

These builds, startup counts and input paths differ, and concurrent verification
was active. This is neither a solver-only speed ratio nor a statistically broad
benchmark. A later component profile measured about 23–25 ms for a minimal cold
process. Debug traces at two BSIM1 coordinates spent about 82 ms between request
validation and circuit compilation, versus 2–13 ms from compilation to completed
Newton. These later, less-contended samples do not partition the historical
178-second total. They identify repeated preparation as well as process startup:
merely removing launches does not remove all the cost. Persistent or native sweep
execution with compiled-plan/model-context reuse merits a separate bounded design
and verification effort; no batching speedup was implemented in this checkpoint.
See [timings and limitations](../../evidence/bsim1-timings-20261202.json).

## Scope of the remaining work

Real preparation and execution gaps remain in distributed transmission behavior,
digital/XSPICE models, noise, nonlinear sensitivity/pole-zero execution and
selected options/resource profiles. The reproducible LTRA history-knot failure
and original history-budget exhaustion remain open. Requirement parsing, selected
mutation checks and scoped coverage do not establish full SPICE compatibility.
