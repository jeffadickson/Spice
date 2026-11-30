#requires -Version 7.0
<###
.SYNOPSIS
Checks two authored history-initialization faults against the real kernel tests.
.DESCRIPTION
This is bounded fault injection, not a maintained mutation-tool score. Baseline
model sources are read only; variants, logs and profiles stay in fresh E: children.
###>
[CmdletBinding()]
param([Parameter(Mandatory)][string]$KernelBuild,[Parameter(Mandatory)][string]$TestAssembly,
      [Parameter(Mandatory)][string]$HeaderCheckout,[Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
foreach($p in @($KernelBuild,$HeaderCheckout,(Split-Path $Output -Parent))){if(!(Test-Path -LiteralPath $p -PathType Container)){throw "Missing directory: $p"}}
if(!(Test-Path -LiteralPath $TestAssembly -PathType Leaf)){throw 'Test assembly unavailable'}
if(Test-Path -LiteralPath $Output){throw 'Preserve existing fault results'}
$root=if($env:CODEX_ARTIFACT_ROOT){[IO.Path]::GetFullPath($env:CODEX_ARTIFACT_ROOT)}else{'E:\Artifacts'}
if(![IO.Path]::GetFullPath($Output).StartsWith($root.TrimEnd('\','/')+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Fault output must remain under artifact root'}
$source=Get-Content -LiteralPath (Join-Path $KernelBuild 'code/kernel_probe.c') -Raw
$manifest=Get-Content -LiteralPath (Join-Path $KernelBuild 'build-manifest.json') -Raw|ConvertFrom-Json
if(!$manifest.coverage_instrumented){throw 'This fault linker expects the LLVM-instrumented baseline'}
$headerPin=(& git -C $HeaderCheckout rev-parse HEAD).Trim()
if($LASTEXITCODE -ne 0 -or $headerPin -ne $manifest.headers_commit){throw 'Fault header checkout pin differs from baseline'}
if(& git -C $HeaderCheckout status --porcelain -- src/include/ngspice){throw 'Fault header checkout has modified headers'}
$owned=Join-Path (Split-Path $PSScriptRoot -Parent) 'evaluation/Bsim482.Kernel/kernel_probe.c'
# Source-control EOF cleanup may remove trailing blank lines without changing a
# compiled statement. Validate the entire remaining text, and retain exact hashes
# for the compiled baseline rather than rewriting its provenance.
if((Get-Content -LiteralPath $owned -Raw).TrimEnd() -cne $source.TrimEnd()){throw 'Baseline facade no longer matches owned source'}
foreach($inputFile in $manifest.inputs){
 if([IO.Path]::GetFileName($inputFile.path) -ne $inputFile.path){throw 'Invalid baseline source path'}
 if((Get-FileHash -LiteralPath (Join-Path $KernelBuild ('code/'+$inputFile.path))).Hash -ne $inputFile.sha256){throw 'Compiled baseline input hash differs'}
}
if((Get-FileHash -LiteralPath (Join-Path $KernelBuild 'code/kernel_probe.exe')).Hash -ne $manifest.executable_sha256){throw 'Compiled baseline executable hash differs'}
$start=$source.IndexOf('  /* Berkeley''s history voltages')
$stop=$source.IndexOf('  c.CKTmode=MODEDCOP',$start)
if($start -lt 0 -or $stop -le $start){throw 'History block was not found uniquely'}
$block=$source.Substring($start,$stop-$start)
$faults=@{polarity=$block.Replace('m->BSIM4type*','1.0*');reverse_body=$block.Replace('states[h->BSIM4vbd]=m->BSIM4type*(vb-vd);states[h->BSIM4vdbd]=m->BSIM4type*(vb-vd);','')}
New-Item -ItemType Directory -Path $Output|Out-Null
. (Join-Path $PSScriptRoot 'HostTools.ps1');Import-SpiceMsvc
$records=@();$oldKernel=$env:SPICE_BSIM482_KERNEL;$oldProfile=$env:LLVM_PROFILE_FILE;$oldTemp=$env:TEMP;$oldTmp=$env:TMP
try {
 foreach($name in @('polarity','reverse_body')){
  if($faults[$name] -eq $block){throw 'Fault made no source change'}
  $dir=Join-Path $Output $name;New-Item -ItemType Directory -Path $dir|Out-Null
  $variant=$source.Substring(0,$start)+$faults[$name]+$source.Substring($stop)
  Set-Content -LiteralPath (Join-Path $dir 'kernel_fault.c') -Value $variant
  $env:TEMP=$dir;$env:TMP=$dir;$env:LLVM_PROFILE_FILE=Join-Path $dir '%p.profraw'
  $modelSources=@('b4set','b4temp','b4ld','b4geo','b4check','b4mpar','b4par','b4','b4acld','devsup')|ForEach-Object{Join-Path $KernelBuild "code/$_.c"}
  Push-Location $dir
  try {
   & 'C:/Program Files/LLVM/bin/clang-cl.exe' /nologo /O2 /D_CRT_SECURE_NO_WARNINGS /clang:-fprofile-instr-generate /clang:-fcoverage-mapping /clang:-Wno-implicit-function-declaration /clang:-Wno-deprecated-non-prototype "/I$KernelBuild/include" "/I$KernelBuild/code" "/I$HeaderCheckout/src/include" "/I$HeaderCheckout/src/include/ngspice" kernel_fault.c @modelSources /Fe:kernel_fault.exe *> compile.log
   if($LASTEXITCODE -ne 0){throw "Fault compile failed: $dir/compile.log"}
   $env:SPICE_BSIM482_KERNEL=Join-Path $dir 'kernel_fault.exe'
   & dotnet vstest $TestAssembly '/TestCaseFilter:FullyQualifiedName~One_load_preserves_requested_reverse_and_polarity_bias' '/logger:trx' "/ResultsDirectory:$dir" *> tests.log
   $exit=$LASTEXITCODE
   $trx=Get-ChildItem -LiteralPath $dir -Filter '*.trx'|Select-Object -First 1
   if(!$trx){throw 'Missing native test evidence'}
   [xml]$report=Get-Content -LiteralPath $trx.FullName -Raw
   $failed=@($report.TestRun.Results.UnitTestResult|Where-Object outcome -eq Failed)
   $messages=@($failed|ForEach-Object{$_.Output.ErrorInfo.Message})
   if($exit -ne 1 -or $failed.Count -ne 1 -or @($messages|Where-Object {$_ -notmatch 'expected .* actual'}).Count -ne 0){throw "Fault failed for an unexpected reason: $dir/tests.log"}
   $records+=@{name=$name;status='detected';failed_tests=$failed.Count;messages=$messages;source_sha256=(Get-FileHash -LiteralPath 'kernel_fault.c').Hash.ToLowerInvariant();executable_sha256=(Get-FileHash -LiteralPath 'kernel_fault.exe').Hash.ToLowerInvariant()}
  }finally{Pop-Location}
 }
 @{method='two authored history faults; not cargo-mutants, Stryker or a general C mutation score';baseline_sha256=$manifest.executable_sha256;results=$records}|ConvertTo-Json -Depth 6|Set-Content -LiteralPath (Join-Path $Output 'summary.json')
}finally{$env:SPICE_BSIM482_KERNEL=$oldKernel;$env:LLVM_PROFILE_FILE=$oldProfile;$env:TEMP=$oldTemp;$env:TMP=$oldTmp}
