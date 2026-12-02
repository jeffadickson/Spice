# Bounded complete linear sensitivity execution

Generated control syntax dispatches a distinct typed analysis for
`sens v(node[,node]) dc` or `sens v(node[,node]) ac lin 1 start stop`.
Original output polarity, branches, functions, golden plots, loops, counts and
exit status remain active. Parenthesized real/imaginary scalar pairs and complex
operand power use the generated expression tree. Real-only reporting and existing
real power domain errors keep their separate contracts.

The driver reuses the public native solver and two-scale central perturbations.
It supports bare explicit root R/V/I DC and RLC/V/I AC at nominal temperature,
at most16 elements. Named models, hierarchy, instance assignment tails, parameter
declarations, signed AC magnitudes, transient sources and wider sensitivity sweep
shapes refuse explicitly. Zero-magnitude AC sources preserve their original phase.
Each active physical basis uses four solves; secondary multiplicity and scale
fields use chain rules. Coarse/fine derivatives and actual steps are retained.
Failed solves, nonfinite values, unstable derivatives, malformed results and
cancellation cannot publish successful partial derivative populations.

The four sens-dc-1, sens-dc-2, sens-ac-1 and sens-ac-2 circuits declare
26/149/51/118 engineering columns. Explicit R/C/L overrides model defaults and
geometry. Temperature derivatives vanish at nominal temperature with zero default
coefficients. Noise and RF-only fields do not enter these DC/AC stamps; initial
storage does not enter steady linear AC. Inactive zeros require these admitted
laws and are checked against every native column. Inactive derivative SI units
remain null/unqualified instead of inheriting a native RAW voltage tag.

The laws and interfaces were checked against ngspice47 primary source:
[resistor](https://github.com/imr/ngspice/blob/ngspice-47/src/spicelib/devices/res/restemp.c),
[capacitor](https://github.com/imr/ngspice/blob/ngspice-47/src/spicelib/devices/cap/captemp.c),
[inductor](https://github.com/imr/ngspice/blob/ngspice-47/src/spicelib/devices/ind/indtemp.c)
and adjacent parameter tables. Downloaded files/hashes stay at the recorded E:
root. The pinned reference implementation's adjoint design informed this work;
no new solver or interpreter is introduced. A transpose-solve transport is not
currently public, so this bounded driver uses finite perturbations. No speed
advantage over an adjoint implementation is claimed.

Every solve has a fresh execution nonce and ordinal. Returned case identity must
match. A generated managed fingerprint binds physical input, output, phases and
parameter metadata to reporting and comparison. This is distinct from the native
request digest. The archived base request is copied; editing it cannot alter the
owned plan. Source review found stale-point and signed-magnitude risks, addressed
with identity binding, an explicit refusal and a synthetic replay regression.

The ordinary requested-deck CLI archives typed analytic results without inventing
native point rows. Corpus comparison checks the full mapped population and complex
frequency before agreement. Original control execution is checked separately.
Reporting-only oracle projections export full maps, while untouched ngspice
originals also execute independently. Diagnostic copies are never counted as new
original inputs. Evidence, timing, coverage and remaining limits are in
`evidence/linear-sensitivity-execution-20261202.json`.

Requirements remain Draft: wider models, temperature/sweeps and inactive SI units
remain open. No full SPICE, Linux, whole-corpus GPU or production claim.
