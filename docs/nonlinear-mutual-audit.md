# Nonlinear trapezoidal mutual-flux audit correction

The nonlinear winding audit omitted mutual flux. A parallel plain diode selected
that audit path even though it did not change the winding constitutive law.
Consequently a physically correct coupled state could be rejected, while an
inconsistent self-only voltage could pass with every node's KCL balanced.

Five compiled tests failed before production edits. With two 2 H windings,
k=0.5, a 0.5 s interval and currents (0.25,0.5) to (0.75,0.75) A, the correct
mean winding voltages are (2.5,2) V. The old nonlinear audit instead required
(2,1) V. The public LU/Faer transient reached a winding audit discrepancy of
approximately 0.5 V. Earlier fixture compilation errors are excluded from this
causal red evidence.

Both linear and nonlinear trapezoidal paths now call one independent physical
flux reconstruction: L*dI plus every incident signed M*dI_partner. Partner order
and additive relationships are retained. The calculation reads branch currents
and physical coupling descriptors, not the integrator's assembled charge matrix
or residual. Voltage/relative bounds and unavailable nonlinear energy status are
unchanged. No device equation, solver convergence rule or model family changed.

## Independent checks

Tests cover positive and negative coupling, zero coupling, reversed partner
order, additive relations, a contradictory balanced-KCL state and actual public
LU/Faer current-ramp execution. Proptest checks 64 dyadic coupling/inductance/time
cases with fixed seed 2026112910; the broader Rust environment seed is 2026112926.
Full results are 63 library and 780 aggregate integration passes, seven ignored,
plus five existing mutual-inductance and five new focused passes. Repeated
focused/aggregate instances are not additional independent test definitions.

All 12 selected new helper mutations are caught after a successful unmutated
baseline; none are missed, timed out, unviable or supplementary. Each native log
records successful compilation followed by a focused assertion failure. Two
unrelated candidates in the initial enumeration were excluded by the explicit
file/function selection. This is not a full mutation score or a new frozen-
original survivor disposition.

An authored ngspice fixture uses an equivalent behavioral Shockley current law
with thermal voltage 1 V, keeping the same physical circuit and explicit winding
initial currents. This is not named diode-model conformance or an original corpus
gain. At all 33 native accepted coordinates, all six voltage/current signals
agree with bracketed interpolation of the 21 retained engine samples: 198 checks
per CPU backend, no exclusions or extrapolation. Maximum absolute differences
are 2.34e-15 or smaller. Bounds remain 1 uV/1 nA plus 1e-4 relative. Exact paired
CLI requests fail at the independent audit before the fix and complete afterward.

The initial native comparison helper passed a filename instead of RAW contents.
A second attempt collided with PowerShell's reserved Error variable and emitted
an invalid report; that artifact is explicitly retained as excluded evidence.
The final comparison uses terminating error handling and distinct variable names.
Neither failed attempt supports an agreement claim.

Focused instrumented integration coverage executes 133/175 eligible lines of
audit_configured.rs (76%). Rust branches, executable main, vendor code and
unexecuted profiles remain unmeasured. This is not cumulative with earlier audit
coverage scopes. Existing compiled baseline test/CLI images were copied and
hashed before coverage changed the normal build cache.

Intel routine verification passes 15 tests (6+1+8), and the separate six-case
UHD630 FP64/shape/corruption probe passes on driver 31.0.101.2141. These bounded
checks do not establish that the new coupled nonlinear fixture ran on GPU.

All new raw data is under E:/Artifacts/Spice-mutual-flux-fix-20261129T175317Z.
Reproduction uses Run.ps1 and Mutate.ps1 there, the retained qualified/mutation
sources, oracle.cir, paired-request.json and the repository's integration coverage
and Intel scripts. The new helper mutations are a separate current-source scope,
not additional frozen-original catches. Frozen epoch scores and the disposition
index remain unchanged. No new original-deck, performance, general nonlinear
energy, Linux, formal proof or arbitrary GPU qualification is claimed.
