# Bounded diode avalanche vertical slice

Target the original PJ/JSW/CJSW/BV15/NBV.3 sweep, without altering its53points
or requested capacitance. Preserve all old no-breakdown wire/default behavior.

Reuse assessment: SpiceSharp3.2.3 MIT Biasing.cs/Temperature.cs already complement
our MIT-derived junction charge, but have no NBV parameter. Reuse their bounded
reverse-current/derivative and parameter-fit structure; NBV follows the published
ngspice parameter semantics. Do not copy RSpice Personal Use1.1 or GPL Xyce code.
A full foreign simulator runtime would defeat the existing replaceable solver
contract. A bounded adapter over the existing current/charge primitives satisfies
the native Rust requirement without another solver or duplicate charge equation.
Primary sources are SpiceSharp commit34484fa6c66d636f6983626a0a770f75c0484553,
Components/Semiconductors/Diodes/Biasing.cs and Temperature.cs, and ngspice
src/spicelib/devices/dio/dioload.c and diotemp.c. Source inspection is not execution.

Add optional effective breakdown knee/thermal voltage to SpiceDiodeModel, absent
by default. The native scalar law returns current and its positive derivative;
no hidden Gmin, overflow clamp or transport-charge qualification. Initially TT0,
27C, positive parameters, effective knee beyond three forward thermal volts.
The managed preparation layer performs effective parameter calibration, as it
already does for temperature. For equal/omitted NS it merges bottom/sidewall
current but retains distinct depletion storage. Current ngspice calibrates using merged saturation current; omitted NS uses bottom avalanche current. The optional effective current_scale captures this explicitly. Older ngspice/ngspice master and Xyce differ: primary current imr/ngspice master and executed47+ references determine this profile. Refuse distinct-emission/temperature/transport profiles until separately qualified.

Trace native model validation, current/audit/AC derivatives, compilation and
Newton trial limiting together. Reverse-bias steps now can grow an exponential;
ordinary reverse-floor logic alone is unsafe. Bound avalanche growth in the
same full-MNA-vector scaling used by existing trial control, preserving all old
no-breakdown behavior and acceptance tolerances.

Red analytical/derivative/domain/convergence tests precede production changes.
Then run relevant native/managed regressions, schema export, actual original
comparison on LU/Faer, charge probes, properties/mutations/coverage/StrictDoc and
actual Intel circuit plus FP64 gates. No deck gain until all original outputs
and coordinates agree. Preserve partial/unverified work rather than claim success.

Current primary source: https://raw.githubusercontent.com/imr/ngspice/master/src/spicelib/devices/dio/diotemp.c (totalSatCur) and dioload.c (omitted-NS vdsw). Source inspected; no implementation copied. Independent reviewer identified and red/green regression covers small-NBV forward ceiling: forward VT remains distinct from reverse growth VT.

Review also caught omitted NBV default: current ngspice diosetup.c inherits N. A nonunit-N adapter regression failed before correction and is included in final checks. Source: https://raw.githubusercontent.com/imr/ngspice/master/src/spicelib/devices/dio/diosetup.c .

Verified checkpoint details: evidence/diode-avalanche-20261130.json. Reproduce native checks with cargo test --locked --test diode_avalanche (PROPTEST_RNG_SEED2026113005/PROPTEST_CASES256), and the standard mutation-suite/library tests. Use a separate E: target for LLVM coverage and a separate private source/target for mutations. Managed coverage uses the pinned ANTLR jar, --artifacts-path and XPlat Code Coverage; all exact logs/commands/tool hashes are retained under the bounded evidence raw_root. StrictDoc parsing used the real SDReader over166documents. Native stable branch coverage is unavailable. New malformed profiles and deterministic independent derivative properties ran; no fresh general fuzz campaign or Linux evidence is claimed.
