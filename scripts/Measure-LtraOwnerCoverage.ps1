#requires -Version 7.0
param(
    [Parameter(Mandatory)][string]$Repository,
    [Parameter(Mandatory)][string]$Output,
    [Parameter(Mandatory)][string]$Module,
    [Parameter(Mandatory)][string]$HistoricalAbi2Module
)
# The owner is a standalone std-only crate. Instrument its real unit entry point
# without rebuilding or instrumenting unrelated solver/vendor dependencies.
$ErrorActionPreference='Stop'
if(!$IsWindows -or [IntPtr]::Size-ne8){throw 'Windows x64 qualification required'}
foreach($directory in @($Repository,(Split-Path $Output -Parent))){if(!(Test-Path -LiteralPath $directory -PathType Container)){throw "Missing directory: $directory"}}
foreach($file in @($Module,$HistoricalAbi2Module)){if(![IO.Path]::IsPathFullyQualified($file)-or!(Test-Path -LiteralPath $file -PathType Leaf)){throw 'Explicit trusted provider paths required'}}
$artifact=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
if(!(Test-Path -LiteralPath $artifact -PathType Container)){throw 'Missing artifact root'}
if(![IO.Path]::GetFullPath($Output).StartsWith([IO.Path]::GetFullPath($artifact).TrimEnd('\','/')+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){throw 'Coverage output must be beneath artifact root'}
if(Test-Path -LiteralPath $Output){throw 'Fresh coverage output required'}
$source=Join-Path $Repository 'native/ltra-host/lib.rs'
if(!(Test-Path -LiteralPath $source -PathType Leaf)){throw 'Missing owner source'}
$sourceHash=(Get-FileHash -LiteralPath $source).Hash
$moduleHash=(Get-FileHash -LiteralPath $Module).Hash
New-Item -ItemType Directory -Path $Output|Out-Null
$saved=@{};foreach($name in @('SPICE_LTRA_HOST','SPICE_LTRA_ABI2_REFERENCE','LLVM_PROFILE_FILE','TEMP','TMP')){$saved[$name]=[Environment]::GetEnvironmentVariable($name,'Process')}
Push-Location -LiteralPath $Repository
try {
    $env:SPICE_LTRA_HOST=$Module;$env:SPICE_LTRA_ABI2_REFERENCE=$HistoricalAbi2Module
    $env:LLVM_PROFILE_FILE=Join-Path $Output '%m-%p.profraw';$env:TEMP=$Output;$env:TMP=$Output
    $version=(& rustc --version);if($LASTEXITCODE){throw 'Pinned compiler unavailable'}
    $sysroot=(& rustc --print sysroot).Trim();$llvm=Join-Path $sysroot 'lib/rustlib/x86_64-pc-windows-msvc/bin'
    foreach($tool in @('llvm-profdata.exe','llvm-cov.exe')){if(!(Test-Path -LiteralPath (Join-Path $llvm $tool) -PathType Leaf)){throw 'Matching LLVM tools unavailable'}}
    $binary=Join-Path $Output 'owner-tests.exe'
    & rustc --edition=2024 --test $source --crate-name spice_ltra_owner_coverage -C instrument-coverage -o $binary *> (Join-Path $Output 'build.log')
    if($LASTEXITCODE){throw 'Instrumented owner build failed'}
    & $binary --include-ignored *> (Join-Path $Output 'test.log');if($LASTEXITCODE){throw 'Instrumented owner tests failed'}
    $profiles=@(Get-ChildItem -LiteralPath $Output -Filter '*.profraw' -File|ForEach-Object FullName)
    if(!$profiles.Count){throw 'No owner profiles'}
    $merged=Join-Path $Output 'merged.profdata'
    & (Join-Path $llvm 'llvm-profdata.exe') merge -sparse @profiles -o $merged;if($LASTEXITCODE){throw 'Profile merge failed'}
    $report=& (Join-Path $llvm 'llvm-cov.exe') show $binary "-instr-profile=$merged" -format=text -show-line-counts-or-regions $source 2> (Join-Path $Output 'llvm.log')
    if($LASTEXITCODE){throw 'Annotated coverage failed'}
    $report|Set-Content -LiteralPath (Join-Path $Output 'annotated.txt')
    $raw=& (Join-Path $llvm 'llvm-cov.exe') export $binary "-instr-profile=$merged" 2>> (Join-Path $Output 'llvm.log')
    if($LASTEXITCODE){throw 'Coverage export failed'}
    [IO.File]::WriteAllText((Join-Path $Output 'raw.json'),($raw-join"`n"))
    # LLVM's annotated line counters are authoritative. Exclude the explicit
    # unit-test module, retaining production Windows paths only in this metric.
    $testStart=(Select-String -LiteralPath $source -Pattern '^#\[cfg\(test\)\]'|Select-Object -First 1).LineNumber
    if(!$testStart){throw 'Test boundary absent'}
    $rows=@($report|ForEach-Object {if($_-match '^\s*(\d+)\|\s*([0-9.]+[kMGT]?)\|'-and[int]$Matches[1]-lt$testStart){[pscustomobject]@{line=[int]$Matches[1];covered=$Matches[2]-ne'0'}}})
    if(!$rows.Count){throw 'No production line counters'}
    $covered=@($rows|Where-Object covered).Count
    if((Get-FileHash -LiteralPath $source).Hash-ne$sourceHash-or(Get-FileHash -LiteralPath $Module).Hash-ne$moduleHash){throw 'Owner/module changed during coverage'}
    [ordered]@{tool='rustc instrument-coverage + matching LLVM';rustc=$version;source=$source;source_sha256=$sourceHash.ToLowerInvariant();module=$Module;module_sha256=$moduleHash.ToLowerInvariant();historical_abi2_module=$HistoricalAbi2Module;historical_abi2_sha256=(Get-FileHash -LiteralPath $HistoricalAbi2Module).Hash.ToLowerInvariant();lines=@{count=$rows.Count;covered=$covered;percent=100.*$covered/$rows.Count};branches=$null;scope='Production owner lines before cfg(test); real trusted ABI3 with explicit historical ABI2 rejection';limitations=@('Rust branch coverage unmeasured.','Native C is not instrumented by this run; its separate Clang coverage has a different scope.','Other-platform conditional source is not compiled.','No OOM or concurrent misuse qualification.')}|ConvertTo-Json -Depth 6|Set-Content -LiteralPath (Join-Path $Output 'summary.json')
} finally {
    Pop-Location
    foreach($name in $saved.Keys){[Environment]::SetEnvironmentVariable($name,$saved[$name],'Process')}
}
