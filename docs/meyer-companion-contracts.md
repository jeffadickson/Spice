# MOS1 intrinsic companion contracts

Follow-up: [the native provider correction](intel-capacitive-ac.md) now resolves
the bounded Intel AC failure below. This document retains the original checkpoint
observations; its CPU/Meyer evidence and mutation counts are unchanged.

Thirteen exact previously missed Newton mutations are now caught by independent
Meyer displacement tests. Production newton.rs is unchanged. Every replay builds
successfully and fails an intended accumulation, depletion, stationary-conductance
or generated charge-law assertion; the fresh unmutated six-test baseline passes.
There are no new misses, timeouts, unviable or supplementary candidates.

The selected linearization function is identical to the frozen function. Whole
files differ through later behavioral startup support; full-file equality is not
claimed. Original/current locations, operators, changed lines and native log/diff
hashes are retained in ../evidence/meyer-companion-contracts.json. Private replay
and ordinary targets stayed separate; the owned mutants profile was cleaned before
the invocation. Replay source was restored and matches the qualification source.
Of209existing tracked Rust inputs,182match qualification bytes directly and27
match after explicit CRLF/LF normalization; both hashes are retained. The new
focused test also matches its executed snapshot. No universal byte-equality
claim is inferred from Git archive extraction.

## Physical scope and tests

Deep accumulation supplies an independent Cox*dVgb/h reference and the complete
constant-capacitance gate/bulk Jacobian. Tests cover mirrored channel polarity,
common-mode/body movement, zero oxide, absent history, stationary history retaining
conductance, malformed history/steps and immutable accepted state. One off-channel
depletion path integrates a linear Cgb law independently. Its general variable-C
quasi-Newton matrix is deliberately not asserted to be an exact charge derivative.

Six focused tests pass. The broader run passes63library and790aggregate tests,
with seven explicit aggregate ignores. Focused and aggregate executions repeat
the same six definitions. Proptest exercises64profiles with fixed seed2026112913;
mutation environment seed2026112928. Scoped newton.rs line coverage is486/1142,
42.56%, under environment88320261103. Rust branches, main, vendor and other profiles
remain unmeasured; this scope is not cumulative with older coverage numbers.
Baseline executables were copied/hashed before coverage changed build artifacts.

## Native and Intel checks

Two authored deep-accumulation fixtures compare eight mapped terminal signals
against ngspice with unchanged1uV/1nA+1e-4relative bounds. LU and Faer each agree
on all three AC frequencies (24complex checks) and20native transient coordinates
(160scalar checks from five retained samples). There is no extrapolation or native
coordinate exclusion. The ninth engine observable is **channel conduction**, not
total drain current; it is separately checked against analytical cutoff zero at
every retained sample. Missing native data is never replaced by zero.

The transient explicitly supplies physically derived initial MNA branch currents
for its constant-slope ramp. These are authored, declared initial-history fixtures,
not default-startup or additional original-deck qualification. Meyer branch
displacement does not establish a globally integrable terminal charge/energy law.

The same authored transient agrees on actual Intel hardware. The authored AC
fixture **fails twice** on Intel with numerical_failure from the original
backward-error gate, despite CPU/native agreement. The rejected GPU solution has
very large erroneous values. No fallback, tolerance change or passing GPU AC
coverage is claimed. Preserve ac-intel-process.json and ac-intel-repeat-process.json;
investigate this reproducible complex-solve failure next under issue63.
A linear-capacitor replacement removes the MOS entirely:48CPU complex-value
checks retain the original solution, while Intel still fails. This isolates the
symptom beyond semiconductor physics; the GPU root cause is not yet confirmed.

The separate15Intel routine tests and six-case FP64/shape/corruption/NaN probe pass
on UHD Graphics630, driver31.0.101.2141, seed18117. They do not override the actual
AC circuit failure. No performance, Linux, formal or general semiconductor claim
is made. No new dedicated long-fuzz/Stryker run occurred. Mutation memory peak,
observations and per-mutant executable hashes are unavailable; no RAM caps or
interventions occurred.

## Evidence and accounting

Raw: E:/Artifacts/Spice-meyer-companion-20261129T200143Z. Source snapshots, exact
selection/mapping, native candidate logs, focused/full logs, coverage, engine/test
copies, requests and native trajectories remain there. Reproduction fixtures are
under compat/ngspice/meyer-accumulation-*. Run native control blocks from a fresh
E: working directory so their relative RAW outputs remain on E:.

Two early test-authoring attempts (private matrix accessor and an eight-versus-nine
observable assumption) and a PowerShell comparison parser failure are retained and
excluded. They are not product failures or passing evidence. Read-only review
found no production MOS1 defect within this bounded scope; Intel AC remains open.

Frozen source/pin/config/inventory/framework helper and all293configured input
hashes were revalidated. Frozen outcomes remain3660caught/684missed/12timeout/
55Unviable/0pending. Thirteen additional indexed dispositions reduce raw-missed
index gaps239→226 (458indexed). This is not a current full4411mutation score or a
count of repaired physics bugs. No new original corpus deck is counted.

![Separate frozen outcomes and review index](assessments/current-survivor-dispositions.svg)
