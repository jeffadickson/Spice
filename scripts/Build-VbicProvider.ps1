#requires -Version 7.0
[CmdletBinding()]
param([Parameter(Mandatory)][string]$SourceCheckout,[Parameter(Mandatory)][string]$Output,[switch]$Coverage)
# Model-only evaluation candidate: metadata, topology and fixed-bias DC stamps.
# No foreign analysis/Newton/integration/sparse solver is linked.
$ErrorActionPreference='Stop'
foreach($p in @($SourceCheckout,(Split-Path $Output -Parent))){if(!(Test-Path -LiteralPath $p -PathType Container)){throw "Missing directory: $p"}}
if(Test-Path -LiteralPath $Output){throw 'Fresh output required'}
$root=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
if(!(Test-Path -LiteralPath $root -PathType Container)){throw 'Artifact root missing'}
$full=[IO.Path]::GetFullPath($Output);$allowed=[IO.Path]::GetFullPath($root).TrimEnd('\','/')+[IO.Path]::DirectorySeparatorChar
if(!$full.StartsWith($allowed,[StringComparison]::OrdinalIgnoreCase)){throw 'Provider outputs must remain under artifact root'}
$pin=(& git -C $SourceCheckout rev-parse HEAD).Trim()
if($LASTEXITCODE-or$pin-ne'e8285746c73a8229cf922487c8ccfcf6bea61bce'){throw 'Unexpected ngspice model source pin'}
$relative='src/spicelib/devices/vbic'
if(& git -C $SourceCheckout status --porcelain -- $relative src/include/ngspice src/spicelib/devices/devsup.c COPYING){throw 'Pinned source inputs modified'}
$repo=Split-Path $PSScriptRoot -Parent;$owned=Join-Path $repo 'evaluation/Vbic.Kernel'
if(!(Test-Path -LiteralPath $owned -PathType Container)){throw 'Owned VBIC facade missing'}
$files=@('vbicsetup.c','vbictemp.c','vbicload.c','vbicmpar.c','vbicparam.c','vbic.c','vbicdefs.h','vbicext.h','vbicitf.h')
foreach($file in $files){if(!(Test-Path -LiteralPath "$SourceCheckout/$relative/$file" -PathType Leaf)){throw "Missing model source: $file"}}
New-Item -ItemType Directory -Path $full|Out-Null
$code=Join-Path $full 'code';$tmp=Join-Path $full 'tmp';$include=Join-Path $full 'include'
foreach($p in @($code,$tmp,$include)){New-Item -ItemType Directory -Path $p|Out-Null}
$original=@();foreach($file in $files){Copy-Item -LiteralPath "$SourceCheckout/$relative/$file" -Destination $code;$original+=@{path="$relative/$file";sha256=(Get-FileHash -LiteralPath "$SourceCheckout/$relative/$file").Hash.ToLowerInvariant()}}
Copy-Item -LiteralPath "$SourceCheckout/src/spicelib/devices/devsup.c" -Destination $code
Get-ChildItem -LiteralPath $owned -File|Copy-Item -Destination $code
$headers=Join-Path $repo 'evaluation/Bsim482.Kernel/include'
if(!(Test-Path -LiteralPath $headers -PathType Container)){throw 'Shared standalone model compatibility headers missing'}
Get-ChildItem -LiteralPath $headers|Copy-Item -Destination $include -Recurse
Copy-Item -LiteralPath "$SourceCheckout/COPYING" -Destination "$full/NGSPICE-COPYING.txt"
[IO.File]::WriteAllText("$full/SOURCE-NOTICE.txt",'Pinned ngspice47+ VBIC source '+$pin+'. Model files retain University of California/Colin McAndrew/Dietmar Warning notices and ngspice Modified BSD terms; see exact source headers and NGSPICE-COPYING.txt. Owned facade adapted from the existing BSIM4 model-only owner. No model equations modified. No foreign Newton, integration or circuit solver linked. Evaluation candidate, not simulator integration or redistribution qualification.')
$saved=@{TEMP=$env:TEMP;TMP=$env:TMP}
try {
 $env:TEMP=$tmp;$env:TMP=$tmp;. (Join-Path $PSScriptRoot 'HostTools.ps1');Import-SpiceMsvc
 $compiler=(Get-Command cl.exe).Source;$flags=@('/nologo','/O2','/Oi','/fp:precise','/D_CRT_SECURE_NO_WARNINGS','/DSPICE_NGSPICE_VBIC','/LD')
 if($Coverage){$compiler='C:/Program Files/LLVM/bin/clang-cl.exe';if(!(Test-Path -LiteralPath $compiler -PathType Leaf)){throw 'Coverage compiler missing'};$flags+=@('/clang:-fprofile-instr-generate','/clang:-fcoverage-mapping')}
 $compile=@($files|Where-Object {$_-like'*.c'})+@('devsup.c','provider.c','ngspice_glue.c')
 Push-Location -LiteralPath $code
 try {& $compiler @flags "/I$include" "/I$SourceCheckout/src/include" "/I$SourceCheckout/src/include/ngspice" @compile /Fe:spice_vbic_ngspice47.dll *> "$full/compile.log";if($LASTEXITCODE){throw "Model-only compile failed: $full/compile.log"}}
 finally{Pop-Location}
 @{source_checkout=[IO.Path]::GetFullPath($SourceCheckout);source_commit=$pin;original=$original;compiler=$compiler;compiler_sha256=(Get-FileHash $compiler).Hash.ToLowerInvariant();flags=$flags;coverage=[bool]$Coverage;provider_sha256=(Get-FileHash "$code/spice_vbic_ngspice47.dll").Hash.ToLowerInvariant();owned=@(Get-ChildItem -LiteralPath $owned -File|ForEach-Object {@{path=$_.Name;sha256=(Get-FileHash $_.FullName).Hash.ToLowerInvariant()}});scope='Model-only fixed-bias DC candidate; full internal electrical and excess-phase nodes; ambient thermal port; no simulator integration/AC/transient qualification'}|ConvertTo-Json -Depth 8|Set-Content -LiteralPath "$full/build-manifest.json"
 Join-Path $code 'spice_vbic_ngspice47.dll'
}finally{$env:TEMP=$saved.TEMP;$env:TMP=$saved.TMP}
