# LTRA model-only transient trial boundary

Reuses unmodified ngspice LTRA model equations from pinned source
`e8285746c73a8229cf922487c8ccfcf6bea61bce`. This module links no foreign
Newton, time integrator, sparse solver, analysis dispatcher or interpreter.

`Model::new(trusted_absolute_dll_path, Parameters)` prepares immutable configuration.
`evaluate(accepted_samples, trial_time)` returns local `A*x=b` for
`x=[V1+,V1-,V2+,V2-,I1,I2]`; currents enter positive terminals.
The first four rows are contributions to global nodal KCL, not standalone
zero-residual equations. Only the final two rows are local constitutive equations. R/L/C/G are
per chosen length unit and length uses the same unit. Only LC/RLC (G=0,
R>=0,L>0,C>0,length>0) are admitted. Native ABI version is 0x00010000.

Accepted sample zero is the host DC solution at t=0. Every evaluation recreates
native arrays, replays accepted records with LTRAaccept, evaluates the candidate,
and frees native state. Accepted records remain immutable. Rejection therefore
requires no native rollback. Replay is deliberately expensive: every trial replays its entire accepted prefix, and replayed loads also traverse history. Total work can grow cubically across a long run. This is a correctness prototype, not a performance claim.
The caller alone appends accepted converged states and handles breakpoints and
integration error. No runtime integration or original-deck qualification follows
from these module tests. The returned breakpoint is the minimum observed event
strictly after the trial, or positive infinity.

Native default quadratic interpolation is used by provider.c. The independent C
proof intentionally uses linear interpolation for an analytical matched LC step.
REL is fixed to native default 1; coefficient chopping defaults zero. Every
accepted and candidate gap must be at most the physical propagation delay.
History compaction is disabled to preserve caller-owned records. The prototype also fixes truncDontCut=true and therefore omits the native maxSafeStep calculation. COMPACTREL/ABS affect that calculation even without global trytocompact; they must be bound and its limit exposed before claiming original control parity. Global trytocompact, other REL values, RC/RG lines, nonzero G, LTE control variants and nondefault interpolation require explicit refusal until additional typed controls and tests exist. Delay limiting
and future events alone do not establish transient error control.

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
Linux qualification, full transient controller qualification, mutation/fuzz
campaign or branch/line coverage claim is made by this candidate.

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


The executable finite checks in `proof.c` are scenario assertions, not formal proof.
ABI 0x00010000 reports only events strictly after a candidate. It cannot report a
delayed event already crossed inside that candidate. The product controller must
not use this ABI for transient admission until an accepted-time event boundary and
clip/retry tests are implemented under an explicitly updated ABI contract.

