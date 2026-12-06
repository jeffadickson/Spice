#requires -Version 7.0
[CmdletBinding()]
param(
 [Parameter(Mandatory)][string]$SourceCheckout,
 [Parameter(Mandatory)][string]$CoreLibrary,
 [Parameter(Mandatory)][string]$JsonLibrary,
 [Parameter(Mandatory)][string]$Output,
 [ValidateSet('debug','release','unknown')][string]$CoreProfile='unknown',
 [switch]$Test
)
# Recompile integration glue against existing pinned artifacts; never download
# or rebuild another simulator implicitly, and never call debug-core timing release.
$ErrorActionPreference='Stop'
$repository=Split-Path -Parent $PSScriptRoot
foreach($directory in @($repository,$SourceCheckout,(Split-Path -Parent $Output))){if(!(Test-Path -LiteralPath $directory -PathType Container)){throw "Missing directory $directory"}}
foreach($file in @($CoreLibrary,$JsonLibrary)){if(!(Test-Path -LiteralPath $file -PathType Leaf)){throw "Missing library $file"}}
$artifact=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
if(!(Test-Path -LiteralPath $artifact -PathType Container)){throw 'Missing artifact root'}
if(![IO.Path]::GetFullPath($Output).StartsWith([IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetFullPath($artifact))+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){throw 'Output must remain under the artifact root'}
if(Test-Path -LiteralPath $Output){throw 'Preserve existing executable'}
$pin=(& git -c "safe.directory=$SourceCheckout" -C $SourceCheckout rev-parse HEAD).Trim()
if($LASTEXITCODE -or $pin-ne'29c28a022625fd7cc2c56ead1cce2d3066663074'){throw 'Pinned external source required'}
& git -c "safe.directory=$SourceCheckout" -C $SourceCheckout diff --quiet -- crates Cargo.toml Cargo.lock
if($LASTEXITCODE){throw 'Preserve modified external Rust sources; cached build association unavailable'}
$helper=Join-Path $repository 'evaluation/RSpiceResultProbe.rs'
$native=@();$registry=Join-Path ([Environment]::GetFolderPath([Environment+SpecialFolder]::UserProfile)) '.cargo/registry/src'
if($IsWindows-and(Test-Path -LiteralPath $registry -PathType Container)){
 Get-ChildItem -LiteralPath $registry -Directory|ForEach-Object{Get-ChildItem -LiteralPath $_.FullName -Directory -Filter 'windows_x86_64_msvc-*'}|ForEach-Object{
  $lib=Join-Path $_.FullName 'lib';if(Test-Path -LiteralPath $lib -PathType Container){$native+=@('-L',"native=$lib")}
 }
}
$saved=@{TEMP=$env:TEMP;TMP=$env:TMP};$prior=Get-Location
try{
 Set-Location -LiteralPath $repository
 $env:TEMP=Split-Path -Parent $Output;$env:TMP=$env:TEMP
 $mode=@();if($Test){$mode=@('--test')}
 & rustc $helper @mode --edition=2024 -C opt-level=3 --extern "rspice_core=$CoreLibrary" --extern "serde_json=$JsonLibrary" -L "dependency=$(Split-Path -Parent $CoreLibrary)" @native -o $Output
 if($LASTEXITCODE){throw 'Probe compilation failed; matching cached compiler/ABI required'}
 if($Test){& $Output *> ($Output+'.tests.log');if($LASTEXITCODE){throw 'External export boundary test failed'}}
 [ordered]@{source_pin=$pin;core_profile=$CoreProfile;test_binary=$Test.IsPresent;scope='Optimized export glue; cached external core not rebuilt; output-only snapshot retention; no model equations copied';rustc=((& rustc --version)-join ' ');files=@($helper,$CoreLibrary,$JsonLibrary,$Output|ForEach-Object{[ordered]@{path=[IO.Path]::GetFullPath($_);sha256=(Get-FileHash -LiteralPath $_).Hash}})}|ConvertTo-Json -Depth 5|Set-Content -LiteralPath ($Output+'.provenance.json')
}finally{Set-Location -LiteralPath $prior.Path;$env:TEMP=$saved.TEMP;$env:TMP=$saved.TMP}
