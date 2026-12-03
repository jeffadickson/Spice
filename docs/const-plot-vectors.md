# Reporting vectors before an ordered analysis

The ordered named-plot profile accepts bounded `compose NAME values ...` and
derived `let` vectors before its first analysis. It reuses the generated grammar,
existing evaluator and copied const-plot storage. No solver or parser changed.
These vectors remain available after spectrum/integrated plot publication and
explicit plot selection; they cannot supply physical analysis arguments.
Other scalar-only control profiles retain their prior admission policy.

The unchanged `regression/misc/test-noise-2.cir` now executes its noise operation,
both plots and original error checks on LU, Faer and actual Intel: **72 mapped
checks, zero failures**. Its two original relative-error checks return about
3.95852e-5 against the authored1e-4 bound. This is a supplementary original,
**outside the frozen50**; that cohort's latest complete count remains23 agreeing
and32 executing, with27 still lacking agreement.

Eight focused tests and32 seeded FsCheck cases cover const-vector lifetime,
copied inputs, unchanged physical requests and malformed/budget refusals. The
broader control/noise suite passes320tests with10explicit native-fixture skips.
Three selected Stryker pattern mutants are killed by the positive preparation
and copied-history properties;768compile-invalid and3827ignored global labels
are separate. The initial unary-only span had no executable selected mutants.

Scoped whole-file coverage: ordered preparation98/107lines and167/212branches;
suffix admission27/29lines and63/77branches. This is not whole-product coverage.
Real StrictDoc198documents827IDs482parents and pinned Sphinx9.1 pass. Independent
agent source review found no material issue; it did not independently run tests.

Single coordinator wall times are1.510s/1.411s/24.806s for LU/Faer/Intel, including
reference/preparation work. Intel supplies no demonstrated speed benefit here.
RSpice's cached runner reports only SMOKE (43ms helper/194.532ms process), not
numerical noise conformance. Different scopes, builds and contention prevent a
speed ranking. The accidentally inherited Sphinx9.2 environment refusal is
retained separately from the successful existing pinned9.1 environment.

[Source hashes, exact scopes, commands/artifacts and limits](../evidence/const-plot-vectors-20261202.json)
retain the evidence. Raw files remain on E:. Requirement
REQ-CTRL-CONST-VECTORS-001 remains Draft; no general control-language, correlated
device-noise, Linux or full-SPICE qualification is claimed.

The clean67b65b9 replay also passes all72comparisons across the three backends;
[post-commit source/artifact verification](../evidence/const-plot-clean-replay-20261203.json)
is separate from the accurately labeled precommit source-bound qualification.
