#requires -Version 7.0
<###
.SYNOPSIS
Replays two authored topology faults against the real DC ABI consumer.
.DESCRIPTION
This is bounded integration fault injection, not a maintained C mutation score.
Immutable baseline source/module hashes and pinned headers are checked first.
Each variant builds and executes in its own fresh E: artifact child.
###>
[CmdletBinding()]
param([Parameter(Mandatory)][string]$KernelBuild,[Parameter(Mandatory)][string]$TestAssembly,
      [Parameter(Mandatory)][string]$HeaderCheckout,[Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
foreach($p in @($KernelBuild,$HeaderCheckout,(Split-Path $Output -Parent))){if(!(Test-Path -LiteralPath $p -PathType Container)){throw "Missing directory: $p"}}
if(!(Test-Path -LiteralPath $TestAssembly -PathType Leaf)){throw 'Test assembly missing'}
if(Test-Path -LiteralPath $Output){throw 'Preserve existing results'}
$root=if($env:CODEX_ARTIFACT_ROOT){[IO.Path]::GetFullPath($env:CODEX_ARTIFACT_ROOT)}else{'E:\Artifacts'}
if(![IO.Path]::GetFullPath($Output).StartsWith($root.TrimEnd('\','/')+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Keep fault artifacts under artifact root'}
$manifest=Get-Content -LiteralPath (Join-Path $KernelBuild 'build-manifest.json') -Raw|ConvertFrom-Json
if(!$manifest.provider -or !$manifest.coverage_instrumented){throw 'Expected instrumented DC provider baseline'}
if((& git -C $HeaderCheckout rev-parse HEAD).Trim() -ne $manifest.headers_commit){throw 'Header pin differs'}
if(& git -C $HeaderCheckout status --porcelain -- src/include/ngspice){throw 'Headers modified'}
foreach($entry in $manifest.inputs){if([IO.Path]::GetFileName($entry.path) -ne $entry.path){throw 'Invalid input path'};if((Get-FileHash -LiteralPath (Join-Path $KernelBuild ('code/'+$entry.path))).Hash -ne $entry.sha256){throw 'Baseline source differs'}}
if((Get-FileHash -LiteralPath (Join-Path $KernelBuild 'code/spice_bsim482.dll')).Hash -ne $manifest.executable_sha256){throw 'Baseline module differs'}
$source=Get-Content -LiteralPath (Join-Path $KernelBuild 'code/provider.c') -Raw
$faults=@{
 truncated_topology=@{source=$source.Replace('nodes!=c->count||','');filter='Topology_preserves_every_series_gate_and_body_unknown';message='Expected:\s*3\s*Actual:\s*0'}
 collapsed_gate=@{source=$source.Replace('h=c->instance;type=c->model->BSIM4type;','h=c->instance;type=c->model->BSIM4type;c->bias[h->BSIM4gNodePrime]=c->bias[h->BSIM4gNodeExt];');filter='Full_internal_gate_Jacobian_matches_differences_without_history_leak';message='expected .* actual'}
}
New-Item -ItemType Directory -Path $Output|Out-Null
. (Join-Path $PSScriptRoot 'HostTools.ps1');Import-SpiceMsvc
$saved=@{};foreach($name in @('TEMP','TMP','LLVM_PROFILE_FILE','SPICE_BSIM482_PROVIDER')){$saved[$name]=[Environment]::GetEnvironmentVariable($name,'Process')}
$results=@()
try {
 foreach($name in @('truncated_topology','collapsed_gate')){
  $fault=$faults[$name];if($fault.source -eq $source){throw 'Fault made no change'}
  $dir=Join-Path $Output $name;New-Item -ItemType Directory -Path $dir|Out-Null
  Set-Content -LiteralPath (Join-Path $dir provider_fault.c) -Value $fault.source
  $env:TEMP=$dir;$env:TMP=$dir;$env:LLVM_PROFILE_FILE=Join-Path $dir '%p.profraw'
  $models=@('b4set','b4temp','b4ld','b4geo','b4check','b4mpar','b4par','b4','devsup')|ForEach-Object{Join-Path $KernelBuild "code/$_.c"}
  Push-Location $dir
  try {
   & 'C:/Program Files/LLVM/bin/clang-cl.exe' /nologo /O2 /LD /D_CRT_SECURE_NO_WARNINGS /clang:-fprofile-instr-generate /clang:-fcoverage-mapping /clang:-Wno-implicit-function-declaration /clang:-Wno-deprecated-non-prototype "/I$KernelBuild/include" "/I$KernelBuild/code" "/I$HeaderCheckout/src/include" "/I$HeaderCheckout/src/include/ngspice" provider_fault.c @models /Fe:spice_bsim482_fault.dll *> compile.log
   if($LASTEXITCODE -ne 0){throw "Fault did not compile: $dir/compile.log"}
   $env:SPICE_BSIM482_PROVIDER=Join-Path $dir spice_bsim482_fault.dll
   & dotnet vstest $TestAssembly "/TestCaseFilter:FullyQualifiedName~$($fault.filter)" '/logger:trx' "/ResultsDirectory:$dir" *> tests.log
   $exit=$LASTEXITCODE;$trx=Get-ChildItem -LiteralPath $dir -Filter '*.trx'|Select-Object -First 1
   if(!$trx){throw 'Missing test result'}
   [xml]$report=Get-Content -LiteralPath $trx.FullName -Raw
   $failed=@($report.TestRun.Results.UnitTestResult|Where-Object outcome -eq Failed)
   if($exit -ne 1 -or $failed.Count -ne 1 -or $failed[0].Output.ErrorInfo.Message -notmatch $fault.message){throw "Unexpected fault outcome: $dir/tests.log"}
   $results+=@{name=$name;status='detected';failed_test=$failed[0].testName;message=$failed[0].Output.ErrorInfo.Message;source_sha256=(Get-FileHash -LiteralPath provider_fault.c).Hash.ToLowerInvariant();module_sha256=(Get-FileHash -LiteralPath spice_bsim482_fault.dll).Hash.ToLowerInvariant()}
  }finally{Pop-Location}
 }
 @{method='two authored topology fault injections; not a maintained C mutation score';baseline_module_sha256=$manifest.executable_sha256;results=$results}|ConvertTo-Json -Depth 8|Set-Content -LiteralPath (Join-Path $Output summary.json)
}finally{foreach($entry in $saved.GetEnumerator()){[Environment]::SetEnvironmentVariable($entry.Key,$entry.Value,'Process')}}
