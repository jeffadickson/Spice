# Constant-base Gummel–Poon DC checkpoint

This implements a bounded model family, with zero newly agreeing original decks.
The three supplementary originals now execute all 41 DC points on LU, Faer and
actual Intel. They do not replace rows in the frozen fifty. Its prior result is
24/50 with the explicit algebraic-output policy and 23/50 under ordinary output
comparison; retention on the new committed checkpoint is verified separately.

## Behavior and architecture

The new typed `gummel_poon` element preserves collector, base, emitter, substrate
and every native setup-created voltage node. The model-only C package reuses
pinned BSD ngspice device equations. Rust owns compilation, Newton iteration,
linear backend selection, physical audits and the application protocol. There is
no foreign simulator parser, nonlinear solver or analysis runtime in this bridge.

The supported profile has constant effective base resistance after temperature
processing, no RCO declaration, and DC-only execution. Existing bounded BJT
composition remains separate. Variable RB, quasi-saturation, GP AC/transient,
noise, pole-zero and sensitivity remain unsupported. Preserving charge/noise
scalars in metadata does not implement those analyses. Native intrinsic `@q[ic]`
is not universally the same as the external collector sensor current.

The [historical reuse assessment](assessments/gp-dc-reuse-preimplementation-20261203.md)
records the pre-implementation decision, candidate versions, licensing and exact
primary-source references. Its statements about unavailable implementation are
historical. Follow the build/proof instructions in `evaluation/GummelPoon.Kernel`.
Only the qualified model-only provider is selected using `SPICE_GP_HOST`.

`examples/gummel-poon-series-dc.json` is a structured operating-point example
with actual nonzero series resistances, area and multiplicity. Its three private
nodes are explicit for that fixed topology. The generated netlist frontend
queries the module's real setup order when preparing a deck; callers must not
infer another model's internal nodes from this example.
The bounded connectivity heuristic can warn about these native private nodes;
this example separately verifies numerical convergence and physical audits.

## Numerical evidence

| Comparison | Actual outcome |
| --- | --- |
| Unchanged stock-ngspice originals | 294 mapped checks/backend, 41 failed/backend, no missing maps |
| One tighter/no-bypass reference diagnostic per deck | All 294 checks/backend agree on LU/Faer/Intel |
| RSpice-reported mismatch samples versus ours | 23 samples across three backends: 69 checks, zero failures |

The tighter-reference diagnostic changes reference options only to
`reltol=1e-9 abstol=1e-15 vntol=1e-10 bypass=0`. Product requests and responses are
unchanged. This combined diagnostic does not isolate any one option and earns
no original-default credit. RSpice's emitted mismatch lists are capped and use
rounded references; the 69 checks are not a complete three-way signal-map test.
The maximum absolute difference in those selected RSpice/product checks is
2.2185897563531398e-10 in the respective signal units.

A separate same-model residual witness reconstructs private voltages from the
original constant resistances and recorded source currents. At these inferred
biases, the NK native-default internal residual reaches 52.587 microamps versus
8.88e-16 A at our states; the RCE witness reaches 15.266 microamps versus
5.08e-15 A. These are finite diagnostics with reconstruction assumptions, not
captured native hidden states or a general claim that the oracle is incorrect.
The stock comparison failures remain retained.

## Effective-temperature correction before promotion

Final review found that the first module reported circuit ambient as effective
device temperature even when instance TEMP/DTEMP changed the actual device.
The corrected ABI is exactly `0x00010001`; both regular Rust and managed entry
points refuse the old `0x00010000` module, even with a matching model-source pin.
No device equation or ABI layout changed.

The profile now reads the native instance temperature. Explicit TEMP wins;
otherwise the device uses ambient plus DTEMP. Model TNOM remains separate.
The metadata regression uses ambient 27 C, TNOM 10 C, TEMP 80 C and DTEMP 7 C,
including NPN/PNP and absent/combined overrides. Four old-module cases fail and
the corrected cases pass. Frontend global temperatures beyond its established
admission profile remain unsupported; this does not widen that profile.

The new module repeats 8,706 native assertions, 955 derivative comparisons,
three deliberate fault discriminators and all 128 independent current checks.
Its owner has eight passing contracts, including old-module refusal. The managed
correction has 31 focused passing checks. Old binaries and their reports are
retained as historical epochs, not overwritten with corrected-source claims.

