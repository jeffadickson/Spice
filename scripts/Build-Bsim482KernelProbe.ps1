#requires -Version 7.0
<###
.SYNOPSIS
Builds the evaluation-only, exact Berkeley 4.8.2 fixed-bias kernel.
.DESCRIPTION
Requires the pinned official archive and a pinned ngspice header checkout. No
foreign simulator analysis, solver, or integration implementation is linked.
All extracted source, compiler scratch and binaries remain in a fresh E: child.
The explicit -Provider flag builds the opaque DC-only library instead of the
one-shot probe; neither option connects the model to the product circuit engine.
###>
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Archive,
      [Parameter(Mandatory)][string]$HeaderCheckout,
      [Parameter(Mandatory)][string]$Output,
      [switch]$Coverage,
      [switch]$Provider)
$ErrorActionPreference='Stop'
foreach($p in @($HeaderCheckout,(Split-Path -Parent $Output))){if(!(Test-Path -LiteralPath $p -PathType Container)){throw "Missing directory: $p"}}
if(Test-Path -LiteralPath $Output){throw 'Preserve existing output; select a fresh child'}
$root=if($env:CODEX_ARTIFACT_ROOT){[IO.Path]::GetFullPath($env:CODEX_ARTIFACT_ROOT)}else{'E:\Artifacts'}
$full=[IO.Path]::GetFullPath($Output)
if(!$full.StartsWith($root.TrimEnd('\','/')+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){throw 'Output must be a child of the artifact root'}
if((Get-FileHash -LiteralPath $Archive -Algorithm SHA256).Hash -ne '04878dcfa5ef22ce50798011cc76d31aa97bcbaaab1e8c52dc1cc5078fe872c2'){throw 'Official archive hash differs'}
$pin=(& git -C $HeaderCheckout rev-parse HEAD).Trim()
if($LASTEXITCODE -ne 0 -or $pin -ne 'e8285746c73a8229cf922487c8ccfcf6bea61bce'){throw 'Header checkout pin differs'}
if(& git -C $HeaderCheckout status --porcelain -- src/include/ngspice){throw 'Header checkout has modified headers'}
$repository=Split-Path -Parent $PSScriptRoot
$source=Join-Path $repository 'evaluation/Bsim482.Kernel'
if(!(Test-Path -LiteralPath $source -PathType Container)){throw 'Missing owned facade source'}
New-Item -ItemType Directory -Path $full|Out-Null
$temp=Join-Path $full 'tmp';New-Item -ItemType Directory -Path $temp|Out-Null
$previousTemp=$env:TEMP;$previousTmp=$env:TMP
try {
 $env:TEMP=$temp;$env:TMP=$temp
 & tar -xf $Archive -C $full './code' './LICENSE.txt' './NOTICE.txt'
 if($LASTEXITCODE -ne 0){throw 'Archive extraction failed'}
 Copy-Item -LiteralPath (Join-Path $source 'kernel_probe.c') -Destination (Join-Path $full 'code/kernel_probe.c')
 if($Provider){foreach($file in @('provider.c','provider.h')){Copy-Item -LiteralPath (Join-Path $source $file) -Destination (Join-Path $full "code/$file")}}
 Copy-Item -LiteralPath (Join-Path $source 'include') -Destination (Join-Path $full 'include') -Recurse
 . (Join-Path $PSScriptRoot 'HostTools.ps1');Import-SpiceMsvc
 $compiler='cl.exe';$flags=@('/nologo','/O2','/D_CRT_SECURE_NO_WARNINGS')
 if($Coverage){$compiler='C:/Program Files/LLVM/bin/clang-cl.exe';if(!(Test-Path -LiteralPath $compiler -PathType Leaf)){throw 'LLVM coverage compiler unavailable'};$flags+=@('/clang:-fprofile-instr-generate','/clang:-fcoverage-mapping','/clang:-Wno-implicit-function-declaration','/clang:-Wno-deprecated-non-prototype')}
 $files=@('b4set.c','b4temp.c','b4ld.c','b4geo.c','b4check.c','b4mpar.c','b4par.c','b4.c','b4acld.c','devsup.c','kernel_probe.c')
 $binary='kernel_probe.exe'
 if($Provider){$files=@('b4set.c','b4temp.c','b4ld.c','b4geo.c','b4check.c','b4mpar.c','b4par.c','b4.c','devsup.c','provider.c');$flags+='/LD';$binary='spice_bsim482.dll'}
 Push-Location (Join-Path $full 'code')
 try {
  & $compiler @flags "/I$full/include" "/I$HeaderCheckout/src/include" "/I$HeaderCheckout/src/include/ngspice" @files "/Fe:$binary" *> (Join-Path $full 'compile.log')
  if($LASTEXITCODE -ne 0){throw "Kernel compile failed; see $full/compile.log"}
  & dumpbin /nologo /imports $binary > (Join-Path $full 'imports.txt')
 }finally{Pop-Location}
 $inputs=@($files|ForEach-Object{@{path=$_;sha256=(Get-FileHash -LiteralPath (Join-Path $full "code/$_")).Hash.ToLowerInvariant()}})
 if($Provider){$inputs+=@{path='provider.h';sha256=(Get-FileHash -LiteralPath (Join-Path $full 'code/provider.h')).Hash.ToLowerInvariant()}}
 $ownedHeaders=@(Get-ChildItem -LiteralPath (Join-Path $full 'include') -Recurse -File|ForEach-Object{@{path=[IO.Path]::GetRelativePath($full,$_.FullName);sha256=(Get-FileHash -LiteralPath $_.FullName).Hash.ToLowerInvariant()}})
 $resolvedCompiler=(Get-Command $compiler -ErrorAction Stop).Source
 @{scope='evaluation-only fixed-bias model kernel';provider=[bool]$Provider;archive_sha256=(Get-FileHash -LiteralPath $Archive).Hash.ToLowerInvariant();headers_commit=$pin;compiler=$resolvedCompiler;compiler_file_version=(Get-Item -LiteralPath $resolvedCompiler).VersionInfo.FileVersion;flags=$flags;coverage_instrumented=[bool]$Coverage;inputs=$inputs;owned_headers=$ownedHeaders;executable_sha256=(Get-FileHash -LiteralPath (Join-Path $full "code/$binary")).Hash.ToLowerInvariant()}|ConvertTo-Json -Depth 6|Set-Content -LiteralPath (Join-Path $full 'build-manifest.json')
 Join-Path $full "code/$binary"
}finally{$env:TEMP=$previousTemp;$env:TMP=$previousTmp}
