# Experimental Intel circuit provider

This is a hybrid GPU-assisted **linear solve** provider for the existing Rust
circuit engine. Assembly, models, Newton iteration, integration, residual audits
and small GMRES host operations remain on the CPU. ViennaCL's FP64 vector/matrix
operations run on an explicitly enumerated Intel GPU. No CPU linear-solver
fallback is allowed. The normal LU/QR/Faer builds remain independent.

Currently assessed platform: Windows x64, Intel UHD Graphics 630,
driver 31.0.101.2141. Linux and other devices are unqualified. General MNA may
fail convergence; dimensions remain bounded to 256 original unknowns. AC uses
an exact real block embedding with at most 512 native unknowns.

## Build and exercise

Reuse a clean ViennaCL checkout at commit
`77e9049d5622d46b6801a725917a931eda096f76` (release-1.7.1).
With the repository and existing artifact root resolved in PowerShell:

```powershell
if (!(Test-Path -LiteralPath $repository -PathType Container)) { throw 'Missing source' }
if (!(Test-Path -LiteralPath $viennaCl -PathType Container)) { throw 'Missing pinned dependency' }
if (!(Test-Path -LiteralPath $artifactRoot -PathType Container)) { throw 'Missing artifact root' }
$native = Join-Path $artifactRoot ('Spice-intel-native-' + [guid]::NewGuid().ToString('N'))
& (Join-Path $repository 'scripts/Build-IntelProvider.ps1') -ViennaClRoot $viennaCl -OutputDirectory $native
if (!$?) { throw 'Provider build failed' }
$env:SPICE_INTEL_HOST = Join-Path $native 'spice_intel_opencl.dll'
& (Join-Path $repository 'scripts/Test-IntelCircuits.ps1') -ArtifactRoot $artifactRoot
```

Windows manages ordinary memory/paging; use bounded concurrency and monitor
mutation workers for actual runaway growth. All build, shader-cache, TEMP/TMP
and test paths must remain on E:.
Use `cargo ... --features intel-opencl` and backend `intel` for the optional
provider; `--intel-device` enumerates metadata without starting a compute context.
The standalone/schematic UI is not qualified for this provider by these tests.

## Bounded GMRES recovery

The original preconditioned Householder path fails a well-conditioned, purely
reactive source-constrained AC example. The pinned library's alternative
unpreconditioned pipelined path solves it, but cannot replace the original path
universally: it fails the corresponding real DC bias. The adapter therefore
retains the original path and permits one pipelined GPU attempt only after a
rejected numerical candidate. Both use the same original-system residual gate;
each has at most one initial solve and three GPU residual corrections. The
original scaled RHS is restored before the second formulation. OpenCL/admission
errors are not converted into numerical recovery. No CPU solver is selected.

Rebuild this DLL and explicitly select its path through `SPICE_INTEL_HOST` to
use the correction; rebuilding only the Rust engine does not replace an older
externally loaded provider. `Test-IntelCircuits.ps1` now includes the pure-capacitor
and MOS accumulation AC regressions and complex-drive properties. See
`docs/intel-capacitive-ac.md` for actual evidence and qualification limits.

`Build-IntelEngine.ps1` is a diagnostic snapshot path: Cargo builds the library
graph, then rustc links the normal CLI source into a fresh executable. It avoids
overwriting an executable used by another job. It is a dev-profile executable,
not evidence of an optimized release build. `Test-IntelSnapshot.ps1` records
library and CLI hashes separately and rejects changing dependencies.

## Ownership and lifecycle

The trusted native module path is process configuration, never deck-controlled.
Only the isolated host crate uses unsafe FFI. The context is serialized and
explicitly shut down before DLL process detach. Shutdown is a **final process
operation**; reopening the provider afterward is not qualified. The CLI and
physical integration test each shut down once, after all solves.

CMake produces a narrow, noticed overlay of ViennaCL's `ocl/backend.hpp` that
adds context erasure; assigning an empty context is invalid in this version.
No numerical dependency implementation is changed. The dependency checkout
must be clean, including untracked headers. Build manifests retain all header
hashes and the generated overlay hash.

## Attribution

| Material | Author/source | License and redistribution |
|---|---|---|
| ViennaCL 1.7.1 numerical and OpenCL headers | ViennaCL contributors, [pinned source](https://github.com/viennacl/viennacl-dev/tree/77e9049d5622d46b6801a725917a931eda096f76) | MIT/X11; build copies `LICENSE` to `VIENNACL-LICENSE.txt`; retain with DLL |
| Generated context-lifecycle overlay | Original ViennaCL header plus owned accessor described above | Retains upstream notices; separately hashed modification |
| OpenCL loader/import table | Installed Windows OpenCL ICD loader | System loader is not redistributed; only an import library is generated locally |
| C ABI glue, Rust adapter and orchestration | This repository | Repository license |

See `docs/intel-circuit-results.md` for actual deck evidence, failures, measured
latency, build profiles and coverage limitations. Matrix multiplication alone
does not establish circuit execution, accuracy or acceleration.

## Clamped-port short-restart recovery

A captured four-unknown transmission-line correction combines a 0.4 V clamp
with a 2.4000004408251365e-12 A KCL load. The full-basis Householder solve
exhausts 1024 iterations with NaNs; the existing pipelined recovery returns
near-zero candidates and fails the original physical gate. Tiny loads alone
are not causal: isolated 1e-100 A controls pass the preserved provider.

After both existing numerical formulations fail, the adapter now permits one
additional Householder GPU attempt with restart dimension min(n,2). This avoids
extending the captured system's two-dimensional invariant Krylov subspace into
unstable additional directions. The original RHS is restored, all original
rows remain checked, and this attempt has the same three-correction limit.
The existing formulations remain first; API/allocation failures do not trigger
recovery. There are at most three formulations, with at most four solves each.
This is a bounded recovery, not universal convergence qualification.

CMake/CTest includes `homogeneous_zero` and Windows `gpu_regression`; the latter
uses actual OpenCL and an explicit DLL argument, so the same test executable can
establish preserved-old/new causality. It checks analytical clamped-port KCL,
original componentwise residuals, seeded loads, uniform scale covariance within
1e-100 through 1e100, malformed admission, and singular inconsistent refusal.
An exploratory uniform scale 1e-250 failed: finite input alone does not prevent
squared-norm underflow in the pinned library. Extreme scale convergence remains
unqualified. See docs/intel-short-restart.sdoc for the draft bounded contract.

Recovery cost is cumulative: the frozen failing witness first exhausts the
full-basis Householder call (diagnostic tag reports1024 iterations, NaNs), then
runs the pipelined initial call (tag reports512, error1) and all three residual
corrections, before the short-restart attempt. Those tag counters describe an
individual library solve, never aggregate work. The native ABI exposes no
iteration counter, and the diagnostic trace did not instrument every correction
counter; exact total Krylov iterations are unavailable. The bounded worst case
is twelve GPU solver calls, each configured with a1024-iteration budget.
ViennaCL rounds a nondivisible budget up to a whole restart: an individual
dimension-k call may execute ceil(1024/k)*k iterations. The short dimension2
budget is exactly1024.
Passing the short attempt does not imply only that attempt's work was incurred.
No speedup is claimed.

