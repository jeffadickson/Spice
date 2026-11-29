# Configured audit source-budget boundary

The public independent audit admits at most 128 source overrides, inclusively.
Two original raw survivors replace the upper-bound comparison with equality or
an inclusive rejection. Both incorrectly reject the valid 128-source boundary;
the equality variant also admits oversized collections.

The new fixture keeps one voltage source, two MNA unknowns and a known 0.75 V
state. Additional parallel current sources are explicitly zero, with unique IDs.
Override cardinality changes without adding nodes or changing conditioning, so a
node limit or singular solve cannot mask the source-count predicate. Zero values
are authored physical inputs, not substitutes for missing engineering data.

Direct audit positives cover 0, 1, 127 and 128 overrides. Negative controls cover
129, 130 and 256; truncating only the excess override descriptors leaves the same
circuit usable. A maintained Proptest runner checks 64 accepted/rejected count
pairs with fixed seed 2026112906. Both DenseLu and FaerSparseLu actually execute
the 128-source constant transient and retain its analytical voltage/current state.
The direct negative audit calls deliberately avoid runtime BoundSources admission,
which otherwise could hide an independently broken public audit boundary.

These are finite constant-source trapezoidal fixtures and cardinality contracts.
They do not qualify arbitrary waveform combinations, large matrices, nonlinear
models, other methods, original corpus decks or GPU execution of this fixture.
No production equation, admission limit or numerical tolerance was changed.

Requirements: AUDIT-CONFIGURED-SOURCE-BUDGET-001 (Draft).
Tests: tests/configured_source_budget.rs, also included by mutation_suite.rs.
Mutable replay and immutable qualification snapshots remain separate on E:.

## Verification

The final baseline passed 59 library and 762 integration tests, with seven
explicit integration ignores. The focused target passed all three tests,
including the 64 seeded count pairs. The exact file-filtered native replay
caught both original guard mutations, with no supplementary, missed, timed-out
or unviable candidates. Both failed the intended admission/reuse assertions;
no unrelated library logging test ran inside the mutation scope.

The configured audit source prefix and both complete native diffs match the
frozen originals. Actual baseline executable hashes were captured immediately
before required cache invalidation. The focused LLVM scope measured 89/170 lines
in audit_configured.rs; branch/main/vendor and other test scopes remain unmeasured.
This scope is not comparable to the previous metric-only coverage as a cumulative
coverage increase. StrictDoc 0.30.4 parsed 145 documents with 694 unique IDs.

The Intel routine suite passed 15 tests, and the separate FP64 probe passed on
UHD Graphics 630, driver 31.0.101.2141. Those checks do not qualify this complete
128-source fixture on GPU. All 52 current/archived Rust source texts matched
following CRLF normalization; five raw file hashes differed only by line endings.
Both independently executed source scopes and their raw hashes are retained.
No raw byte-identity claim is made for those five files.

The reviewed-name index leaves 297 raw missed identities outside dispositions,
including 42 in configured audits. The frozen ledger remains 3660 caught,
684 missed, 12 timeout and 55 native Unviable. This is a targeted current-source
replay, with no original-deck gains or full-cohort rerun. The prior unrelated
logging-capture failure remains open; the present parallel baseline passed.
No separate long fuzz, performance or Linux campaign ran.

Bounded evidence: evidence/configured-source-budget.json. Raw commands, source
snapshots, native logs/diffs, executable hashes and profiles remain at
E:/Artifacts/Spice-configured-source-budget-20261129T102458Z. Verify.ps1 retains
exact clean, baseline, selection, replay, LLVM coverage and Intel commands.
Native replay uses cargo-mutants 27.1.0, --file src/audit_configured.rs and the
standalone configured_source_budget target; broad mutation_suite is used only
for the separate unmutated regression baseline. CPU fixtures use default physics.
