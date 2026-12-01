#requires -Version 7.0
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Runner,[Parameter(Mandatory)][string]$Engine,
 [Parameter(Mandatory)][string]$Output,[string]$Corpus='',[string]$TestPath='')
$ErrorActionPreference='Stop'
if(!$TestPath){$TestPath=Join-Path $PSScriptRoot '../tests/RequestedAnalyticArchive.Tests.ps1'}
if(!(Test-Path -LiteralPath $TestPath -PathType Leaf)){throw 'Archive test specification missing'}
foreach($file in @($Runner,$Engine)){if(!(Test-Path -LiteralPath $file -PathType Leaf)){throw "Missing executable: $file"}}
$root=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
foreach($dir in @($root,(Split-Path $Output -Parent))){if(!(Test-Path -LiteralPath $dir -PathType Container)){throw "Missing directory: $dir"}}
$prefix=[IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetFullPath($root))+[IO.Path]::DirectorySeparatorChar
$comparison=if($IsWindows){[StringComparison]::OrdinalIgnoreCase}else{[StringComparison]::Ordinal}
if(![IO.Path]::GetFullPath($Output).StartsWith($prefix,$comparison)){throw 'Test output must stay under artifact root'}
if($Corpus -and !(Test-Path -LiteralPath $Corpus -PathType Container)){throw 'Corpus directory missing'}
if(Test-Path -LiteralPath $Output){throw 'Fresh test output required'}
New-Item -ItemType Directory -Path $Output|Out-Null
$saved=@{};$names=@('TEMP','TMP','SPICE_ARCHIVE_RUNNER','SPICE_ENGINE_EXE','SPICE_ARCHIVE_TEST_ROOT','SPICE_RSPICE_CORPUS')
foreach($name in $names){$saved[$name]=[Environment]::GetEnvironmentVariable($name,'Process')}
try {
 $env:TEMP=$Output;$env:TMP=$Output;$env:SPICE_ARCHIVE_RUNNER=[IO.Path]::GetFullPath($Runner)
 $env:SPICE_ENGINE_EXE=[IO.Path]::GetFullPath($Engine);$env:SPICE_ARCHIVE_TEST_ROOT=[IO.Path]::GetFullPath($Output);$env:SPICE_RSPICE_CORPUS=$Corpus
 Import-Module Pester -MinimumVersion 5.7.1
 $config=New-PesterConfiguration;$config.Run.Path=$TestPath
 $config.Run.PassThru=$true;$config.TestResult.Enabled=$true;$config.TestResult.OutputPath=Join-Path $Output 'pester.xml';$config.Output.Verbosity='Detailed'
 $result=Invoke-Pester -Configuration $config
 $result|Select-Object TotalCount,PassedCount,FailedCount,SkippedCount|ConvertTo-Json|Set-Content -LiteralPath (Join-Path $Output 'counts.json')
 if($result.FailedCount){throw 'Requested analytic archive checks failed'}
} finally {foreach($name in $names){[Environment]::SetEnvironmentVariable($name,$saved[$name],'Process')}}
