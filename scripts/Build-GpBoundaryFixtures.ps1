#requires -Version 7.0
<# .SYNOPSIS
Builds/reuses the source-bound GP owner negative DLL fixtures, never a provider.
.DESCRIPTION
All outputs stay under CODEX_ARTIFACT_ROOT (default E:/Artifacts). Unknown,
incomplete, or modified cache entries refuse instead of being overwritten.
The ABI-only legacy stub establishes version rejection, not historical physics.
#>
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Repository,[Parameter(Mandatory)][string]$Cache)
$ErrorActionPreference='Stop'
function Hash([string]$Path){(Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()}
$artifact=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
foreach($p in @($Repository,$artifact,(Split-Path ([IO.Path]::GetFullPath($Cache)) -Parent))){if(!(Test-Path -LiteralPath $p -PathType Container)){throw "Missing directory: $p"}}
$cachePath=[IO.Path]::GetFullPath($Cache);$prefix=[IO.Path]::GetFullPath($artifact).TrimEnd('/','\')+[IO.Path]::DirectorySeparatorChar
if(!$cachePath.StartsWith($prefix,[StringComparison]::OrdinalIgnoreCase)){throw 'Fixture cache must be below artifact root'}
$inputs=@((Join-Path $Repository 'scripts/HostTools.ps1'),(Join-Path $Repository 'tests/gp_fixtures/BadAbi.c'),(Join-Path $Repository 'tests/gp_fixtures/Forward.c'),(Join-Path $Repository 'evaluation/GummelPoon.Kernel/provider.h'),(Join-Path $PSScriptRoot '../tests/gp_fixtures/LegacyAbiOnly.c'),$PSCommandPath)
foreach($p in $inputs){if(!(Test-Path -LiteralPath $p -PathType Leaf)){throw "Missing fixture input: $p"}}
# HostTools is process-local; restore all imported developer-shell state.
$saved=@{};Get-ChildItem Env:|ForEach-Object{$saved[$_.Name]=$_.Value}
try{
 if(!(Test-Path -LiteralPath $cachePath -PathType Container)){New-Item -ItemType Directory -Path $cachePath|Out-Null}
 $scratch=Join-Path $cachePath 'tmp';if(!(Test-Path -LiteralPath $scratch -PathType Container)){New-Item -ItemType Directory -Path $scratch|Out-Null};$env:TEMP=$scratch;$env:TMP=$scratch
 . $inputs[0];Import-SpiceMsvc
 $compiler=(Get-Command cl.exe -ErrorAction Stop).Source
 $flags=@('/nologo','/LD','/O2','/W4','/D_CRT_SECURE_NO_WARNINGS','/showIncludes')
 $bound=@($inputs|ForEach-Object{[ordered]@{path=[IO.Path]::GetFullPath($_);sha256=Hash $_}})
 $config=[ordered]@{format=1;inputs=$bound;compiler=$compiler;compiler_sha256=Hash $compiler;flags=$flags;cl_environment=$env:CL;trailing_cl_environment=$env:_CL_;include=$env:INCLUDE;lib=$env:LIB;libpath=$env:LIBPATH;variants=@('bad-abi','bad-profile:BAD_PROFILE','bad-intrinsic:BAD_INTRINSIC','legacy-abi-only:0x10000')}
 $encoded=[Text.Encoding]::UTF8.GetBytes(($config|ConvertTo-Json -Depth 8 -Compress));$key=[Convert]::ToHexStringLower([Security.Cryptography.SHA256]::HashData($encoded));$folder=Join-Path $cachePath $key;$manifest=Join-Path $folder 'fixtures.json'
 if(Test-Path -LiteralPath $folder){
  if(!(Test-Path -LiteralPath $manifest -PathType Leaf)){throw 'Incomplete/unknown fixture cache preserved; select a new cache root'}
  $prior=Get-Content -LiteralPath $manifest -Raw|ConvertFrom-Json
  if($prior.key-ne$key-or$prior.outputs.Count-ne4-or@($prior.outputs.name|Sort-Object -Unique).Count-ne4){throw 'Invalid fixture cache manifest'}
  foreach($item in $prior.outputs){if($item.name-notin@('bad-abi.dll','bad-profile.dll','bad-intrinsic.dll','legacy-abi-only.dll')-or!(Test-Path -LiteralPath (Join-Path $folder $item.name) -PathType Leaf)-or(Hash (Join-Path $folder $item.name))-ne$item.sha256){throw 'Changed fixture output preserved; select a new cache root'}}
  if(!$prior.headers.Count){throw 'Fixture header inventory missing'}
  foreach($header in $prior.headers){if(!(Test-Path -LiteralPath $header.path -PathType Leaf)-or(Hash $header.path)-ne$header.sha256){throw 'Changed captured compiler header preserved; select a new cache root'}}
  return [pscustomobject]@{Root=$folder;Manifest=$manifest;Reused=$true;Key=$key}
 }
 New-Item -ItemType Directory -Path $folder|Out-Null
 $header=Join-Path $Repository 'evaluation/GummelPoon.Kernel';$outputs=@();$env:VSLANG='1033'
 foreach($name in @('bad-abi','bad-profile','bad-intrinsic','legacy-abi-only')){
  $source=switch($name){'bad-abi'{$inputs[1]};'legacy-abi-only'{$inputs[4]};default{$inputs[2]}}
  [string[]]$defines=@(switch($name){'bad-profile'{'/DBAD_PROFILE'};'bad-intrinsic'{'/DBAD_INTRINSIC'}})
  $dll=Join-Path $folder ($name+'.dll');$object=Join-Path $folder ($name+'.obj')
  & $compiler @flags @defines "/I$header" $source "/Fo$object" "/Fe$dll" /link "/IMPLIB:$(Join-Path $folder ($name+'.lib'))" *> (Join-Path $folder ($name+'.log'))
  if($LASTEXITCODE-or!(Test-Path -LiteralPath $dll -PathType Leaf)){throw "Fixture build failed: $name"}
  $outputs+=@{name=$name+'.dll';sha256=Hash $dll}
 }
 foreach($entry in $bound){if((Hash $entry.path)-ne$entry.sha256){throw 'Fixture source changed during build'}}
 if((Hash $compiler)-ne$config.compiler_sha256){throw 'Compiler changed during build'}
 $headerPaths=@(Get-ChildItem -LiteralPath $folder -Filter '*.log' -File|ForEach-Object{Get-Content -LiteralPath $_.FullName|ForEach-Object{if($_ -match '^Note: including file:\s*(.+?)\s*$'){$Matches[1]}}}|Sort-Object -Unique)
 if(!$headerPaths.Count){throw 'No compiler include inventory captured'}
 $headers=@($headerPaths|ForEach-Object{@{path=$_;sha256=Hash $_}})
 [ordered]@{key=$key;headers=$headers;created_utc=[DateTimeOffset]::UtcNow;config=$config;outputs=$outputs;scope='Test-only malformed metadata and ABI-only legacy fixture; no historical temperature behavior claim'}|ConvertTo-Json -Depth 12|Set-Content -LiteralPath $manifest
 [pscustomobject]@{Root=$folder;Manifest=$manifest;Reused=$false;Key=$key}
}finally{
 Get-ChildItem Env:|Where-Object{!$saved.ContainsKey($_.Name)}|ForEach-Object{Remove-Item -LiteralPath ('Env:'+$_.Name) -ErrorAction SilentlyContinue}
 foreach($name in $saved.Keys){[Environment]::SetEnvironmentVariable($name,$saved[$name],'Process')}
}