The fresh J ABI1.1 build passes the full Rust package: 1,049 tests, zero failures,
55 explicit ignores. The selected native run executes ten core contracts
(including actual Intel) and eight owner contracts separately. Parent managed
checks pass 71 preparation/legacy cases and all 156 Client cases. The Intel
routine gate has 16 passing contracts and its hardware probe has six passing
cases. `evidence/gp-parent-promotion-20261203.json` binds the actual optimized
engine, 81 source/build inputs, commands, hashes and scope.

## Verification and limits

The initial private frozen source passes 1,049 Rust tests (53 explicit ignores), 1,930
Frontend tests (68 skips), and 156 Client tests. Fifteen selected core/owner
contracts exercise actual native paths separately. Actual Intel gates include
16 routine contracts, six probe cases, and all 41 original points. Full Rust
counts exclude a nested child summary rather than counting it twice.

Three selected Cargo mutants were caught. The selected Stryker run records eight
killed and two survivors among ten tested, with 29 compile-invalid and 348
filtered candidates separate. One survivor is subsequently caught by an exact
boundary replay; the other is a documented redundant-guard equivalence candidate,
not formally proved equivalent and not relabelled as killed.

Scoped Rust line coverage is 102/120 in `src/gp.rs` and 328/409 in the corrected native
owner. Stable Rust branch coverage is unavailable. Canonical owned C coverage
is 137/160 lines and 229/360 branches under a separate Clang-instrumented build,
not coverage of the MSVC binary or all vendor sources. Managed file scopes and
unmeasured existing code are recorded separately. Full schema checks cover 41
requests, 41 results, and five invalid payloads. Real StrictDoc parsing and
Sphinx warnings-as-errors pass; requirements remain Draft.

No broad fuzz campaign, Linux execution, UI/MCP test, general model-domain proof,
full GP behavior or production qualification is claimed. Single process timings
include different startup, reference and reporting work; they establish no fair
cross-simulator speed ranking. All raw artifacts remain on E:.

Detailed bounded evidence: `evidence/gp-dc-runtime-20261203.json` and
`evidence/gp-managed-dc-20261203.json`; the corrective epochs are
`evidence/gp-effective-temperature-20261203.json` and
`evidence/gp-temperature-metadata-20261203.json`. Parent promotion/build, exact commands,
source hashes and clean-checkpoint cohort retention are separate evidence.

## Clean committed cohort retention

Checkpoint `fbbd84facdaf853a715f144cbe5280a6e4f5bc40` retains all 24 prior
agreements across the unchanged fifty: 33 execute, nine retain numerical
differences, thirteen refuse preparation, and four fail execution. Ordinary
comparison remains 23/50. This checkpoint adds zero frozen-cohort agreements.

The first segment reached its 1,800-second admission budget with three decks
unfinished. A second segment ran only those three to completion. This is a
source-pinned two-segment retention check, not one uninterrupted successful run.
Combined worker time was 2,039.945 seconds; all 50 identities were retained.
The parent independently performed 1,431 recorded hash checks with zero changes
(including repeated records; not 1,431 distinct files).

Fresh supplementary GP runs reproduce 41 completed points and 41 failed values
among 294 physical checks on each of LU, Faer and actual Intel, with zero mapping
gaps. These are zero new default agreements. The single Intel batch took
158.915 seconds versus 23.930 for Faer, including reference/reporting work;
there is no demonstrated GPU speed benefit. The longer retention campaign is
not an isolated throughput benchmark. A separate alternating startup diagnostic
on one unchanged BSIM1 point found identical sample bytes and medians of
451.617 ms (prior binary) and 444.856 ms (current), six measurements each under
concurrent retention load. This does not establish a speed change or a fair
ngspice/RSpice ranking.

The new GP boundary runner builds its negative fixtures, checks exact known
test counts, binds build inputs and selected module identities, and redirects
optional OpenCL caches to E:. Parent verification executes all eight owner and
ten named core contracts, including the actual Intel contract. Pester's earlier
14-test run and later focused five- and two-test source epochs remain separate;
they are not reported as a combined current 21-test pass. Coverage scope and
limits remain explicit in the tool evidence.

See `evidence/blocked-fifty-20261203-gp-retention.json`,
`evidence/gp-boundary-runner-20261203.json`, and the updated burndown
`docs/assessments/blocked-fifty-20261203-gp.svg`. The complete captured CPL
follow-up still stops at 8.25 ns and remains private; it earns no deck credit.
