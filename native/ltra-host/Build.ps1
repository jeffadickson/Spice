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
# The pinned RLC quadrature carries the preceding history interval into the
# first delayed coefficient. Its lower bound can precede the kernel support T,
# producing a finite jump when auxindex advances. Restore the causal boundary
# explicitly; retain original and transformed hashes instead of claiming an
# unmodified upstream numerical implementation.
$misc=Join-Path $Output 'code/ltramisc.c'
$originalMiscHash=(Get-FileHash -LiteralPath $misc).Hash
$text=[IO.File]::ReadAllText($misc)
$newline=if($text.Contains("`r`n")){"`r`n"}else{"`n"}
$marker='if (i <= auxindex) {'
if(([regex]::Matches($text,[regex]::Escape($marker))).Count -ne 1 -or
   !$text.Contains('* if (i == auxindex) { lolimit2 = T; delta2 = hilimit2 - lolimit2; }')){
 throw 'Pinned delayed-support quadrature site changed; refuse an unreviewed transform'
}
$text=$text.Replace($marker,$marker+$newline+
 '      /* The partial delayed interval starts at kernel support T. */'+$newline+
 '      if (i == auxindex) { lolimit2 = T; delta2 = hilimit2 - lolimit2; }')
$text=$text.Replace('* if (i == auxindex) { lolimit2 = T; delta2 = hilimit2 - lolimit2; }',
 '* Delayed support boundary restored above; no pre-delay convolution.')
# Zero chopping tolerance means full history. A single rounded coefficient
# equal to zero does not prove that every older coefficient is zero; clustered
# collinear samples otherwise erase a finite H1/H2/H3 contribution.
foreach($kernel in @('h1dash','h2','h3dash')){
 $relativeName=$kernel.Replace('dash','')+'relval'
 $cutoff="if (fabs(*($($kernel)coeffs + i)) <= $relativeName)"
 if(([regex]::Matches($text,[regex]::Escape($cutoff))).Count -ne 1){
  throw "Pinned zero-chop site changed for $kernel; refuse an unreviewed transform"
 }
 $text=$text.Replace($cutoff,$cutoff.Replace('if (','if (reltol > 0.0 && '))
}
[IO.File]::WriteAllText($misc,$text,[Text.UTF8Encoding]::new($false))
$kernelCorrection=@{ids=@('LTRA-H2-DELAYED-SUPPORT-001','LTRA-ZERO-CHOP-HISTORY-001');original_sha256=$originalMiscHash;transformed_sha256=(Get-FileHash -LiteralPath $misc).Hash;scope='Causal first delayed RLC interval and complete zero-chop tails; no history pruning or tolerance changes'}
Copy-Item -LiteralPath "$PSScriptRoot/abi.h" -Destination "$Output/code"
Copy-Item -LiteralPath "$PSScriptRoot/ltra_abi.h" -Destination "$Output/code"
Copy-Item -LiteralPath "$PSScriptRoot/provider.c" -Destination "$Output/code"
Copy-Item -LiteralPath "$PSScriptRoot/cache.c" -Destination "$Output/code"
Copy-Item -LiteralPath "$PSScriptRoot/cache-proof.c" -Destination "$Output/code"
Copy-Item -LiteralPath "$PSScriptRoot/proof.c" -Destination "$Output/code"
Copy-Item -LiteralPath "$PSScriptRoot/convolution-support-proof.c" -Destination "$Output/code"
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
  & cl.exe @args cache.c convolution-support-proof.c /Fe:ltra_support_tests.exe *> "$Output/support-compile.log";if($LASTEXITCODE){throw 'Delayed-support test compilation failed'}
  & './ltra_cache_proof.exe' *> "$Output/cache-test.log";if($LASTEXITCODE){throw 'Cache differential proof failed'}
  & './ltra_history_proof.exe' *> "$Output/test.log";if($LASTEXITCODE){throw 'Lifecycle proof failed'}
  & './ltra_support_tests.exe' *> "$Output/support-test.log";if($LASTEXITCODE){throw 'Delayed-support continuity or independent quadrature test failed'}
 }finally{Pop-Location}
 @{kernel_correction=$kernelCorrection;build_helper_sha256=(Get-FileHash -LiteralPath $PSCommandPath).Hash;abi_version="0x00030000";policy_inputs=@(@("ltra.c","ltratrun.c","ltrampar.c")|ForEach-Object {@{path=$_;sha256=(Get-FileHash -LiteralPath "$SourceCheckout/src/spicelib/devices/ltra/$_").Hash}});pin=$pin;dll_sha256=(Get-FileHash -LiteralPath "$Output/code/spice_ltra_history.dll").Hash;owned=@(@("provider.c","cache.c","proof.c","cache-proof.c","convolution-support-proof.c","ltra_abi.h","abi.h")|ForEach-Object {@{path=$_;sha256=(Get-FileHash -LiteralPath "$Output/code/$_").Hash}});config_sha256=(Get-FileHash -LiteralPath "$Output/include/ngspice/config.h").Hash;headers=@(Get-ChildItem -LiteralPath "$SourceCheckout/src/include/ngspice" -File|ForEach-Object {@{path=$_.Name;sha256=(Get-FileHash -LiteralPath $_.FullName).Hash}});compiler=(Get-Command cl.exe).Source;compiler_sha256=(Get-FileHash -LiteralPath (Get-Command cl.exe).Source).Hash;inputs=@($files|ForEach-Object {@{path=$_;sha256=(Get-FileHash -LiteralPath "$Output/code/$_").Hash}})}|ConvertTo-Json -Depth 6|Set-Content -LiteralPath "$Output/build-manifest.json"
 "$Output/code/spice_ltra_history.dll"
}finally{$env:TEMP=$saved.TEMP;$env:TMP=$saved.TMP}
