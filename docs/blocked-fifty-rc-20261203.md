# Frozen fifty: separate RC output observations

Clean code checkpoint `afbf12db67a455a9ba95937df6ccb795cd506392` completes
the unchanged fifty-input Faer campaign in 625.474271 seconds. All previous
23 agreements are retained and BUG986 adds one agreement using the explicit
`algebraic-output-v1` policy. No inventory row or original input was replaced.

| Complete original-deck result | Count |
| --- | ---: |
| Agrees with the explicit output-query policy | 24 |
| Executes every requested analysis | 33 |
| Numerical differences | 9 |
| Requested preparation refused | 13 |
| Execution failure | 4 |
| Unattempted | 0 |

Ordinary comparison remains **23/50**. Its BUG986 result still contains
58 failures caused by interpolating a curved source and its currents. The new
public feature evaluates known sources and reconstructs their algebraic network
at query times, interpolating only accepted storage voltages. All 67 accepted
states and controller/physical-audit records remain unchanged. The 59 separate
query rows pass all 295 mapped checks on LU, Faer and actual Intel. Queries do
not become integration steps or reference-driven control. Capacitor dQ/dt and
continuous energy remain explicitly NotChecked.

The parent rebuilt an optimized `intel-opencl` engine in the actual J checkout;
its hash is `2d1075eff3455ec0f97e6800131c0eba840194b255890eacf10b527058390d88`.
All 79 recorded runtime/build inputs still match after the code commit.
Independent verification rechecks 482 source/module, 52 original/include,
72 native and 27 launch hashes: **633 matches, zero changes**. Query payloads
have separately labelled post-run checksum snapshots. Main was not merged or
pushed, and CI was not dispatched.

The private exact-source suite reports 1,044 Rust passes and 42 explicit ignores,
137 client passes, 671 syntax passes with one platform skip, and 77 focused
managed passes. Parent checks add 27 client, 77 frontend, 16 core and 16 Intel
routine passes, plus six low-level GPU cases on Intel UHD Graphics 630.
Four selected Rust mutants were caught; two eligible managed mutants were
killed. The 776 compile-invalid and 3,864 filtered managed candidates are not
kills. See the separate line/branch scopes and retained setup failures in the
linked evidence; no merged global coverage or broad fuzz campaign is claimed.
Normal library Clippy exits0 with22 warnings; warning-cleanliness is not claimed.
Real StrictDoc parses 201 documents, 838 IDs and 494 parent links. Sphinx 9.1
builds with warnings as errors and 715 XML entries. Requirements remain Draft.

One warmup and one measured ordinary child gave ours 30.5961 ms, ngspice
227.0563 ms and cached DEV RSpice 85.0581 ms. These have different preparation,
build, controller and output scopes, so they establish no fair speed ratio.
The qualified paired query rerun has separately recorded cost. Intel has no
demonstrated benefit for this tiny circuit. Full-fifty wall time is not a
cross-simulator benchmark.

Next, qualify the pinned model-only GP kernel for three supplementary DC
originals with NK/leakage/high-injection and constant base resistance. They
remain outside this frozen inventory. Private kernel proofs are not shipped
model support or new original gains. Variable base resistance has a measured
missing-Jacobian-term witness and stays proof-gated. TXL's private history-clock
counterexample likewise remains unresolved; neither reference refinement nor
dropped current comparisons earns a pass.

[Full cohort evidence](../evidence/blocked-fifty-20261203-rc-observations.json),
[component evidence](../evidence/bug986-timeint-observations-20261203.json),
[client coverage](../evidence/bug986-client-coverage-20261203.json),
[parent promotion](../evidence/bug986-parent-promotion-20261203.json),
[labelled chart](assessments/blocked-fifty-20261203-output.svg).

Raw artifacts remain in
`E:/Artifacts/Spice-bug986-promotion-20261203T045236Z`; component proofs remain
in `E:/Artifacts/Spice-bug986-20261203T030745Z`. This closes neither full SPICE,
general Xyce, Linux-model, arbitrary GPU-deck nor production qualification.
