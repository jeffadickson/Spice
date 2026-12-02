#requires -Version 7.0
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Repository,[Parameter(Mandatory)][string]$FinalRelease,[Parameter(Mandatory)][string]$ExpectedQcSha256,[Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
$root=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
foreach($dir in @($root,$Repository,$FinalRelease,(Split-Path $Output -Parent))){if(!(Test-Path -LiteralPath $dir -PathType Container)){throw "Missing existing directory: $dir"}}
$Output=[IO.Path]::GetFullPath($Output);$prefix=[IO.Path]::GetFullPath($root).TrimEnd('\','/')+[IO.Path]::DirectorySeparatorChar
if(!$Output.StartsWith($prefix,[StringComparison]::OrdinalIgnoreCase)-or(Test-Path -LiteralPath $Output)){throw 'Fresh output beneath artifact root required'}
$qc=Join-Path $FinalRelease 'spice_vbic_qc_v1.dll';if(!(Test-Path -LiteralPath $qc -PathType Leaf)-or(Get-FileHash -LiteralPath $qc).Hash-ne$ExpectedQcSha256){throw 'Final QC payload hash mismatch'}
$inputFiles=@((Join-Path $PSScriptRoot 'fixture-forward.c'),(Join-Path $PSScriptRoot 'capability_probe.c'),(Join-Path $FinalRelease 'provider_qc.h'),(Join-Path $Repository 'evaluation/Vbic.Kernel/provider.h'),(Join-Path $Repository 'scripts/HostTools.ps1'),$PSCommandPath)
$before=@($inputFiles|ForEach-Object {if(!(Test-Path -LiteralPath $_ -PathType Leaf)){throw "Missing input: $_"};@{path=$_;sha256=(Get-FileHash -LiteralPath $_).Hash.ToLowerInvariant()}})
New-Item -ItemType Directory -Path $Output|Out-Null
foreach($name in @('code','logs','tmp')){New-Item -ItemType Directory -Path (Join-Path $Output $name)|Out-Null}
$code=Join-Path $Output 'code';foreach($f in @('fixture-forward.c','capability_probe.c')){Copy-Item -LiteralPath (Join-Path $PSScriptRoot $f) -Destination $code}
foreach($f in @('spice_vbic_qc_v1.dll','spice_vbic_ngspice47.dll','provider_qc.h')){Copy-Item -LiteralPath (Join-Path $FinalRelease $f) -Destination $code}
Copy-Item -LiteralPath (Join-Path $Repository 'evaluation/Vbic.Kernel/provider.h') -Destination $code
$save=@{TEMP=$env:TEMP;TMP=$env:TMP}
try{
 $env:TEMP=Join-Path $Output 'tmp';$env:TMP=$env:TEMP;. (Join-Path $Repository 'scripts/HostTools.ps1');Import-SpiceMsvc
 $compiler=(Get-Command cl.exe -ErrorAction Stop).Source;Push-Location -LiteralPath $code
 try{
  foreach($kind in @('partial','wrong_version','wrong_info','info_error')){$number=switch($kind){'partial'{0}'wrong_version'{1}'wrong_info'{2}'info_error'{3}};& $compiler /nologo /O2 /LD /D_CRT_SECURE_NO_WARNINGS "/DFIXTURE_KIND=$number" fixture-forward.c "/Fe:$code/qc_$kind.dll" *> (Join-Path $Output "$kind-build.log");if($LASTEXITCODE){throw 'Malformed fixture build failed'}}
  & $compiler /nologo /O2 /D_CRT_SECURE_NO_WARNINGS capability_probe.c "/Fe:$code/capability_probe.exe" *> (Join-Path $Output 'probe-build.log');if($LASTEXITCODE){throw 'Capability probe build failed'}
 }finally{Pop-Location}
 $results=@();foreach($case in @(@('spice_vbic_ngspice47.dll','absent'),@('spice_vbic_qc_v1.dll','available'),@('qc_partial.dll','partial'),@('qc_wrong_version.dll','wrong_version'),@('qc_wrong_info.dll','invalid_info'),@('qc_info_error.dll','info_error'))){
  $module=Join-Path $code $case[0];$resultPath=Join-Path $Output ($case[1]+'-result.txt')
  & (Join-Path $code 'capability_probe.exe') $module $case[1] (Join-Path $Output ('logs/'+$case[1]+'.log')) *> $resultPath
  $status=$LASTEXITCODE;$results+=@{dll=$module;sha256=(Get-FileHash -LiteralPath $module).Hash.ToLowerInvariant();expected=$case[1];exit=$status;result=(Get-Content -LiteralPath $resultPath -Raw)}
  if($status){throw "Capability probe failed: $($case[1])"}
 }
 $after=@($inputFiles|ForEach-Object {@{path=$_;sha256=(Get-FileHash -LiteralPath $_).Hash.ToLowerInvariant()}})
 $valid=(ConvertTo-Json -InputObject $before -Depth 5 -Compress)-ceq(ConvertTo-Json -InputObject $after -Depth 5 -Compress)
 @{scope='Owned C forwarding fixtures; no context decoding and no foreign model code';source_correspondence_valid=$valid;source_before=$before;source_after=$after;forwarding_target=(Join-Path $code 'spice_vbic_qc_v1.dll');forwarding_target_sha256=(Get-FileHash -LiteralPath (Join-Path $code 'spice_vbic_qc_v1.dll')).Hash.ToLowerInvariant();required_target_sha256=$ExpectedQcSha256;compiler=$compiler;compiler_sha256=(Get-FileHash -LiteralPath $compiler).Hash.ToLowerInvariant();invariant='Every forwarded lifecycle/config/DC/QC entry uses ONE same sibling underlying module; separate process per selected fixture/OnceLock case';results=$results}|ConvertTo-Json -Depth 10|Set-Content -LiteralPath (Join-Path $Output 'fixture-manifest.json') -Encoding utf8
 if(!$valid){throw 'Fixture source correspondence failed'}
 $results|ForEach-Object {Write-Output $_.result};Write-Output (Join-Path $Output 'fixture-manifest.json')
}finally{$env:TEMP=$save.TEMP;$env:TMP=$save.TMP}
