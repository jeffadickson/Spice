# Critical forward startup recovery

Scope: the user-authorized four execution failures and shared convergence blockers.
The failing reduced test shows that a 0.6 V subcritical prediction scales an entire
3 V linear source correction down to 0.25 V. The adder trace identifies a BC junction
near zero bias controlling the same global limiter. This is a hypothesis about
that original failure, not a statement that the deck has passed.

Reuse: pinned ngspice e828574 devsup.c provides the conventional critical-voltage
boundary; pinned RSpice 29c28a0 core-base solver/newton.rs uses a positive logarithmic
PN increment. Keep the existing common MNA direction and line search, using the
critical boundary/logarithmic increment only while linear source constraints are
infeasible. Retain the prior thermal limiter once feasible, the exponent-domain
ceiling, reverse/avalanche safeguards and strict final physical convergence.

Alternatives rejected: longer timeouts, looser waveform bounds, altered decks,
unbounded Newton iteration increases, or promotion of the failed always-physical-
merit experiment. Full native GP dynamic integration remains a separate model
project. This bounded change requires no new dependency. Float logarithms and
constitutive coupling are tested numerically; no Dafny/formal proof is claimed.

Verify the reduced counterexample, finite/domain and damped-direction properties,
existing nonlinear/continuation regressions, original four against ngspice and the
pinned RSpice validation contracts, and frozen-cohort retention before counting
new agreement. Keep failed experiments and compare limits unchanged.

Measured disposition (December 5): the global PN feasibility policy regressed
MOS/line runtime. It was replaced by an explicit wire recovery profile, enabled
only for PN composition without excluded MOS/native/line families. Conservative
is the wire default. A residual-excess merit is used only during infeasibility;
strict physical residual/update acceptance and budgets remain unchanged.
Requested PN transients use trapezoidal by default, preserving explicit methods.

The unchanged original four replay with scoped recovery and exact line reuse
completed with valid provenance: both LTRA originals and the four-bit adder
execute, none agrees within all established waveform bounds. VBIC OP agrees,
AC disagrees and transient still reaches its unchanged30-second limit. An exact
fixed-bias two-entry VBIC memo did not clear that limit. Debug tracing reached
0.888 microseconds of the original1-microsecond request; this is evidence of
progress, not completion. A medium dense-buffer threshold experiment also timed
out and was reverted. No newly agreeing original deck is claimed.

The independent source review identified native LTRA cache reuse in audits and
missing mixed-family selector tests. Audits now invoke stateless native replay;
a native owner test verifies that auditing does not populate native prefix slots.
VBIC audit recomputation is tested against deliberately corrupted solver memo
current. Three mixed PN/excluded-family selector cases were added;139 selected
frontend tests passed. These consistency checks reuse the same model physics;
ngspice and RSpice remain separate reference evidence.

Follow-up isolation: an idle identical-input line A/B completed in15.832s with
prior solver-owned native audit caching and exceeded30s with stateless audit
replay, even with the old transient stopping logic. A phase trace reached the
47ns authored stop (6089 accepted records) before deadline; replaying every full
prefix statelessly dominated the remaining work. The revised audit design uses
an independently constructed native context that sees accepted prefixes only.
It never reads solver memo entries. Cached native prefixes remain qualified
against stateless replay in dedicated differential tests, every accepted point
is audited, and both owner peaks are counted under the unchanged payload bound.
This is state isolation, not an independent cache algorithm or physical model.

The subsequent bounded checkpoint executes all four originals and all six
requested operations under the unchanged30-second child deadline. Exact Faer
structural reuse, indexed audits, explicitly accepted LTRA load reuse and buffered
complete result transport clear the execution failures. None fully agrees with
the stock-default oracle. Complete RSpice root maps also fail those strict stock
bounds; VBIC AC agrees among all three after only oracle OP-tolerance refinement.
See [the checkpoint assessment](../four-execution-checkpoint-20261205.md) and its
bounded evidence for scope, failed experiments, mutation/coverage limits and
the distinction between execution progress and numerical qualification.
