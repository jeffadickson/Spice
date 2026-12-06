# Four original execution failures: checkpoint and limits

All four formerly failing originals execute every requested analysis in the
bounded Windows x64 Faer replay: both MOS-driven LTRA line decks, the VBIC
differential amplifier (OP, transient and AC), and the hierarchical BJT adder.
The 30-second operation deadline, original inputs, complete root-observable maps
and numerical comparison bounds remain unchanged. **Zero additional originals
fully agree with stock-default ngspice.** Execution and agreement are separate.

[Bounded evidence and raw-file checksums](../evidence/four-execution-20261205.json)
record the exact frozen development epoch. The four implementation commits are
`d1b04bf`, `6ab79df`, `1127acf` and `2ce640a`. A later committed retention run must
be reported separately; the historical fifty-deck total is not a new result.

## Shared causes addressed

* Implicit transient Newton could accept a small current residual without any
  voltage-correction estimate. A prescribed high-impedance RC root exposed 0 V
  instead of 0.1 V. BE and trapezoidal now require the dimensional update test
  unless the computed initial physical residual is exactly zero. PN charge
  circuits receive bounded error control under their named recovery profile.
* Repeated real Faer solves now reuse only immutable, exact-pattern symbolic
  analysis and borrow validated CSC arrays. Numeric factors remain fresh.
  Exact-zero stamps avoid sparse-tree insertions; no small nonzero coefficient
  is pruned and duplicate nonzero addition order is preserved.
* Independent audit reduction used repeated linear identifier searches and
  current reconstruction repeatedly rebuilt branch topology. Request-local
  indexes preserve declaration order, failure precedence, unavailable evidence,
  normalized worst-case severity and first-witness ties.
* LTRA solver and audit contexts are independently owned. Accepted native-layout
  records are retained exactly. A successful loaded native trial is promoted
  only after explicit matching-prefix/time acceptance, avoiding a duplicate
  convolution load. Both owners, actual capacities and private replay scratch
  remain charged to the existing model payload bound. This is not a process RAM
  cap. A capacity regression caught four allocated samples against two charged;
  replay now reserves its final size before copying.
* Large result serialization issued very many small pipe writes. A fixed 64 KiB
  buffer preserves exact JSON bytes and reports flush failures. The adder's
  complete response is about 47.7 MB with 2,718 signals. The normal .NET client
  retains its 32 MiB default; qualification explicitly records a 128 MiB stdout
  allowance. Diagnostics retain their independent 32 MiB bound. No signals are
  clipped to fit the transport.

## Equal-map reference findings

The new RSpice export glue calls its pinned public engine, retaining complete
analog snapshots rather than relying on narrow authored `.print` assertions.
It validates finite values before JSON conversion, since generic conversion can
otherwise turn nonfinite floats into null. The comparison adapter rejects null,
malformed and short complex pairs, missing channels, bad grids and extrapolation.
It records raw hashes and reuses the established per-signal SI bounds.

The external core is the cached **debug** build associated with source pin
`29c28a022625fd7cc2c56ead1cce2d3066663074`; the glue records its explicit
27 °C/ngspice-dialect/trapezoidal/1 ps-minimum profile and output instrumentation.
This is not a claim about unmeasured GUI defaults or a release-speed ranking.

All four decks also fail the complete-map stock-ngspice bounds through this
RSpice profile, without missing mapped channels. Our VBIC AC output agrees with
RSpice on all 16 mapped signals; both have the same 388 failed stock-oracle values.
Tightening **only ngspice's operating-point tolerances** makes all three agree
within the original bounds. This is a diagnostic reference profile, not a new
original-default deck agreement.

Finer ngspice transient diagnostics reduce the adder's worst current difference
to approximately 16 nA and leave about 7 µV on the VBIC output. They still fail
some unchanged bounds. Counts on different reference grids are not comparable.
The line-deck differences also remain open. Internal equations alone do not
establish waveform accuracy: the recorded worst-point audits contain 2,048
passed identities, 14 explicitly unavailable checks and zero failed identities.

## Verification scope

The bounded records retain 112 library and two CLI passes, 138 selected core
regressions, 142 frontend passes, 164 client passes, five native owner passes,
two native memo passes, 11 VBIC/Intel and seven LTRA/Intel passes. The C capsule
has 17,412 bitwise/status/allocation checks and 2,657 lifecycle checks. These are
separate scopes and epochs, not one cumulative suite. Actual Intel routine
checks (16) and the six FP64 probe scenarios ran; these four original decks were
qualified on Faer, not claimed GPU-qualified. Linux native execution is unmeasured.

