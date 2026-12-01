#requires -Version 7.0
[CmdletBinding()]
param([Parameter(Mandatory)][string]$PrivateRoot,[Parameter(Mandatory)][string]$Output,
 [Parameter(Mandatory)][string]$Engine,[Parameter(Mandatory)][string]$Corpus,[Parameter(Mandatory)][string]$AntlrJar)
$ErrorActionPreference='Stop'
$artifact=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
foreach($dir in @($artifact,$PrivateRoot,$Corpus,(Split-Path $Output -Parent))){if(!(Test-Path -LiteralPath $dir -PathType Container)){throw "Missing directory: $dir"}}
$prefix=[IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetFullPath($artifact))+[IO.Path]::DirectorySeparatorChar
$comparison=if($IsWindows){[StringComparison]::OrdinalIgnoreCase}else{[StringComparison]::Ordinal}
foreach($path in @($PrivateRoot,$Output)){if(![IO.Path]::GetFullPath($path).StartsWith($prefix,$comparison)){throw 'Private source/output must stay under artifact root'}}
if(Test-Path -LiteralPath $Output){throw 'Fresh replay output required'}
$source=Join-Path $PrivateRoot 'scripts/Run-RequestedDeck.cs'
foreach($file in @($source,$Engine,$AntlrJar)){if(!(Test-Path -LiteralPath $file -PathType Leaf)){throw "Missing file: $file"}}
$baseline=[IO.File]::ReadAllText($source);$hash=(Get-FileHash -LiteralPath $source).Hash
$needle='await Save(relative,result,CancellationToken.None);'
if($baseline.Split([string[]]@($needle),[StringSplitOptions]::None).Length -ne 2){throw 'Named fault must match exactly once'}
New-Item -ItemType Directory -Path $Output|Out-Null
$rows=@();$oldTemp=$env:TEMP;$oldTmp=$env:TMP
try {
 $env:TEMP=$Output;$env:TMP=$Output
 foreach($fault in @($false,$true)){
  $name=if($fault){'discard-analytic-result'}else{'baseline'}
  $text=if($fault){$baseline.Replace($needle,'// Named fault: discard the typed analytic result.')}else{$baseline}
  [IO.File]::WriteAllText($source,$text)
  $build=Join-Path $Output ($name+'-build');$grammar='-p:GrammarOutput='+(Join-Path $build 'grammar');$jar='-p:AntlrJar='+$AntlrJar
  dotnet build $source --artifacts-path $build $grammar $jar *> (Join-Path $Output ($name+'-build.log'))
  if($LASTEXITCODE){throw 'Fault compilation unavailable; not a detected fault'}
  $runner=Join-Path $build 'bin/Run-RequestedDeck.cs/debug/Run-RequestedDeck.dll'
  $cases=Join-Path $Output ($name+'-cases')
  & (Get-Command pwsh).Source -NoProfile -File (Join-Path $PSScriptRoot 'Test-RequestedAnalyticArchive.ps1') -Runner $runner -Engine $Engine -Output $cases -Corpus $Corpus *> (Join-Path $Output ($name+'.log'))
  $exit=$LASTEXITCODE;$counts=Get-Content -LiteralPath (Join-Path $cases 'counts.json') -Raw|ConvertFrom-Json
  $valid=if($fault){$exit -ne 0 -and $counts.FailedCount -gt 0}else{$exit -eq 0 -and $counts.FailedCount -eq 0 -and $counts.PassedCount -eq 5}
  $rows+=@{name=$name;exit=$exit;counts=$counts;expected_outcome=$valid;source_sha256=(Get-FileHash -LiteralPath $source).Hash.ToLowerInvariant();runner_sha256=(Get-FileHash -LiteralPath $runner).Hash.ToLowerInvariant()}
  if(!$valid){throw 'Named archival fault did not produce the expected outcome'}
 }
} finally {
 [IO.File]::WriteAllText($source,$baseline);$env:TEMP=$oldTemp;$env:TMP=$oldTmp
 @{method='One explicit lost-result replay, not a general mutation engine or Stryker score';source_restored=((Get-FileHash -LiteralPath $source).Hash -eq $hash);baseline_sha256=$hash.ToLowerInvariant();rows=$rows}|ConvertTo-Json -Depth 8|Set-Content -LiteralPath (Join-Path $Output 'summary.json')
}
