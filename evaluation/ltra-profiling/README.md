# Experimental LTRA profiling packet
Baseline61041cebf716fe7fd17f32fc55cf54e81a102535. No production promotion. No binaries/vendor source copies.

## Provenance

The patch, analyzer and launcher are owned experimental code for this repository.
The prepared request is engineering data derived from ngspice
`tests/transmission/ltra1_1_line.cir` at source pin
`e8285746c73a8229cf922487c8ccfcf6bea61bce`, mirrored in
JaimeHW/RSpice at29c28a022625fd7cc2c56ead1cce2d3066663074.
Its text was checked against the primary fixture after line-ending normalization;
the exact mirrored byte hash and request hash remain in experiment-evidence.json.
The upstream ngspice test-data license is Modified BSD; attribution and complete
upstream conditions are retained in `../../native/ltra-host/NGSPICE-COPYING.txt`.
The fixture header does not identify an individual author. No restricted RSpice
implementation code or third-party product artwork is included.

`bundle-manifest.json` checksums refer to the canonical LF files stored in Git,
as enforced by the repository attributes. Historical execution manifests retain
their original raw source hashes separately; line-ending-normalized patch
reproduction does not claim byte-identical historical binaries.

instrumentation.patch includes all13 changed/new files. Historical instrumentation.diff included only9 existing files and omitted4new files. Verified portable patch applies to13-file baseline snapshot and reproduces all LF-normalized source contents; byte hashes can differ from original due CRLF. Source manifest records exact original instrumented hashes. Patch transport corrections (CRLF and missing new-file mode headers) were setup-only, no workloads rerun.

Reproduction: verify existing Git/Rust1.99.1/SDK10.0.404/MSVC and pinned ngspice e8285746c73a8229cf922487c8ccfcf6bea61bce. Check source/parent directories with Test-Path -LiteralPath -PathType Container. Create a fresh E:/Artifacts run directory only after verifying its parent. Archive baseline into run/source, apply patch using git apply --check then git apply. Set TEMP/TMP and CARGO_TARGET_DIR to private verified E subdirectories. Preserve LF source line endings.

This is a Windows x64 diagnostic, not Linux or production qualification. After
preparing the patched private source, set these three absolute paths explicitly
and validate them before invoking the existing build integration:

```powershell
param(
    [Parameter(Mandatory)][string]$PatchedSource,
    [Parameter(Mandatory)][string]$NgspiceSource,
    [Parameter(Mandatory)][string]$RunDirectory
)
foreach ($directory in @($PatchedSource, $NgspiceSource, (Split-Path -Parent $RunDirectory))) {
    if (-not (Test-Path -LiteralPath $directory -PathType Container)) { throw 'Required directory missing' }
}
if ([IO.Path]::GetPathRoot([IO.Path]::GetFullPath($RunDirectory)) -ine 'E:\') { throw 'Use a private E: artifact directory' }
if (Test-Path -LiteralPath $RunDirectory) { throw 'Preserve existing output; choose a fresh directory' }
New-Item -ItemType Directory -Path $RunDirectory | Out-Null
$temporary = Join-Path $RunDirectory 'tmp'
New-Item -ItemType Directory -Path $temporary | Out-Null
$priorEnvironment = @{}
foreach ($name in @('TEMP','TMP','CARGO_TARGET_DIR','SPICE_LTRA_HOST')) { $priorEnvironment[$name] = [Environment]::GetEnvironmentVariable($name, 'Process') }
Push-Location -LiteralPath $PatchedSource
try {
    if (-not (Test-Path -LiteralPath './native/ltra-host' -PathType Container)) { throw 'Missing patched model owner' }
    $env:TEMP = $env:TMP = $temporary
    $env:CARGO_TARGET_DIR = Join-Path $RunDirectory 'target'
    & ./native/ltra-host/Build.ps1 -SourceCheckout $NgspiceSource -Output (Join-Path $RunDirectory 'native-build')
    if ($LASTEXITCODE) { throw 'Native build/proof failed' }
    $env:SPICE_LTRA_HOST = Join-Path $RunDirectory 'native-build/code/spice_ltra_history.dll'
    if (-not (Test-Path -LiteralPath $env:SPICE_LTRA_HOST -PathType Leaf)) { throw 'Missing private profiling module' }
    cargo test --manifest-path native/ltra-host/Cargo.toml --test profile_probe -- --include-ignored
    if ($LASTEXITCODE) { throw 'Profiling owner proof failed' }
    cargo build --release --features intel-opencl --bin circuit-simulator -j 2
    if ($LASTEXITCODE) { throw 'Profiling engine build failed' }
} finally {
    Pop-Location
    foreach ($name in $priorEnvironment.Keys) { [Environment]::SetEnvironmentVariable($name, $priorEnvironment[$name], 'Process') }
}
```

This parameterized recipe preserves the executed build order; the historical
launcher/source manifests remain the exact record of the original experiment.
Build.ps1 runs native proofs. Capture versions, logs and source/module/engine hashes; no installation. Copy release engine to run/profile-engine.

Run-OriginalProfile.ps1 is historical exact launcher, verification-only unless -Run. It contains historical checkout J:/dev/spnoise-1202 and built binary hashes: parameterize/adapt those explicitly for a new machine/build, retain adapted script/hash. Do not rewrite original-request.json. Its exact SHA is b3ca7d8f21afd3ff9df5987a38f23db042b689d0b7c4ca388ba7f7d3fd0a7409. Launcher acquires canonical endurance lease, refuses existing output, isolates TEMP/TMP, and kills owned process tree after30seconds. Run only in a quiet approved timing window. Do not treat rebuilt binaries as byteidentical automatically.

Analyze using dotnet run --file Analyze-Profile.cs --artifacts-path <run>/analysis-build -- <run>/original-profile/profile.ndjson <run>/original-profile/exit.json <run>/profile-analysis.json.

Experimental getter is private, not production ABI. Original logical Context120bytes excludes176bytes extra profiling bookkeeping. Clock_errors must0 and frequency positive; otherwise native timing unavailable. Nested native timers must not be added to FFI totals. No line/branch coverage or whole-circuit A/A trajectory qualification for instrumentation. Actual partial29rows reached18.254ns/47ns, audit0; no complete result. Optimistic removable-work bound1.210x is not measured speedup. See findings/evidence for finite proof counts, exact hashes, censoring and limits. TXL assessment remains source-only with a proposed integer-time/rollback model proof, not implementation.

