# LTRA model-only transient trial boundary

Reuses unmodified ngspice LTRA model equations from pinned source
`e8285746c73a8229cf922487c8ccfcf6bea61bce`, with two declared numerical
corrections in `Build.ps1`: the first delayed RLC quadrature interval begins at
the physical delay, and zero chopping tolerance retains older nonzero H1/H2/H3
history after a rounded zero coefficient. Original and transformed source hashes
are retained in the native build manifest. This is not an unmodified upstream
kernel. `convolution-support-proof.c` checks finite knot continuity, an independent
Bessel-series/quadrature reference, and collinear-grid invariance against the
closed-form ramp response. Its name denotes executable tests, not formal proof.
This module links no foreign
Newton, time integrator, sparse solver, analysis dispatcher or interpreter.

`Model::new(trusted_absolute_dll_path, Parameters)` prepares immutable configuration.
`evaluate(accepted_samples, trial_time)` returns local `A*x=b` for
`x=[V1+,V1-,V2+,V2-,I1,I2]`; currents enter positive terminals.
The first four rows are contributions to global nodal KCL, not standalone
zero-residual equations. Only the final two rows are local constitutive equations. R/L/C/G are
per chosen length unit and length uses the same unit. Only LC/RLC (G=0,
R>=0,L>0,C>0,length>0) are admitted. Native ABI version is exactly 0x00030000;
ABI1 and ABI2 modules are rejected by the current owner.

Accepted sample zero is the host DC solution at t=0. The explicit native context
retains two accepted-prefix caches. Every candidate loads a deep independent clone;
only the caller owns acceptance. The full accepted prefix is compared by binary64
bits, including all six terminal/current values and time. A matching parent can be
extended while a midpoint branch is retained separately. Rejected candidates never
mutate either accepted slot. Shorter or changed prefixes rebuild when necessary.
No histories or future events are dropped/coalesced. The stateless export remains
available as an independent same-DLL reference; its full replay remains expensive.
The favorable cache path avoids replaying every previous load on every trial;
cache misses can still require full replay. Finite model microbenchmarks do not
establish whole-deck throughput or original-deck qualification.
The caller alone appends accepted converged states and handles breakpoints and
integration error. No runtime integration or original-deck qualification follows
from these module tests. The returned breakpoint is the minimum observed event strictly after the last
accepted time, including events inside the candidate, or positive infinity.
`Model::limits()` calls native preprocessing without loading or accepting history;
it returns the physical delay and safe maximum step before a candidate is chosen.

ABI3 retains ABI2's80-byte Parameters with REL/ABS breakpoint tolerances,
COMPACTREL/ABS and u32 STEPLIMIT/truncDontCut flags. Defaults are1/1,
1e-3/1e-12,true/false. It adds required owned-context and allocation exports.
Original frontend COMPACTABS=1e-14 remains an explicit distinct configuration.
Quadratic interpolation is fixed; accepted-history compaction is disabled.
COMPACTREL/ABS still affect RLC maximum-safe-step preprocessing. The step cap is
min(delay, maxSafeStep) for default RLC; default LC uses delay. This follows pinned
ltratrun.c, whose executed STEPLIMIT cap is delay, rather than ltra.c's stale 0.8delay caption.
Every accepted and candidate gap is checked against the configured returned cap.

The shared ltra_abi.h fixes Parameters/Sample/Trial/Limits/Allocation to80/56/360/16/24 bytes;
C static assertions, Rust assertions and independent C# layout checks bind them.
No interpolation, global compaction, RC/RG, G!=0 or distributed initial-state
profile is introduced. Delay/event limits do not establish integration error control.
Build from the repository with `native/ltra-host/Build.ps1`, supplying existing
pinned SourceCheckout and a fresh Output beneath the existing artifact root.
The build copies source/header notices, records hashes and leaves DLL, proof,
logs and build products only in Output. The upstream checkout is not modified.
Set SPICE_LTRA_HOST to that trusted DLL and run this crate's tests with
`-- --include-ignored`; all Cargo target/TEMP/TMP paths must be under a unique
E: run directory. Ordinary test runs leave the native test ignored.

Licensing: original LTRA source headers identify Copyright 1990 Regents of the
University of California, author Jaijeet S. Roychowdhury. NGSPICE-COPYING.txt gives
the applicable Modified BSD source/binary redistribution and endorsement terms;
LTRA is not an exception listed there. Retain original notices and full terms
when redistributing. Build-time config is reused from the existing standalone
BSIM model owner. No RSpice source is copied.

