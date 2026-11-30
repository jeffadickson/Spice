# Meyer partition survivor contracts

Fifteen of seventeen selected frozen-original missed mutations now fail direct
physical/admission tests. The other two remain native `MissedMutant` outcomes
and receive scoped numerical-equivalence reviews. No production model equation
changed, and the frozen 4,411-run outcomes remain intact. Review indexing moves
from 458 to 475 entries, leaving 209 of 684 raw missed identities outside the
index. Indexed identities are not a count of killed mutants or fixed bugs.

## Independent law checks

Six tests cover accumulation, depletion, weak inversion, the 25 mV floor,
zero drain bias, triode, saturation, reverse body bias, both channel polarities,
drain/source exchange, common-mode shifts and a finite zero-oxide control.
Nonfinite terminals are isolated, including a finite-input drain/source
difference overflow with finite overdrive. That last witness prevents sibling
guards from hiding the disjunctive-admission mutation.

For strong inversion and normalized drain voltage r, an independently expanded
reference uses the source fraction (2/3)(3-2r)/(4-4r+r²), drain fraction
(2/3)(3-4r+r²)/(4-4r+r²), and zero bulk fraction. The r=1/2 values are 16/27
and 10/27 of total oxide capacitance. A weak-inversion witness instead gives
8/27, 5/27 and 1/4. The sum need not equal Cox: Meyer is a branch displacement
law, not a globally integrable terminal-charge or energy model.

Proptest exercises 64 dyadic profiles with fixed seed 2026112915, independently
varying polarity, orientation, capacitance scale and common mode. The tests and
admitted fields are finite evidence, not a universal floating-point proof.

## Exact replay and equivalence limits

The complete current `mos1.rs` file is byte-identical to the frozen source,
SHA256 `4dc1dc86f02e83a30e173cbd95bb31c52725e6aad16d7f9bb115be473e1ed9d3`.
All seventeen identities retain their original log/diff hashes and current
mutation metadata. Each of the fifteen catches names an intended partition or
admission test; unrelated failures do not earn a disposition.

The source-reversal predicate mutations are multiplication to division and
strict-less to less-or-equal. For nonzero finite representable drain/source
difference, multiplying or dividing by that difference preserves the sign of
polarity ±1. At zero difference the two physical terminals have equal numerical
potential and the gate-source/drain partition is symmetric. Overflowing/nonfinite
active differences still refuse. This reviews numerical returned capacitances
and rejection, excluding bitwise signed-zero identity and exact error text/order.
Those exclusions and finite sweeps do not constitute a universal IEEE proof.
Neither native missed outcome is rewritten as a kill.

Replay uses a separate mutable snapshot and mutants target, with owned-package
cleaning before the invocation and a fresh passing unmutated baseline. Native
outcomes: 15 caught, two missed, zero timeout/unviable. Broad ordinary verification
passes 63 library tests, 796 aggregate tests with seven explicit ignores, and six
standalone tests that repeat in the aggregate. Broad seed: 2026113001; replay
environment: 2026113031. Executables were copied and hashed before coverage.

Scoped LLVM coverage measures `mos1.rs` at 61/141 lines, 43.26%, through the
partition test only. Stable Rust branch coverage, main/vendor code and the C#
oracle helper's line/branch coverage are unmeasured. No new long fuzz or formal
campaign, helper mutation score or full 4,411 rerun is claimed.

## Native and third-reference evidence

The reusable C# experiment generates eight declared AC inputs: NMOS and PMOS,
both drain/source orientations, weak inversion at the voltage floor and a
body-biased triode. Each has four independently clamped terminals and three
frequencies. All 96 independent native capacitance extractions match closed
values. LU and Faer each agree with ngspice across 192 physical complex signal
comparisons and 24 separately analytical conduction checks. No signal is omitted,
interpolated, extrapolated or replaced by zero. The conduction-only signal is
never confused with total drain current. The pinned RSpice runner also passes
all eight authored inputs through its own upstream reference comparator; that
comparator contract remains distinct from ours.

The trusted Intel module agrees on the four weak-inversion inputs (96 physical
comparisons and 12 conduction checks), but refuses all four body-triode AC
requests. The NMOS forward case repeats with the same executable and DLL.
The reported zero-RHS gate row has a spurious real gate-current component around
2.97e-67, making its componentwise relative backward error one. Its tiny absolute
size does not pass the original relative gate. The precise solver/library cause
is unproved; no tolerance was relaxed and no CPU fallback was selected.

This is a newly exposed strong-inversion/gate-row limitation. It is separate
from the corrected pure-capacitor/accumulation AC profile documented in
`intel-capacitive-ac.md`; that correction must not be reopened or described as
undone by this different reproducer. The ordinary sixteen-test Intel gate and
FP64 probe remain separate from qualification of these new cases.

Raw artifacts: `E:/Artifacts/Spice-meyer-partition-20261130T000442Z`.
Bounded evidence: `../evidence/meyer-partition-contracts.json`.
Reproduction uses the recorded exact regex and cargo-mutants arguments,
`scripts/Measure-RustIntegrationCoverage.ps1 -Test meyer_partition_contracts`,
and `dotnet run --file evaluation/CheckMeyerPartition.cs` with explicit native
engine, ngspice, fresh E: output and trusted module paths. Managed builds also
require the existing pinned ANTLR jar and E: grammar/build overrides. Preserve
the two missed outcomes, the GPU failures and all raw attempts. An initial C#
helper build used Array.FindIndex against an immutable collection; its compile
failure is retained and excluded from numerical evidence.

No original-deck gain, transient history, global charge/energy, Linux, UI/MCP,
general model-family or production/GPU closure is established by these profiles.

The separate routine Intel circuit/provider gate completed with exit 0 on the
recorded provider. It does not override the four new strong-inversion failures.
StrictDoc parsed all 157 requirement documents after this addition.


The later bounded adapter correction in [intel-homogeneous-zero.md](intel-homogeneous-zero.md)
qualifies the four strong-inversion failures recorded above. Those historical
failures and mutation outcomes remain unchanged in this checkpoint's evidence.
