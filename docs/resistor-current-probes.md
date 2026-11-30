# Physical resistor-current probes

Requested behavioral I(R) now inserts one cached zero-volt series sensor per
positive linear resistor and actual expansion frame. Original R identity and
AC replacement remain intact; synthetic branches have explicit zero AC and no
native observable alias. F/H controller admission remains unchanged. Unsupported
negative/nonlinear/DC-open resistor and other lead currents refuse atomically.

The frozen50 replay completes with12stock-ngspice-default agreements,5executed
unqualified,33refused:38remain. New original BUG_801/leadExp.cir agrees onCPU;
RSpice's reused upstream transient comparator also passes0mismatches. The source
is a negative test in explicit Xyce mode; this is the established screened
stock-ngspice-default scope, not Xyce conformance. No input/analysis was altered.

The authored forward/reversed/shared-current fixture agrees forOP/AC/transient
onFaer and actualIntel. The longer original Intel transient fails its bounded
engine operation; see exact point outcome in the evidence. Hardware failure or
timeout is not agreement.16routineIntel and independentFP64 checks pass.

1395frontend tests pass/47skip;11focused cases include64FsCheck cases replay
8113,2026113025.169StrictDoc documents,747IDs,423parents validate. Coverlet reports
24983/31047lines and8119/12075branches for this dependency scope; this is not
whole-project/native/device-kernel coverage or complete local-function coverage.

Stryker.NET5 emits no candidates for the selected pure constructor/record rewrite,
so it has no mutation score. Its7654generated unrelated/ignored/safe-mode cases
are not tested coverage. Three explicit physical-contract fault replays separately
change zero-series voltage, injectAC excitation and disconnect the sensed physical
resistor. All fail intended assertions after a passing11test baseline in distinct
artifact profiles; private source is restored. These are bounded fault replays,
not a substitute general mutation engine or a claimed Stryker score.

The authored RSpice reference report retains4failed assertions on generated
ngspice measurement nodes/branches missing in RSpice(NaN actuals). This is an
observer-mapping gap; it supplies no positive conformance result and establishes
no physical numerical discrepancy. Do not silently replace missing values with
zero or remove genuine user observables. Raw names/results remain preserved.

Git commit discovery now trusts only explicit roots for each read-only invocation,
fixing exFAT identity acquisition without global configuration changes. Source
content hashes and Git identity remain distinct. Raw/bounded results, timings,
commands and limitations: [evidence](../evidence/resistor-current-20261130.json).
Timing scopes differ; no solver speed ranking follows. No new standalone fuzz,
Linux/fullGPU/fullSPICE/production/formal qualification is claimed. PowerShell
orchestration coverage is unmeasured; actual contract replay execution is retained.