The focused Rust audit campaign caught 14 of 16 candidates. Stronger scale and
partial-evidence witnesses caught both surviving candidates on isolated replay.
Stryker caught all nine testable response-limit candidates after the diagnostic
message assertion was strengthened. Its raw report also contains 337 compile
errors and 435 filtered candidates; nine constructor-overlapping candidates
remain unavailable in that instrumented build. Two ordinary constructor source
faults separately compile and fail the intended endpoint tests. Two native C
faults are caught separately. These outcomes must not be pooled into one score.

Line coverage is scoped: the VBIC run measures `vbic.rs` at 82/89 lines and
`newton.rs` at 732/1,374; the final LTRA run measures `ltra_history.rs` at 490/569.
The selected client suite measures 18,603/20,474 lines and 880/1,480 branches,
including generated wire code. Rust branches, this checkpoint's native C/C++
coverage, CLI binary coverage and new evaluation-glue coverage are unavailable.
Raw reports retain file hashes, exclusions and the separate property seeds.
Real StrictDoc validation includes both root documents and owned native `.sdoc`
files; parsing and identity checks do not close the Draft requirements.

## Reproduction entry points

Reuse existing pinned tools, core libraries and providers. Check each directory
before use and place fresh bulk outputs beneath `CODEX_ARTIFACT_ROOT` or
`E:/Artifacts`. The bounded evidence supplies the exact local input hashes.

* `scripts/Build-RSpiceResultProbe.ps1`: existing pinned source/core/JSON library
  inputs, explicit core profile, fresh artifact executable; `-Test` runs its
  nonfinite-export boundary test.
* `scripts/Compare-RSpiceResultExports.cs --self-test`: malformed numeric/complex
  and interpolation contracts. Normal arguments are completed corpus summary,
  RSpice export root and fresh artifact report. A fourth argument explicitly
  labels diagnostic ngspice overrides.
* `scripts/Measure-OriginalDeckTimings.ps1`: `-RspiceFullExport` retains complete
  RSpice analog snapshots; `-RspiceCoreProfile debug` records the cached profile.
  Prepared-engine, parser/RAW, retained-output and error-control scopes differ.
  Repeated wall timings are not automatically accuracy-matched speed claims.
* `scripts/ValidateRequirements.cs`: actual StrictDoc 0.30.4 plus global owned
  requirement identity/parent validation. Native requirements are now included.

Raw work remains in `E:/Artifacts/Spice-four-execution-20261205T174001Z`.
Canonical main, unknown work, raw historical failures and CI policy are preserved.

## Committed retention and three-way timings — December 5, 2026

The clean `d77393f1adb5e5beed1ce91f52792e31bd7cbe7f` replay is complete.
[Final bounded evidence](../evidence/four-execution-retention-20261205.json)
records exact raw hashes. The four originals execute all six analyses in 65.33 s
coordinator elapsed, with **zero stock-default agreements**. The frozen fifty
finishes in 626.25 s: **37 execute, 24 meet the explicit output policy, 23 meet
ordinary comparisons, 13 execute with differences and 13 refuse preparation**.
There are no execution failures or unattempted inputs. All 24 previous policy
agreements are retained; none are newly agreeing. One analytical-output-policy
agreement still fails ordinary comparison. The updated burndown uses the policy
count, not an assertion of 24 ordinary agreements. Independent parent rehashes
558 four-run inputs and 633 fifty-run inputs with zero mismatches.

One warmup plus three serial measured repetitions completed for each provider:

| Original | Ours, prepared native (ms) | ngspice, original (ms) | RSpice, full export (ms) |
| --- | ---: | ---: | ---: |
| ltra1_1_line | 5,026 | 120 | 198 |
| ltra2_2_line | 14,660 | 107 | 225 |
| VBIC diffamp, three analyses | 19,402 | 129 | 689 |
| fourbitadder | 15,437 | 124 | 1,671 |

These are process-wall medians, not an accuracy-matched speed ranking. Ours is
release and consumes prepared JSON; ngspice includes original parsing and RAW
writing; RSpice uses the cached debug core with original parsing, explicit
27 C/ngspice/trapezoidal settings and complete analog snapshot exports. Error
controls, accepted grids and retained derived signals differ. Nevertheless,
ours remains substantially slower on all four. Raw samples, errors, profile
identities and exports are retained; no numerical bounds were weakened.

The shared correctness/performance fixes are verified, but the next work is
not more syntax acceptance: LTRA waveform/history accuracy and nonlinear charge
error control still need independent trajectory evidence. VBIC AC agrees among
all three only with a more tightly converged ngspice operating point; that is a
diagnostic, not original-default credit. The thirteen preparation refusals still
include CPL/TXL model execution, three digital XSPICE models, requested-program
and physical-directive gaps, a transient step budget and a nonfinite parameter.
Removing an incidental reporting option alone cannot qualify those decks.

The preceding coverage/mutation scopes remain separate; no additional coverage
or mutation score is inferred from this fifty-deck replay. Main and CI policy
remain unchanged. All raw artifacts remain on E:.
