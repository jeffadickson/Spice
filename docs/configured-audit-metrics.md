# Configured transient audit metrics

The selected linear trapezoidal audit equations are unchanged. New independent
contracts check returned physical discrepancies and tolerance values, including
negative controls, rather than accepting check status as the only oracle.

A 2 H inductor sees 0.75 V for 0.25 s while its current changes from 0.5 A to
0.59375 A. These dyadic values satisfy L delta-I / delta-t exactly and avoid a
unit magnitude sum: multiplying or dividing by a unit sum would be indistinguishable.
The reported inductor bound must be 0.5 V for the explicitly supplied test options.

A separate deliberately inconsistent voltage-source current adds 0.125 A. Source
work is -81/1024 J, magnetic storage change is +105/1024 J, and signed net work is
+24/1024 J. The sum of absolute work terms is 186/1024 J. An energy accumulator
sign inversion can leave every balanced positive control at zero and preserve
absolute-value failure status, so the negative control asserts the signed metric.
The reported relative bound is 314/4096 J for the supplied dyadic options.
These explicit audit-test options do not alter production or corpus tolerances.
The corrupted state also fails under default audit options.

A maintained Proptest runner checks 64 dyadic source-current perturbations with
fixed seed 2026112905; coverage's environment seed is separately recorded by the
coverage tool. These finite fixtures are physical-audit contracts, not a global
conservation proof, a nonlinear model qualification or a numerical solver benchmark.

Exact native mutation identities/diffs are retained under the run's E: directory.
Six selected original survivors concern four inductor tolerance operators and two
energy discrepancy/scale accumulators. Two automatic supplementary netlist field
mutations are historical catches and never count as new original survivor gains.
The complete selected effective/configured_step source prefix matches the frozen
source after newline normalization; an unrelated nonlinear error-propagation
change remains below that prefix, so the complete file hashes intentionally differ.

Requirements: AUDIT-CONFIGURED-METRICS-001/002 (Draft).
Tests: tests/configured_audit_metrics.rs, included by tests/mutation_suite.rs.
No product physics change or new original-deck agreement is claimed.

## Verification and outcomes

Final baseline: 59 library and 759 integration tests passed, with seven explicit
integration ignores. Three focused integration tests passed, including 64 seeded
Proptest cases. The repeated final baseline binds both actual executable hashes;
counts overlap and are not added. Its first executable set had already been
removed by the required coverage cache invalidation before hash capture.

The first native replay reported eight caught: five selected originals failed
new metric assertions, two supplementary netlist fields were already caught,
and the scale accumulator candidate stopped on an unrelated adaptive logging
capture test (zero captured rejection events). That native label alone supplies
no causal evidence about the audit mutation. A separate exact, file-filtered
replay of the scale candidate against the three-test standalone target passed its
baseline and caught the mutation in the energy-bound assertion. All six selected
original survivors therefore have targeted current-source causal catches. The
logging capture failure remains an open follow-up; no cause or fix is claimed.

Coverage exercised 85/170 audit_configured.rs lines. Rust branch coverage, main,
vendor code and other model/method paths were not measured by this focused run.
Real StrictDoc 0.30.4 parsed 144 documents with 693 unique requirement IDs.
The trusted Intel routine suite passed 15 tests and its separate FP64 probe
passed on UHD Graphics 630, driver 31.0.101.2141. These are bounded GPU checks.

The immutable frozen cohort remains 3660 caught, 684 missed, 12 timeout and
55 native Unviable. The processed-name index now leaves 299 raw missed identities
outside reviewed dispositions. This is not a complete current-source rerun, new
original-deck agreement, Linux qualification or a performance result. No separate
long fuzz campaign ran. Requirements remain Draft outside this evidenced scope.

Raw commands and independent source snapshots: E:/Artifacts/Spice-configured-audit-metrics-20261129T092624Z.
Reproduction uses `cargo test --locked --features mutation-suite --lib --test mutation_suite`;
the raw Verify.ps1 retains exact mutation IDs, clean steps, deadlines, features,
coverage and Intel commands. The isolated scale replay uses the same exact source
with `--file src/audit_configured.rs` and the configured_audit_metrics test target.
Mutable replay and immutable qualification snapshots/caches remain separate.
