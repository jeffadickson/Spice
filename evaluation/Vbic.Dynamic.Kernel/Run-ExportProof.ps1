#requires -Version 7.0
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Repository,[Parameter(Mandatory)][string]$SourceCheckout,[Parameter(Mandatory)][string]$Output,[switch]$Coverage)
$ErrorActionPreference='Stop'
foreach($dir in @($Repository,$SourceCheckout,(Split-Path $Output -Parent))){if(!(Test-Path -LiteralPath $dir -PathType Container)){throw "Missing directory: $dir"}}
$root=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
if(!(Test-Path -LiteralPath $root -PathType Container)){throw 'Artifact root missing'}
$Output=[IO.Path]::GetFullPath($Output);$prefix=[IO.Path]::GetFullPath($root).TrimEnd('\','/')+[IO.Path]::DirectorySeparatorChar
if(!$Output.StartsWith($prefix,[StringComparison]::OrdinalIgnoreCase)-or(Test-Path -LiteralPath $Output)){throw 'Fresh output beneath artifact root required'}
function Inventory([string]$Path){if(!(Test-Path -LiteralPath $Path -PathType Container)){throw "Input root missing: $Path"};@(Get-ChildItem -LiteralPath $Path -File -Recurse -Force|Sort-Object FullName|ForEach-Object {[ordered]@{relative=[IO.Path]::GetRelativePath($Path,$_.FullName).Replace('\','/');sha256=(Get-FileHash -LiteralPath $_.FullName).Hash.ToLowerInvariant()}})}
function FileRecords([string[]]$Paths){@($Paths|ForEach-Object {if(!(Test-Path -LiteralPath $_ -PathType Leaf)){throw "Input missing: $_"};[ordered]@{path=$_;sha256=(Get-FileHash -LiteralPath $_).Hash.ToLowerInvariant()}})}
function EqualRecords($a,$b){(ConvertTo-Json -InputObject @($a) -Depth 6 -Compress)-ceq(ConvertTo-Json -InputObject @($b) -Depth 6 -Compress)}
New-Item -ItemType Directory -Path $Output|Out-Null
foreach($name in @('tmp','code','logs')){New-Item -ItemType Directory -Path (Join-Path $Output $name)|Out-Null}
$saved=@{TEMP=$env:TEMP;TMP=$env:TMP;LLVM_PROFILE_FILE=$env:LLVM_PROFILE_FILE}
try{
 $env:TEMP=Join-Path $Output 'tmp';$env:TMP=$env:TEMP
 $builder=Join-Path $Repository 'scripts/Build-VbicProvider.ps1';$hostTools=Join-Path $Repository 'scripts/HostTools.ps1'
 $compatRoot=Join-Path $Repository 'evaluation/Bsim482.Kernel/include';$upRoot=Join-Path $SourceCheckout 'src/include'
 $sources=@((Join-Path $PSScriptRoot 'provider_qc.c'),(Join-Path $PSScriptRoot 'provider_qc.h'),(Join-Path $PSScriptRoot 'export_contracts.c'),(Join-Path $Repository 'evaluation/Vbic.Dynamic.Kernel/dynamic.c'),(Join-Path $Repository 'evaluation/Vbic.Kernel/provider.c'),(Join-Path $Repository 'evaluation/Vbic.Kernel/provider.h'),(Join-Path $Repository 'evaluation/Vbic.Kernel/ngspice_glue.c'),$builder,$hostTools,$PSCommandPath)
 $before=FileRecords $sources;$compatBefore=Inventory $compatRoot;$upBefore=Inventory $upRoot
 $native=Join-Path $Output 'legacy';$legacy=& $builder -SourceCheckout $SourceCheckout -Output $native
 if($LASTEXITCODE){throw 'Legacy provider build failed'}
 $code=Join-Path $Output 'code';$models=@('vbicsetup.c','vbictemp.c','vbicload.c','vbicmpar.c','vbicparam.c','vbic.c','vbicacld.c','vbicpzld.c')
 foreach($f in @('vbicsetup.c','vbictemp.c','vbicload.c','vbicmpar.c','vbicparam.c','vbic.c','vbicdefs.h','vbicext.h','vbicitf.h','devsup.c','provider.c','provider.h','ngspice_glue.c')){Copy-Item -LiteralPath (Join-Path $native "code/$f") -Destination $code}
 foreach($f in @('vbicacld.c','vbicpzld.c')){Copy-Item -LiteralPath (Join-Path $SourceCheckout "src/spicelib/devices/vbic/$f") -Destination $code}
 foreach($f in @('provider_qc.c','provider_qc.h','export_contracts.c')){Copy-Item -LiteralPath (Join-Path $PSScriptRoot $f) -Destination $code}
 Copy-Item -LiteralPath (Join-Path $Repository 'evaluation/Vbic.Dynamic.Kernel/dynamic.c') -Destination $code
 $stagedBefore=Inventory (Join-Path $native 'include')
 . $hostTools;Import-SpiceMsvc
 $compiler=(Get-Command cl.exe -ErrorAction Stop).Source;$flags=@('/nologo','/O2','/Oi','/fp:precise','/D_CRT_SECURE_NO_WARNINGS','/DSPICE_NGSPICE_VBIC')
 if($Coverage){$llvm=Join-Path $env:ProgramFiles 'LLVM/bin';$compiler=Join-Path $llvm 'clang-cl.exe';foreach($t in @('clang-cl.exe','llvm-profdata.exe','llvm-cov.exe')){if(!(Test-Path -LiteralPath (Join-Path $llvm $t) -PathType Leaf)){throw 'Existing LLVM required'}};$flags+=@('/clang:-fprofile-instr-generate','/clang:-fcoverage-mapping','/clang:-fprofile-update=atomic');$env:LLVM_PROFILE_FILE=Join-Path $Output 'proof-%m-%p.profraw'}else{Remove-Item Env:LLVM_PROFILE_FILE -ErrorAction SilentlyContinue}
 $includes=@("/I$native/include","/I$SourceCheckout/src/include","/I$SourceCheckout/src/include/ngspice")
 $dll=Join-Path $code 'spice_vbic_qc_v1.dll';$exe=Join-Path $code 'export_contracts.exe'
 Push-Location -LiteralPath $code
 try{
  & $compiler @flags @includes /LD @models devsup.c ngspice_glue.c provider_qc.c "/Fe:$dll" *> (Join-Path $Output 'dll-build.log');if($LASTEXITCODE){Get-Content -LiteralPath (Join-Path $Output 'dll-build.log') -Tail 12;throw 'QC module build failed'}
  & $compiler @flags @includes @models devsup.c ngspice_glue.c export_contracts.c "/Fe:$exe" *> (Join-Path $Output 'contracts-build.log');if($LASTEXITCODE){Get-Content -LiteralPath (Join-Path $Output 'contracts-build.log') -Tail 12;throw 'Export contract executable build failed'}
 }finally{Pop-Location}
 & $exe $legacy $dll (Join-Path $Output 'logs') *> (Join-Path $Output 'results.txt');$testExit=$LASTEXITCODE
 $after=FileRecords $sources;$compatAfter=Inventory $compatRoot;$upAfter=Inventory $upRoot;$stagedAfter=Inventory (Join-Path $native 'include')
 $valid=(EqualRecords $before $after)-and(EqualRecords $compatBefore $compatAfter)-and(EqualRecords $upBefore $upAfter)-and(EqualRecords $stagedBefore $stagedAfter)-and(EqualRecords $compatBefore $stagedBefore)
 $nativeFiles=@($models+@('devsup.c','vbicdefs.h','vbicext.h','vbicitf.h')|ForEach-Object {[ordered]@{file=$_;sha256=(Get-FileHash -LiteralPath (Join-Path $code $_)).Hash.ToLowerInvariant()}})
 $manifest=[ordered]@{schema_version=1;scope='E-only optional exported QC capability; no Rust/runtime/original gain';source_correspondence_valid=$valid;source_before=$before;source_after=$after;conservative_include_before=@{upstream=$upBefore;compatibility=$compatBefore;staged=$stagedBefore};conservative_include_after=@{upstream=$upAfter;compatibility=$compatAfter;staged=$stagedAfter};header_scope='potential include membership/hash, not compiler actual-use or SDK trace';native_pin='e8285746c73a8229cf922487c8ccfcf6bea61bce';native_files=$nativeFiles;compiler=$compiler;compiler_sha256=(Get-FileHash -LiteralPath $compiler).Hash.ToLowerInvariant();flags=$flags;legacy_dll=$legacy;legacy_sha256=(Get-FileHash -LiteralPath $legacy).Hash.ToLowerInvariant();qc_dll=$dll;qc_sha256=(Get-FileHash -LiteralPath $dll).Hash.ToLowerInvariant();executable=$exe;executable_sha256=(Get-FileHash -LiteralPath $exe).Hash.ToLowerInvariant();test_exit=$testExit;summary=(Select-String -LiteralPath (Join-Path $Output 'results.txt') -Pattern '^SUMMARY').Line;coverage=[bool]$Coverage;limitations=@('Caller-wide serialization required','AMBIENT thermal clamp, not disabled selfheat flag','No production integration/AC/transient/noise/PZ roots or original gain','No Linux qualification')}
 if($Coverage){$raw=@(Get-ChildItem -LiteralPath $Output -Filter '*.profraw' -File|ForEach-Object FullName);$coverageProfile=Join-Path $Output 'coverage.profdata';& (Join-Path $llvm 'llvm-profdata.exe') merge -sparse @raw -o $coverageProfile;if($LASTEXITCODE){throw 'Profile merge failed'};& (Join-Path $llvm 'llvm-cov.exe') report $exe "-object=$dll" "-instr-profile=$coverageProfile" *> (Join-Path $Output 'coverage-report.txt');if($LASTEXITCODE){throw 'Coverage report failed'};& (Join-Path $llvm 'llvm-cov.exe') export $exe "-object=$dll" "-instr-profile=$coverageProfile" *> (Join-Path $Output 'coverage-export.json');if($LASTEXITCODE){throw 'Coverage export failed'}}
 $manifest|ConvertTo-Json -Depth 16|Set-Content -LiteralPath (Join-Path $Output 'manifest.json') -Encoding utf8
 Get-Content -LiteralPath (Join-Path $Output 'results.txt') -Tail 12;Write-Output (Join-Path $Output 'manifest.json')
 if(!$valid){throw 'Input/header/tool source correspondence failed'}
 if($testExit){throw 'Exported capability contracts failed'}
}finally{$env:TEMP=$saved.TEMP;$env:TMP=$saved.TMP;$env:LLVM_PROFILE_FILE=$saved.LLVM_PROFILE_FILE}
