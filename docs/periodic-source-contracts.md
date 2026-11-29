# Periodic source timing survivor qualification

Fifteen mapped original missed mutations are now caught by four focused public
API tests. A sixteenth retains native MissedMutant status and is reviewed as a
scoped equivalent under the admitted configured-time caller contract. There are
no timeouts, unviable candidates or supplementary mutations. Production
waveform.rs is unchanged; this checkpoint strengthens verification rather than
claiming a new source implementation or original-deck gain.

The selected next_periodic_breakpoint function body is identical in the frozen
and current sources. The whole files differ through independent-time support.
Original/current mappings retain the 23-line offset, exact columns and operator
replacements, matching changed diff lines and hashes of all sixteen native logs
and diffs. Filtering uses the exact mapped names and source file. The owned
mutants profile was cleaned before the single standalone replay. All catches
compiled successfully and failed a focused contract, not unrelated logging tests.

## Physical contracts

An independent enumeration of dyadic PULSE corners and endpoint levels checks
the real typed fixed-step Backward-Euler API with nominal steps longer than the period, on LU
and Faer. A zero-edge/full-period profile checks closed-stop inclusion and strict
progress without duplicated committed rows. A 64-case Proptest profile (fixed
seed 2026112911, Faer) varies dyadic periods, delays and phase durations. Each
retained state must satisfy the independent two-ohm load relation. The broader
Rust environment seed is 2026112927; coverage's environment seed is 88320261103,
with the property's explicit seed unchanged.

A C# bounded search found a subtle counterexample to assuming mathematical
cycle order survives binary64 reassociation. At seed 2026112912, case 10:

| Quantity | Seconds |
|---|---:|
| Delay | 0.0022493039261022602 |
| Period | 0.05712670944671924 |
| Fall duration | 0.057126709446719236 |
| Committed time | 0.7448965267334524 |
| Current-cycle tail candidate | 0.8020232361801717 |
| Following-cycle base candidate | 0.8020232361801716 |

The following base is one ULP earlier than the tail. The public execution test
requires that earlier time to remain present. The min-comparison `<` to `==`
mutation passes the other three focused tests but fails this exact assertion.
Thus first-eligible selection is not equivalent to the retained minimum search.
Reproduction helper: `evaluation/PeriodicCornerWitness.cs`, compiled/executed
with managed Add-Type on .NET 10.0.14. It is a finite witness search, not a formal
IEEE proof or NativeAOT tool. Helper line/branch coverage is unmeasured.

## One native miss, not a sixteenth kill

The min-comparison `<` to `<=` remains native MissedMutant. In admitted configured
execution, committed time is nonnegative and the retained predicate requires a
finite corner strictly greater than that time. Every selected candidate is
therefore positive and finite. The replacement differs only when corner equals
the retained candidate; equal positive finite binary64 values have the same
representation, and assigning that value again changes neither the result nor
other state. This reasoning does not assume candidate iteration order. It is a
source-invariant scoped review, not a formal proof or a claim about arbitrary
external caller inputs or other predicate edits. Correct production code and
native outcome labels remain unchanged.

## Execution and scope

Full verification passes 63 library tests and 784 aggregate integration tests
(seven ignored), plus four focused tests. Repeated aggregate/focused executions
are not additional independent definitions or property seeds. Focused owned
waveform.rs coverage is 69/290 eligible lines (23.79%); other waveform families,
Rust branches, executable main and vendor code remain unmeasured in that scope.

An authored delayed positive-rise/fall PULSE and two-ohm load agree with ngspice
on LU, Faer and the experimental Intel backend at all 87 native accepted times:
174 signal-coordinate comparisons per backend, using bracketed interpolation of
18 retained samples. Maximum absolute difference is below 9e-16. Bounds remain
1 uV / 1 nA plus 1e-4 relative, with no startup exclusion or extrapolation.
The fixed-step fixtures use Backward Euler; other controller/method combinations are not newly qualified. This is not an original corpus increment or discontinuous-edge interpolation
qualification. An initial PowerShell comparison expression terminated on comma
precedence before producing a report; it is retained/excluded, and the corrected
loop supplies the reported comparisons.

The separate 15 Intel routine tests and six-case FP64/shape/corruption probe pass
on UHD Graphics 630, driver 31.0.101.2141, seed 18117. The authored PULSE check is
real circuit execution; it does not qualify arbitrary GPU decks or establish a
speedup. No dedicated new long-fuzz or Stryker campaign ran.

Raw artifacts: E:/Artifacts/Spice-periodic-source-contracts-20261129T185640Z.
The immutable qualification and private mutable replay snapshots, exact regex,
native logs, source mappings, baseline executable copies, coverage and oracle
data remain there. Frozen epoch totals stay 3,660 caught / 684 missed / 12 timeout
/ 55 native Unviable. Sixteen original review dispositions reduce the index gap
from 255 to 239; the scoped equivalent is not counted as a kill. No product
equation, tolerance, source admission rule, performance, Linux, formal or full
SPICE claim is made. Canonical main and unrelated work are preserved.


![Frozen scores and separate current review indexing](assessments/current-survivor-dispositions.svg)
