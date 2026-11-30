#requires -Version 7.0
<###
.SYNOPSIS
Builds a model-only provider from the pinned ngspice47+ BSIM4 4.8.3 source.
.DESCRIPTION
The upstream VERSION=4.82 dispatch is preserved, including its 4.8.3 selection.
This is a named compatibility lineage, not the exact Berkeley4.8.2 archive.
No foreign analysis, Newton, integration or sparse solver is linked.
###>
[CmdletBinding()]
param([Parameter(Mandatory)][string]$SourceCheckout,
      [Parameter(Mandatory)][string]$Output,
      [switch]$Coverage)
$ErrorActionPreference='Stop'
foreach($path in @($SourceCheckout,(Split-Path -Parent $Output))){
 if(!(Test-Path -LiteralPath $path -PathType Container)){throw "Missing directory: $path"}
}
if(Test-Path -LiteralPath $Output){throw 'Preserve existing output; select a fresh child'}
$artifactRoot=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
if(!(Test-Path -LiteralPath $artifactRoot -PathType Container)){throw 'Artifact root unavailable'}
$full=[IO.Path]::GetFullPath($Output);$allowed=[IO.Path]::GetFullPath($artifactRoot).TrimEnd('\','/')+[IO.Path]::DirectorySeparatorChar
if(!$full.StartsWith($allowed,[StringComparison]::OrdinalIgnoreCase)){throw 'Output must remain under artifact root'}
$pin=(& git -C $SourceCheckout rev-parse HEAD).Trim()
if($LASTEXITCODE -or $pin -ne 'e8285746c73a8229cf922487c8ccfcf6bea61bce'){throw 'ngspice source pin differs'}
$relative='src/spicelib/devices/bsim4'
if(& git -C $SourceCheckout status --porcelain -- $relative src/include/ngspice src/spicelib/devices/devsup.c COPYING){throw 'Pinned inputs are modified'}
$repo=Split-Path -Parent $PSScriptRoot;$owned=Join-Path $repo 'evaluation/Bsim482.Kernel'
if(!(Test-Path -LiteralPath $owned -PathType Container)){throw 'Owned facade unavailable'}
$files=@('b4set.c','b4temp.c','b4ld.c','b4geo.c','b4check.c','b4mpar.c','b4par.c','b4.c','bsim4def.h','bsim4ext.h','bsim4itf.h')
foreach($name in $files){if(!(Test-Path -LiteralPath (Join-Path $SourceCheckout "$relative/$name") -PathType Leaf)){throw "Missing pinned input: $name"}}
New-Item -ItemType Directory -Path $full|Out-Null
$code=Join-Path $full 'code';$tmp=Join-Path $full 'tmp';New-Item -ItemType Directory -Path $code,$tmp|Out-Null
$original=@();foreach($name in $files){$inputPath=Join-Path $SourceCheckout "$relative/$name";Copy-Item -LiteralPath $inputPath -Destination (Join-Path $code $name);$original+=@{path="$relative/$name";sha256=(Get-FileHash -LiteralPath $inputPath).Hash.ToLowerInvariant()}}
Copy-Item -LiteralPath (Join-Path $SourceCheckout 'src/spicelib/devices/devsup.c') -Destination (Join-Path $code 'devsup.c')
Copy-Item -LiteralPath (Join-Path $SourceCheckout 'COPYING') -Destination (Join-Path $full 'NGSPICE-COPYING.txt')
Copy-Item -LiteralPath (Join-Path $owned 'include') -Destination (Join-Path $full 'include') -Recurse
foreach($name in @('provider.c','provider.h','ngspice_glue.c')){Copy-Item -LiteralPath (Join-Path $owned $name) -Destination (Join-Path $code $name)}
# Preserve the diagnostic list owner while upstream prints through its cursor.
# This changes cleanup only; no current/charge equation or VERSION branch changes.
$check=Join-Path $code 'b4check.c';$text=Get-Content -Raw -LiteralPath $check
$needle='    if (wlstart->wl_next) {'
if(($text.Split($needle).Count-1) -ne 1 -or !$text.Contains('wl_free(wlstart);')){throw 'Pinned cleanup pattern differs'}
$text=$text.Replace($needle,"    wordlist *owned_words = wlstart;`n"+$needle).Replace('wl_free(wlstart);','wl_free(owned_words);')
[IO.File]::WriteAllText($check,$text)
[IO.File]::WriteAllText((Join-Path $full 'SOURCE-NOTICE.txt'),'BSIM4 model files: Copyright2025 University of California, ECL2 as retained in each source header. ngspice47+ source pin '+$pin+'. devsup/header notices retained. Owned changes: standalone runtime hooks, explicit lineage ABI, numeric VERSION spelling bridge, and diagnostic-list cleanup; no model equations changed. Not the exact Berkeley4.8.2 lineage. Preserve source headers, this notice, build manifest and NGSPICE-COPYING.txt with any distribution. General packaging/legal review remains separate.')
$oldTemp=$env:TEMP;$oldTmp=$env:TMP
try {
 $env:TEMP=$tmp;$env:TMP=$tmp;. (Join-Path $PSScriptRoot 'HostTools.ps1');Import-SpiceMsvc
 $compiler='cl.exe';$flags=@('/nologo','/O2','/D_CRT_SECURE_NO_WARNINGS','/DSPICE_NGSPICE_BSIM4','/LD')
 if($Coverage){$compiler='C:/Program Files/LLVM/bin/clang-cl.exe';if(!(Test-Path -LiteralPath $compiler -PathType Leaf)){throw 'Coverage compiler unavailable'};$flags+=@('/clang:-fprofile-instr-generate','/clang:-fcoverage-mapping')}
 $compile=@($files|Where-Object {$_ -like '*.c'})+@('devsup.c','provider.c','ngspice_glue.c')
 Push-Location -LiteralPath $code
 try{& $compiler @flags "/I$full/include" "/I$SourceCheckout/src/include" "/I$SourceCheckout/src/include/ngspice" @compile /Fe:spice_bsim4_ngspice47.dll *> (Join-Path $full 'compile.log');if($LASTEXITCODE){throw 'Pinned provider compile failed'}}finally{Pop-Location}
 $compiled=@(Get-ChildItem -LiteralPath $code -File|Where-Object Extension -In '.c','.h'|ForEach-Object {@{path=$_.Name;sha256=(Get-FileHash -LiteralPath $_.FullName).Hash.ToLowerInvariant()}})
 $ownedHeaders=@(Get-ChildItem -LiteralPath (Join-Path $full 'include') -Recurse -File|ForEach-Object {@{path=[IO.Path]::GetRelativePath($full,$_.FullName);sha256=(Get-FileHash -LiteralPath $_.FullName).Hash.ToLowerInvariant()}})
 $compilerPath=(Get-Command $compiler).Source
 [ordered]@{owned_headers=$ownedHeaders;compiler_file_version=(Get-Item -LiteralPath $compilerPath).VersionInfo.FileVersion;compiler_sha256=(Get-FileHash -LiteralPath $compilerPath).Hash.ToLowerInvariant();lineage='ngspice47+ BSIM4 4.8.3, VERSION=4.82 dispatch preserved';source_commit=$pin;original=$original;compiled=$compiled;flags=$flags;compiler=(Get-Command $compiler).Source;provider_sha256=(Get-FileHash -LiteralPath (Join-Path $code 'spice_bsim4_ngspice47.dll')).Hash.ToLowerInvariant();coverage=[bool]$Coverage;scope='model-only DC; no foreign circuit/analysis/Newton/integration solver';changes=@('GEN terminal initialization/metadata and diagnostic ownership','Typed VERSION double4.82 becomes exact spelling4.82 for the upstream string selector','Preserve original diagnostic list owner before freeing')}|ConvertTo-Json -Depth 8|Set-Content -LiteralPath (Join-Path $full 'build-manifest.json')
 Join-Path $code 'spice_bsim4_ngspice47.dll'
}finally{$env:TEMP=$oldTemp;$env:TMP=$oldTmp}