# VBIC model-only ownership candidate

This safe owner is now used by the simulator's bounded LEVEL4 DC path. The module provides
full-node DC residuals/Jacobians, not a foreign circuit solver. See
`docs/vbic-reuse-plan.md` and `docs/vbic-provider.sdoc` in the repository root.

The host currently supports Windows x64 only. Configure `SPICE_VBIC_HOST` with
the trusted absolute provider DLL path and `SPICE_VBIC_LOG_ROOT` with an existing
directory under the artifact root. Run `cargo test -- --include-ignored` with that
configuration to exercise native ownership; ordinary tests report it ignored.
All mutable Cargo output must
use a run-specific E: `--target-dir` and E: TEMP/TMP. No Linux, dynamic analysis,
active thermal-port or general original-corpus qualification is claimed. Original DC execution and numerical agreement remain separately reported.

## Configure the bounded DC runtime

From the simulator checkout, reuse the pinned ngspice source and installed build
compiler. The build script validates the upstream commit and preserves source
notices. Keep providers and diagnostic logs under the artifact root:

```powershell
$repo=(Get-Location).Path
if(!(Test-Path -LiteralPath $repo -PathType Container)){throw 'Checkout missing'}
$upstream=Join-Path (Split-Path $repo -Parent) 'ngspice-ngspice'
if(!(Test-Path -LiteralPath $upstream -PathType Container)){throw 'Pinned ngspice source missing'}
$root=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
if(!(Test-Path -LiteralPath $root -PathType Container)){throw 'Artifact root missing'}
$out=Join-Path $root ('Spice-vbic-provider-'+[DateTime]::UtcNow.ToString('yyyyMMddTHHmmssZ'))
$dll=& (Join-Path $repo 'scripts/Build-VbicProvider.ps1') -SourceCheckout $upstream -Output $out
$logs=Join-Path $out 'runtime-logs'
if(!(Test-Path -LiteralPath $out -PathType Container)){throw 'Provider output missing'}
if(!(Test-Path -LiteralPath $logs -PathType Container)){New-Item -ItemType Directory -Path $logs|Out-Null}
$env:SPICE_VBIC_HOST=$dll
$env:SPICE_VBIC_LOG_ROOT=$logs
```

The ordinary generated frontend can then prepare bounded NPN/PNP `LEVEL=4`
DC cards. Four-terminal thermal reference stays at ambient; fifth thermal ports,
AC, transient, noise and PZ are separate unavailable capabilities. Consult the
latest frozen original-deck evidence before claiming numerical compatibility.