Limits: Windows x64 only; native allocations preserve upstream fatal allocation
semantics (OOM abort is not process isolation). No fault containment guarantee,
Linux qualification or complete original transient qualification is claimed.
Current scoped tests/coverage are recorded in verification-abi3.md; ABI2 evidence
is historical. A held-voltage actual-prefix diagnostic reproduces a17.5367uA
native current jump across a delayed historical knot, identical in cached and
stateless replay. This is an open native-kernel/grid limitation, not hidden by a
tolerance change or a successful constant-segment test.

## Independent model-only reference qualification

`scripts/Test-LtraHistory.ps1` builds and runs the maintained C# probe and comparison
helpers against an explicitly trusted DLL and stock ngspice executable. It creates
fresh LC/RLC fixtures with matched 50-ohm source and load, then evaluates both a
fixed 0.1 ns grid and the oracle's actual accepted grid. The independent host solves
the two terminated-port equations; no product core or foreign analysis runtime is
used. All input/output voltage and source-current samples are compared. NaN,
missing columns, unordered coordinates and reference gaps fail explicitly.

On the recorded December 2 checkpoint, both 214-point native-grid replays agree
across all three signals (1,284 scalar comparisons). The separate 201-point fixed
grid has two LC and four RLC output disagreements near delayed corners after
interpolating native adaptive output. Keep those failures: replaying an oracle
grid diagnoses model equations and does not qualify our controller, interpolation,
original corpus decks or speed. Helpers use JIT execution; their C# line/branch
coverage is unavailable. Pester contract coverage of launcher commands is separate.

```powershell
$repository = (& git rev-parse --show-toplevel).Trim()
if (!(Test-Path -LiteralPath $repository -PathType Container)) { throw 'Missing checkout' }
$artifactRoot = if ($env:CODEX_ARTIFACT_ROOT) { $env:CODEX_ARTIFACT_ROOT } else { 'E:/Artifacts' }
if (!(Test-Path -LiteralPath $artifactRoot -PathType Container)) { throw 'Missing artifact root' }
foreach ($file in @($env:SPICE_LTRA_HOST, $env:NGSPICE_EXE)) {
    if (!$file -or !(Test-Path -LiteralPath $file -PathType Leaf)) { throw 'Set trusted provider and oracle paths' }
}
$output = Join-Path $artifactRoot ('Spice-ltra-model-' + [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssZ'))
& (Join-Path $repository 'scripts/Test-LtraHistory.ps1') -Provider $env:SPICE_LTRA_HOST -Oracle $env:NGSPICE_EXE -Output $output
```


The executable finite checks in proof.c are scenario assertions, not formal proof.
See verification-abi2.md for this successor's actual tests, coverage and remaining limits.

## ABI3 owned contexts and allocation reporting

Required exports are `spice_ltra_context_create`, `spice_ltra_context_evaluate`,
`spice_ltra_context_free`, and `spice_ltra_context_allocation`; `abi.h` documents
the signatures. Create returns NULL for invalid configuration. Each context owns
its configuration and all sample/history/coefficient/event buffers, retaining no
caller pointer. Serialize every operation per handle; destroy before unloading
the owning DLL. Concurrent same-handle calls, stale/foreign handles and concurrent
free are unsupported. Upstream allocation failure aborts; this is not recoverable
OOM handling or process isolation. Null free is harmless.

`Allocation` is three u64 fields (24 bytes): `retained_bytes`, `peak_bytes`,
`retained_samples`. Byte counts cover Context, both cached State structures, one
successful unaccepted candidate (if present), and all
actual allocated capacities: three coefficient buffers, four instance histories,
timepoints, owned Sample records, and the entire emitted-event queue. Peak includes
temporary prefix construction before eviction and candidate clones. A loaded
candidate may be promoted only after an explicit next call supplies its exact
complete parent prefix and matching endpoint time; otherwise it is discarded
before new construction. This avoids repeating the same constitutive load before
acceptance, without publishing rejected candidates or pruning history.
At most three full States are live at wrapper level. Allocator metadata and internal
realloc transient storage, other process memory and RSS are excluded. Samples sums
logical record counts in both slots, including duplicated parent prefixes. No RAM
cap or admission policy is imposed by this native accounting API.

`cache-proof.c` loads the built DLL's real reference/context/allocation exports,
compares all 45 Stamp doubles bitwise and statuses across finite LC/RLC control,
branch/rejection/malformed scenarios, and checks actual capacity accounting. Its
benchmarks time separate reference and cache loops. Physical matched-line histories
are solved in the test; external oracle and product controller qualification remain
separate. Coverage, mutation, fuzz and concurrent-misuse qualification are unavailable
for this new native slice unless separately reported with executed evidence.
