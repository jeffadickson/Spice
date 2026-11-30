# Transient raw-residual cap: implementation checkpoint

The typed frontend now admits a whole root `.options nonlin-tran rhstol=<positive value>` or `nonlin-transient` declaration. The value is evaluated in the root parameter environment and reaches the Rust configured-transient runner. It adds a strict, unweighted infinity-norm limit on the complete physical MNA residual; existing scaled voltage/current floors and update/storage audits still apply. Raw MNA rows have mixed dimensions. This scalar is neither an amperes-only tolerance nor full Xyce convergence-policy compatibility.

The optional field defaults to absent. Initial operating-point policy, public Newton wrapper behavior and backend tolerances remain unchanged. Linear and nonlinear BE/TRAP, adaptive halves, explicit grids and source-corner restarts check candidates before committing history or notifying observers. Failed capped trials can use the existing bounded adaptive retry policy. Integration results disclose the effective bound. Existing JSON requests remain compatible; complete public Rust `TransientConfig` struct literals need the new optional field or a default update.

The generated parser supplies assignment nodes. The adapter refuses duplicates, nonpositive/nonfinite/unresolved values, unknown companions, non-root/control placement and decks without transient analysis. This does not enable other NONLIN-TRAN settings.

Review found that numerical controls were being masked as reporting observations in the independent oracle projection. That was corrected: the authored RHSTOL card stays in the projected text, and the policy disclosure stays in plan observations. A failing projection test preceded the fix. An oracle which cannot execute such a card is an unavailable comparison, not permission to remove it and count an original agreement.

## Actual deck progress

The unchanged fifty-deck cohort remains **1 agreeing original, 49 preparation refusals**, on both LU and Faer. This checkpoint adds **zero** agreeing originals. The full 202-deck replay retains **52 agreements, 44 executed but not qualified, two execution failures and 104 preparation refusals**. These are individual requested-analysis comparisons, not complete control-program parity.

Removing this frontmost option blocker exposes real model/controller work: BUG_306's BJT includes high-current and additional Gummel–Poon parameters; BUG_440 needs an unsupported MOS profile; BUG_397 also requests TIMEINT ERROPTION=1. Unsupported physics and controllers remain refused. Earlier figures of 43 RHSTOL-containing files and 33 first barriers were inventories, not new executable-deck counts.

`examples/transient-raw-residual.cir` is an authored tiny-current vertical slice, not an original corpus gain. Its generated request and runtime response both contain 1e-14. It executes and compares all 59 native voltage coordinates; maximum voltage difference is 8.60e-15 V. The generic corpus bound (1e-6 V absolute plus 1e-4 relative) is much too loose to qualify the new threshold itself. Separate tight analytical Rust witnesses verify that threshold and detect acceptance at the existing current floor. Initial RC authored attempts are retained as failed/disagreeing diagnostics; changing their controls did not earn a deck.

## Verification and limitations

* Rust broad run: 60 library tests plus 799 mutation-suite tests passed; seven ignored. The later added restart witness raises the focused raw-cap suite from five to six passing tests; the broad suite was not recounted after this test-only addition.
* Isolated managed run after the projection fix: 1,269 passed, 45 skipped. FsCheck uses replay 3841,2026113003; the adaptive Rust property uses eight cases with seed 2026113004.
* Four targeted new-helper cargo-mutants candidates were caught: strict comparison changed to equality, greater-than or inclusive comparison, and deletion of the linear rejection negation. These are not four frozen-original mutant identities.
* Targeted Stryker adapter scope: seven killed, six uncovered, three compile-invalid, two ignored; no survivors/timeouts in that scope. The six uncovered candidates are the defensive control-range predicate. Three invalid candidates break definite assignment of the pattern-bound scalar. The larger report also contains out-of-scope ignored/compile-invalid candidates; those are not tested kills.
* Managed adapter coverage: 22/22 lines; principal adapter class branch coverage 91.66%. Rust coverage from the six focused tests covers configured.rs 290/420 lines (69.05%) and newton.rs 444/1,170 (37.95%); Rust branch coverage is unavailable. Whole-file coverage includes many unrelated paths and is not changed-line coverage or proof.
* Sixteen routine Intel circuit/provider/lifecycle tests and the separate FP64 kernel probe pass using the unchanged trusted 58891553 provider on Windows. This is not RHSTOL-on-GPU qualification, arbitrary deck support or a speedup claim. Native-provider coverage, Linux, browser and MCP execution of this new setting remain unmeasured.
* The first managed coverage collector could not restore a DLL held by the corpus host. Its coverage was discarded; a separate isolated build/collector produced the stated metrics. Runtime qualification and mutation/coverage outputs remain separate. All raw artifacts are on E:.

Requirements: NUM-TRANSIENT-RHSTOL-001 and FRONTEND-NONLIN-TRAN-RHSTOL-001. Bounded evidence: `../evidence/transient-raw-residual.json`. Source decision and pinned primary references remain in `nonlin-tran-rhstol-plan.md`. Raw reproduction/logs/source and binary hashes: `E:/Artifacts/Spice-rhstol-implementation-20261130T050557Z`. Full general SPICE, Xyce stopping semantics and production/GPU qualification remain open.
