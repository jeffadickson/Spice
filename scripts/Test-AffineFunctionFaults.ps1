#requires -Version 7.0
[CmdletBinding()]
param([Parameter(Mandatory)][string]$PrivateRoot,[Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
$root=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
foreach($dir in @($root,$PrivateRoot,(Split-Path $Output -Parent))){if(!(Test-Path -LiteralPath $dir -PathType Container)){throw "Missing directory: $dir"}}
$prefix=[IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetFullPath($root))+[IO.Path]::DirectorySeparatorChar
foreach($path in @($PrivateRoot,$Output)){if(![IO.Path]::GetFullPath($path).StartsWith($prefix,[StringComparison]::OrdinalIgnoreCase)){throw 'Private mutation source and output must stay under artifact root'}}
if(Test-Path -LiteralPath $Output){throw 'Fresh output required'}
$source=Join-Path $PrivateRoot 'dotnet/Simulator.Syntax/AffineFunctionExpansion.cs'
$project=Join-Path $PrivateRoot 'dotnet/Simulator.Frontend.Tests/Simulator.Frontend.Tests.csproj'
foreach($file in @($source,$project)){if(!(Test-Path -LiteralPath $file -PathType Leaf)){throw "Missing file: $file"}}
# Explicit review-witness fault replays, not a general mutation engine.
# Stryker5 safe mode removes the macro owner after instrumentation errors.
$baseline=[IO.File]::ReadAllText($source);$hash=(Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash
$faults=@(
 @{Name='negated-numeric-binding';Before='callee[function.Arguments[i]]=Scalar(actual.Text,scope,bindings);';After='callee[function.Arguments[i]]=-Scalar(actual.Text,scope,bindings);'},
 @{Name='caller-function-namespace';Before='Render(Body(function),function.ScopeId,callee,calls+1,depth+1)';After='Render(Body(function),environment.ScopeId,callee,calls+1,depth+1)'},
 @{Name='runtime-like-formal-misclassified';Before='!formals.Contains(id.GetText())';After='true'}
)
New-Item -ItemType Directory -Path $Output|Out-Null
$rows=@();$savedTemp=$env:TEMP;$savedTmp=$env:TMP
try {
 $env:TEMP=$Output;$env:TMP=$Output
 foreach($fault in @(@{Name='baseline';Before=$null;After=$null})+$faults){
  $text=$baseline
  if($fault.Before){if(($baseline.Split([string[]]@($fault.Before),[StringSplitOptions]::None)).Length -ne 2){throw 'Fault target must occur exactly once'};$text=$baseline.Replace($fault.Before,$fault.After)}
  [IO.File]::WriteAllText($source,$text)
  $profile=Join-Path $Output $fault.Name;$log=Join-Path $Output ($fault.Name+'.log')
  # Unique supported artifact paths prevent stale mutant assemblies from qualifying.
  $grammarArgument='-p:GrammarOutput='+(Join-Path $profile 'grammar')
  dotnet test $project --artifacts-path $profile $grammarArgument --filter 'FullyQualifiedName~RuntimeFunctionTests' --results-directory (Join-Path $profile 'results') --blame-hang-timeout 120s *> $log
  $exit=$LASTEXITCODE;$content=Get-Content -LiteralPath $log -Raw
  $intended=$content.Contains('Failed Simulator.Frontend.Tests.RuntimeFunctionTests.')
  $valid=if($fault.Before){$exit -ne 0 -and $intended}else{$exit -eq 0 -and $content.Contains('Passed!')}
  $rows+=@{name=$fault.Name;exit=$exit;expected_contract_outcome=$valid;intended_test_failure=$intended;source_sha256=(Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash.ToLower();log=$log;artifact_profile=$profile}
  if(!$valid){throw "Unavailable or unexpected fault result: $($fault.Name)"}
 }
} finally {
 [IO.File]::WriteAllText($source,$baseline);$env:TEMP=$savedTemp;$env:TMP=$savedTmp
 [ordered]@{method='Three named macro-contract fault replays; not a Stryker score';source_restored=((Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash -eq $hash);baseline_sha256=$hash.ToLower();rows=$rows;limitations=@('Finite named binding/namespace faults, not general mutation coverage.','Normal qualification/source/main were never mutated.')}|ConvertTo-Json -Depth 7|Set-Content -LiteralPath (Join-Path $Output 'summary.json')
}
