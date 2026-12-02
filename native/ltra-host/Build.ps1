#requires -Version 7.0
param([Parameter(Mandatory)][string]$SourceCheckout,[Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
foreach($p in @($SourceCheckout,(Split-Path $Output -Parent))){if(!(Test-Path -LiteralPath $p -PathType Container)){throw "Missing directory: $p"}}
if(Test-Path -LiteralPath $Output){throw 'Fresh output required'}
$artifact=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
if(!(Test-Path -LiteralPath $artifact -PathType Container)){throw 'Artifact root missing'}
if(![IO.Path]::GetFullPath($Output).StartsWith([IO.Path]::GetFullPath($artifact).TrimEnd('\','/')+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){throw 'Output must be beneath artifact root'}
$pin=(& git -C $SourceCheckout rev-parse HEAD).Trim()
if($pin-ne'e8285746c73a8229cf922487c8ccfcf6bea61bce'){throw 'ngspice source pin mismatch'}
if(& git -C $SourceCheckout status --porcelain -- src/spicelib/devices/ltra src/include/ngspice COPYING){throw 'Pinned model inputs modified'}
New-Item -ItemType Directory -Path $Output|Out-Null
foreach($d in @('code','tmp','include','include/ngspice')){New-Item -ItemType Directory -Path (Join-Path $Output $d)|Out-Null}
$files=@('ltraload.c','ltraacct.c','ltratemp.c','ltramisc.c','ltradefs.h','ltraext.h')
foreach($f in $files){Copy-Item -LiteralPath "$SourceCheckout/src/spicelib/devices/ltra/$f" -Destination "$Output/code"}
Copy-Item -LiteralPath "$PSScriptRoot/abi.h" -Destination "$Output/code"
Copy-Item -LiteralPath "$PSScriptRoot/ltra_abi.h" -Destination "$Output/code"
Copy-Item -LiteralPath "$PSScriptRoot/provider.c" -Destination "$Output/code"
Copy-Item -LiteralPath "$PSScriptRoot/cache.c" -Destination "$Output/code"
Copy-Item -LiteralPath "$PSScriptRoot/cache-proof.c" -Destination "$Output/code"
Copy-Item -LiteralPath "$PSScriptRoot/proof.c" -Destination "$Output/code"
Copy-Item -LiteralPath "$SourceCheckout/COPYING" -Destination "$Output/NGSPICE-COPYING.txt"
$repo=Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
Copy-Item -LiteralPath "$repo/evaluation/Bsim482.Kernel/include/ngspice/config.h" -Destination "$Output/include/ngspice"
$saved=@{TEMP=$env:TEMP;TMP=$env:TMP}
try{
 $env:TEMP="$Output/tmp";$env:TMP="$Output/tmp";. "$repo/scripts/HostTools.ps1";Import-SpiceMsvc
 Push-Location -LiteralPath "$Output/code"
 try{
  $args=@('/nologo','/std:c11','/O2','/W3','/D_CRT_SECURE_NO_WARNINGS',"/I$Output/include","/I$SourceCheckout/src/include",'ltraload.c','ltraacct.c','ltratemp.c','ltramisc.c')
  & cl.exe @args /LD cache.c /Fe:spice_ltra_history.dll *> "$Output/compile.log";if($LASTEXITCODE){throw 'DLL compilation failed'}
  & cl.exe @args proof.c /Fe:ltra_history_proof.exe *> "$Output/proof-compile.log";if($LASTEXITCODE){throw 'Proof compilation failed'}
  & cl.exe @args cache-proof.c /Fe:ltra_cache_proof.exe *> "$Output/cache-proof-compile.log";if($LASTEXITCODE){throw 'Cache proof compilation failed'}
  & './ltra_cache_proof.exe' *> "$Output/cache-test.log";if($LASTEXITCODE){throw 'Cache differential proof failed'}
  & './ltra_history_proof.exe' *> "$Output/test.log";if($LASTEXITCODE){throw 'Lifecycle proof failed'}
 }finally{Pop-Location}
 @{abi_version="0x00030000";policy_inputs=@(@("ltra.c","ltratrun.c","ltrampar.c")|ForEach-Object {@{path=$_;sha256=(Get-FileHash -LiteralPath "$SourceCheckout/src/spicelib/devices/ltra/$_").Hash}});pin=$pin;dll_sha256=(Get-FileHash -LiteralPath "$Output/code/spice_ltra_history.dll").Hash;owned=@(@("provider.c","cache.c","proof.c","cache-proof.c","ltra_abi.h","abi.h")|ForEach-Object {@{path=$_;sha256=(Get-FileHash -LiteralPath "$Output/code/$_").Hash}});config_sha256=(Get-FileHash -LiteralPath "$Output/include/ngspice/config.h").Hash;headers=@(Get-ChildItem -LiteralPath "$SourceCheckout/src/include/ngspice" -File|ForEach-Object {@{path=$_.Name;sha256=(Get-FileHash -LiteralPath $_.FullName).Hash}});compiler=(Get-Command cl.exe).Source;compiler_sha256=(Get-FileHash -LiteralPath (Get-Command cl.exe).Source).Hash;inputs=@($files|ForEach-Object {@{path=$_;sha256=(Get-FileHash -LiteralPath "$Output/code/$_").Hash}})}|ConvertTo-Json -Depth 6|Set-Content -LiteralPath "$Output/build-manifest.json"
 "$Output/code/spice_ltra_history.dll"
}finally{$env:TEMP=$saved.TEMP;$env:TMP=$saved.TMP}
