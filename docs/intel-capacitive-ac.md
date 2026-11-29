# Intel purely capacitive AC correction

The previously rejected capacitor and MOS accumulation AC requests now agree
with LU, Faer and ngspice on the Intel UHD Graphics 630. The correction is in
the optional native linear provider; Rust assembly, device equations, integration,
reference tolerances and the ABI are unchanged.

## Diagnosis and bounded implementation

The old DLL fails the new positive regression at its original backward-error
gate. A linear-capacitor replacement reproduces the failure without a transistor.
For this source-constrained MNA system, the block matrix has the explicit inverse
`[0 I; I -Y]`; a singular physical circuit is not required to reproduce the fault.

A controlled module experiment changes only the existing ViennaCL overload:
the pipelined formulation solves the reactive case but fails the real MOS DC
bias. Replacing every solve by that formulation is therefore rejected. This
localizes complementary numerical failures; it does not prove a specific upstream
library or driver source-line defect.

The adapter retains its existing preconditioned Householder formulation. Only
a rejected numerical candidate permits one pipelined GPU attempt, restarted
from the original scaled RHS. Each formulation has one initial solve and at
most three GPU residual corrections: at most eight library solve calls, with
the existing per-call GMRES tag. This increases the possible work bound; it is
not a speed optimization. Original matrix coefficients, native 1e-12 acceptance
and independent Rust 1e-10 componentwise gates remain intact. Invalid inputs,
allocation errors and OpenCL API failures do not enter this recovery path.
Both formulations use the pinned GPU library, not a CPU linear solver.

## Executed verification

The same copied test executable fails with the old DLL and passes with the
corrected DLL. An initial test-authoring ComplexValue/Complex64 compile mistake
is retained and excluded; the causal red result is a compiled numerical failure.
The rejected whole-provider pipelined experiment is also retained, not a pass.

The new test executes both authored circuits with real, imaginary and mixed
complex excitation on LU, Faer and Intel. It checks independent j*omega*C source
currents, every returned voltage/source-current value and the separate cutoff
channel-conduction observable. Sixteen Proptest profiles vary reactive admittance
and complex drive, seed 2026112914. Existing malformed/singular/provider-result
guards remain in the passing routine suite.

Fresh full verification: 63 library and 790 aggregate passes, seven aggregate
ignores, plus the new standalone test. The routine Intel gate now includes that
test and passes 16 tests. These executions overlap; they are not unique test
definition totals. The separate six-case FP64/shape/corruption/NaN probe passes,
driver 31.0.101.2141. Pester first detects the omitted new dispatch, then passes
all four orchestration contracts after the launcher change.

Fresh ngspice comparisons cover all three frequencies of both AC fixtures and
all 20 native transient times: 208 physical signal-coordinate checks per backend,
with no omissions, extrapolation or missing-data substitution. Eight terminal
signals are mapped; derived MOS channel conduction is checked separately against
analytical cutoff zero. The transient uses explicitly derived initial history.
No original corpus-deck gain or general MOS charge/energy qualification follows.

RSpice is attempted on the unchanged authored MOS AC/transient decks, but its
reference comparator finds no frequency/time table. Both results are unavailable
third-reference evidence, not agreements or evidence of a simulation defect.

## Coverage and cost limits

Rust adapter coverage through this named integration test is 72/87 lines,
82.76%; Rust branches and main/vendor/native C++ are outside that scope. Pester
executes 67/73 launcher commands, 91.78%; this is command coverage, not branch
coverage. Native C++ line/branch coverage remains unmeasured in this MSVC setup;
inspection of the installed deprecated coverage entry point supplies no metric.
No new native mutation framework, Stryker or long-fuzz campaign is claimed.
The paired old/new module test is regression evidence, not a mutation score.

Three sequential child-process medians for the three-frequency authored MOS AC:

| Path | Median milliseconds |
|---|---:|
| LU, typed request | 18.88 |
| Faer, typed request | 20.04 |
| Intel, typed request | 1542.18 |
| ngspice, original SPICE/RAW | 76.31 |

The Rust CLI is a dev build; the native DLL uses MSVC /O2 and /fp:precise.
Driver caches are warm and each child creates its own context. SPICE parsing
versus typed input is different work. This is not a release ranking, and Intel
provides no speed advantage for these tiny circuits. RSpice is not timed as a
successful numerical reference. SIMD generation and other GPU/platform support
are not established by compiler flags or these finite tests.

## Reproduction and continuation

Build the provider from the current native source with Build-IntelProvider.ps1
and the unchanged ViennaCL pin77e9049d5622d46b6801a725917a931eda096f76. Select the
new DLL through SPICE_INTEL_HOST before process startup; a running host must be
restarted. Rebuilding only Rust does not replace an old external DLL. No global
provider selection or running module is overwritten by this qualification.

Raw root: E:/Artifacts/Spice-intel-capacitive-ac-20261129T215639Z. Native build
manifest, exact source/module/test/CLI hashes, paired controls, rejected experiment,
full/routine/coverage logs, original requests and fresh native trajectories are
retained there and summarized in ../evidence/intel-capacitive-ac.json.
The new StrictDoc contract is INTEL-GMRES-RECOVERY-001; its status remains Draft.

The frozen mutation outcomes and disposition index are unchanged: 3660 caught,
684 missed, 12 timeout, 55 Unviable; 226 raw-missed identities remain outside the
index. This is one bounded native-provider correction, not additional original
mutation catches. Earlier implementation/corpus counts remain separate. Windows
only; no production, Linux, UI/MCP or universal GPU-convergence claim.
