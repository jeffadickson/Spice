#requires -Version 7.0
<# Builds the pinned BSD ngspice GummelPoon device equations as a model-only DC DLL. #>
[CmdletBinding()]
param([Parameter(Mandatory)][string]$SourceCheckout,
      [Parameter(Mandatory)][string]$Output,
      [switch]$Coverage,[Parameter(Mandatory)][string]$HostCheckout)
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
$relative='src/spicelib/devices/bjt'
if(& git -C $SourceCheckout status --porcelain -- $relative src/include/ngspice src/spicelib/devices/devsup.c COPYING){throw 'Pinned inputs are modified'}
$repo=$HostCheckout;$owned=$PSScriptRoot
if(!(Test-Path -LiteralPath $owned -PathType Container)){throw 'Owned facade unavailable'}
$files=@('bjtsetup.c','bjttemp.c','bjtload.c','bjtmpar.c','bjtparam.c','bjt.c','bjtdefs.h','bjtext.h')
foreach($name in $files){if(!(Test-Path -LiteralPath (Join-Path $SourceCheckout "$relative/$name") -PathType Leaf)){throw "Missing pinned input: $name"}}
New-Item -ItemType Directory -Path $full|Out-Null
$code=Join-Path $full 'code';$tmp=Join-Path $full 'tmp';New-Item -ItemType Directory -Path $code,$tmp|Out-Null
$original=@();foreach($name in $files){$inputPath=Join-Path $SourceCheckout "$relative/$name";Copy-Item -LiteralPath $inputPath -Destination (Join-Path $code $name);$original+=@{path="$relative/$name";sha256=(Get-FileHash -LiteralPath $inputPath).Hash.ToLowerInvariant()}}
Copy-Item -LiteralPath (Join-Path $SourceCheckout 'src/spicelib/devices/devsup.c') -Destination (Join-Path $code 'devsup.c')
$original+=@{path='src/spicelib/devices/devsup.c';sha256=(Get-FileHash -LiteralPath (Join-Path $SourceCheckout 'src/spicelib/devices/devsup.c')).Hash.ToLowerInvariant()}
Copy-Item -LiteralPath (Join-Path $SourceCheckout 'COPYING') -Destination (Join-Path $full 'NGSPICE-COPYING.txt')
Copy-Item -LiteralPath (Join-Path $repo 'evaluation/Bsim482.Kernel/include') -Destination (Join-Path $full 'include') -Recurse
foreach($name in @('provider.c','provider.h','ngspice_glue.c')){Copy-Item -LiteralPath (Join-Path $owned $name) -Destination (Join-Path $code $name)}
[IO.File]::WriteAllText((Join-Path $full 'SOURCE-NOTICE.txt'),'GummelPoon: Copyright 1990 Regents of the University of California. Original notices retained in every copied source. ngspice default Modified BSD terms from pinned COPYING retained as NGSPICE-COPYING.txt. No RSpice code used; no model equations changed. Preserve source notices and license in source distributions; reproduce copyright, conditions and disclaimer in binary documentation.')
$oldTemp=$env:TEMP;$oldTmp=$env:TMP
try {
 $env:TEMP=$tmp;$env:TMP=$tmp;. (Join-Path $repo 'scripts/HostTools.ps1');Import-SpiceMsvc
 $compiler='cl.exe';$flags=@('/nologo','/O2','/W4','/D_CRT_SECURE_NO_WARNINGS','/DSPICE_NGSPICE_GP','/LD','/showIncludes')
 if($Coverage){$compiler='C:/Program Files/LLVM/bin/clang-cl.exe';if(!(Test-Path -LiteralPath $compiler -PathType Leaf)){throw 'Coverage compiler unavailable'};$flags+=@('/clang:-fprofile-instr-generate','/clang:-fcoverage-mapping')}
 $compile=@($files|Where-Object {$_ -like '*.c'})+@('devsup.c','provider.c','ngspice_glue.c')
 Push-Location -LiteralPath $code
 try{& $compiler @flags "/I$full/include" "/I$SourceCheckout/src/include" "/I$SourceCheckout/src/include/ngspice" @compile /Fe:spice_gp_ngspice47.dll *> (Join-Path $full 'compile.log');if($LASTEXITCODE){throw 'Pinned provider compile failed'}}finally{Pop-Location}
 $includes=@(Get-Content -LiteralPath (Join-Path $full 'compile.log')|ForEach-Object{if($_ -match '^Note: including file:\s*(.+)$'){[IO.Path]::GetFullPath($Matches[1].Trim(),$code)}}|Sort-Object -Unique)
 $includeHashes=@($includes|ForEach-Object{if(!(Test-Path -LiteralPath $_ -PathType Leaf)){throw "Missing actual include $_"};@{path=[IO.Path]::GetFullPath($_);sha256=(Get-FileHash -LiteralPath $_).Hash.ToLowerInvariant()}})
 $compiled=@(Get-ChildItem -LiteralPath $code -File|Where-Object Extension -In '.c','.h'|ForEach-Object {@{path=$_.Name;sha256=(Get-FileHash -LiteralPath $_.FullName).Hash.ToLowerInvariant()}})
 $ownedHeaders=@(Get-ChildItem -LiteralPath (Join-Path $full 'include') -Recurse -File|ForEach-Object {@{path=[IO.Path]::GetRelativePath($full,$_.FullName);sha256=(Get-FileHash -LiteralPath $_.FullName).Hash.ToLowerInvariant()}})
 $compilerPath=(Get-Command $compiler).Source
 [ordered]@{actual_includes=$includeHashes;owned_headers=$ownedHeaders;compiler_file_version=(Get-Item -LiteralPath $compilerPath).VersionInfo.FileVersion;compiler_sha256=(Get-FileHash -LiteralPath $compilerPath).Hash.ToLowerInvariant();lineage='ngspice47+ classic Gummel-Poon BJT DC';source_commit=$pin;original=$original;compiled=$compiled;flags=$flags;compiler=(Get-Command $compiler).Source;provider_sha256=(Get-FileHash -LiteralPath (Join-Path $code 'spice_gp_ngspice47.dll')).Hash.ToLowerInvariant();coverage=[bool]$Coverage;scope='model-only DC; no foreign circuit/analysis/Newton/integration solver';changes=@('Standalone full-node DC ownership and diagnostics; upstream equations unchanged','Native F reconstructed unchanged; true G restricted to effective constant base resistance; Q unavailable')}|ConvertTo-Json -Depth 8|Set-Content -LiteralPath (Join-Path $full 'build-manifest.json')
 Join-Path $code 'spice_gp_ngspice47.dll'
}finally{$env:TEMP=$oldTemp;$env:TMP=$oldTmp}
