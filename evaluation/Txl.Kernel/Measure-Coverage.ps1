#requires -Version 7.0
param([Parameter(Mandatory)][string]$FrozenBuild,[Parameter(Mandatory)][string]$HostCheckout,[Parameter(Mandatory)][string]$Output,[Parameter(Mandatory)][string]$BaselineModule,[Parameter(Mandatory)][string]$SourceCheckout,[string]$LlvmDirectory=(Join-Path $env:ProgramFiles "LLVM/bin"))
$ErrorActionPreference='Stop'
foreach($directory in @($SourceCheckout)){if(!(Test-Path -LiteralPath $directory -PathType Container)){throw "Missing $directory"}}
if(!(Test-Path -LiteralPath $BaselineModule -PathType Leaf)){throw 'Missing baseline module'}
$artifactRoot=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
if(!(Test-Path -LiteralPath $artifactRoot -PathType Container)){throw 'Missing artifact root'}
if(![IO.Path]::GetFullPath($Output).StartsWith([IO.Path]::GetFullPath($artifactRoot).TrimEnd('\','/')+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){throw 'Output outside artifact root'}
foreach($d in @($FrozenBuild,$HostCheckout,(Split-Path -Parent $Output))){if(!(Test-Path -LiteralPath $d -PathType Container)){throw "Missing $d"}}
if((& git -C $SourceCheckout rev-parse HEAD).Trim()-ne'e8285746c73a8229cf922487c8ccfcf6bea61bce'){throw 'Coverage native source pin mismatch'}
if(& git -C $SourceCheckout status --porcelain -- src/spicelib/devices/txl src/include/ngspice COPYING){throw 'Coverage native inputs modified'}
$qualified=Get-Content -LiteralPath (Join-Path $FrozenBuild 'manifest.json') -Raw|ConvertFrom-Json
foreach($item in (@($qualified.inputs)+@($qualified.owned))){$file=Join-Path $FrozenBuild "code/$($item.path)";if(!(Test-Path -LiteralPath $file -PathType Leaf)-or(Get-FileHash -LiteralPath $file).Hash-ne$item.sha256){throw 'Frozen compiled source no longer matches manifest'}}
if(Test-Path -LiteralPath $Output){throw 'Fresh coverage output required'}
$llvm=$LlvmDirectory;foreach($tool in @('clang-cl','llvm-profdata','llvm-cov')){if(!(Test-Path -LiteralPath (Join-Path $llvm "$tool.exe") -PathType Leaf)){throw 'Existing LLVM missing'}}
New-Item -ItemType Directory -Path $Output|Out-Null
Copy-Item -LiteralPath (Join-Path $FrozenBuild 'code') -Destination (Join-Path $Output 'code') -Recurse
. (Join-Path $HostCheckout 'scripts/HostTools.ps1');Import-SpiceMsvc
Push-Location -LiteralPath (Join-Path $Output 'code')
try{
 $flags=@('/nologo','/std:c11','/O2','/W3','/D_CRT_SECURE_NO_WARNINGS','/clang:-fprofile-instr-generate','/clang:-fcoverage-mapping',"/I$FrozenBuild/include","/I$SourceCheckout/src/include")
 & (Join-Path $llvm 'clang-cl.exe') @flags /LD facade.c /Fe:spice_txl_experiment.dll *> (Join-Path $Output 'dll-compile.log');if($LASTEXITCODE){throw 'LLVM DLL compile'}
 & (Join-Path $llvm 'clang-cl.exe') @flags /DTXL_ENABLE_PROOF_HOOKS /LD facade.c /Fe:spice_txl_proof.dll *> (Join-Path $Output 'proof-dll-compile.log');if($LASTEXITCODE){throw 'LLVM hook DLL compile'}
 & (Join-Path $llvm 'clang-cl.exe') @flags proof.c /Fe:proof.exe *> (Join-Path $Output 'proof-compile.log');if($LASTEXITCODE){throw 'LLVM proof compile'}
}finally{Pop-Location}
$si=[Diagnostics.ProcessStartInfo]::new((Join-Path $Output 'code/proof.exe'));$si.ArgumentList.Add((Join-Path $Output 'code/spice_txl_experiment.dll'));$si.ArgumentList.Add((Join-Path $Output 'code/spice_txl_proof.dll'));$si.ArgumentList.Add($BaselineModule);$si.Environment['LLVM_PROFILE_FILE']=Join-Path $Output 'proof-%m-%p.profraw';$si.UseShellExecute=$false;$si.CreateNoWindow=$true;$si.RedirectStandardOutput=$true;$si.RedirectStandardError=$true;$w=[Diagnostics.Stopwatch]::StartNew();$pr=[Diagnostics.Process]::Start($si);$o=$pr.StandardOutput.ReadToEndAsync();$e=$pr.StandardError.ReadToEndAsync()
try{$to=!$pr.WaitForExit(30000);if($to){$pr.Kill($true);$pr.WaitForExit()};$o.GetAwaiter().GetResult()|Set-Content -LiteralPath (Join-Path $Output 'stdout.log');$e.GetAwaiter().GetResult()|Set-Content -LiteralPath (Join-Path $Output 'stderr.log');@{pid=$pr.Id;exit=$pr.ExitCode;timeout=$to;seconds=$w.Elapsed.TotalSeconds}|ConvertTo-Json|Set-Content -LiteralPath (Join-Path $Output 'exit.json');if($to-or$pr.ExitCode){throw 'LLVM proof failed'}}finally{if(!$pr.HasExited){$pr.Kill($true);$pr.WaitForExit()};$pr.Dispose()}
$profiles=@(Get-ChildItem -LiteralPath $Output -Filter '*.profraw'|ForEach-Object{$_.FullName})
& (Join-Path $llvm 'llvm-profdata.exe') merge -sparse @profiles -o (Join-Path $Output 'coverage.profdata');if($LASTEXITCODE){throw 'profile merge'}
$exe=Join-Path $Output 'code/proof.exe';$dll=Join-Path $Output 'code/spice_txl_experiment.dll';$coverageProfile=Join-Path $Output 'coverage.profdata'
& (Join-Path $llvm 'llvm-cov.exe') report $exe -object $dll "-instr-profile=$coverageProfile" *> (Join-Path $Output 'report.txt');if($LASTEXITCODE){throw 'cov report'}
& (Join-Path $llvm 'llvm-cov.exe') export $exe -object $dll "-instr-profile=$coverageProfile" > (Join-Path $Output 'coverage.json');if($LASTEXITCODE){throw 'cov export'}

foreach($name in @('spice_txl_experiment','spice_txl_proof')){
 $object=Join-Path $Output "code/$name.dll"
 & (Join-Path $llvm 'llvm-cov.exe') report $object "-instr-profile=$coverageProfile" *> (Join-Path $Output "$name-report.txt");if($LASTEXITCODE){throw 'DLL scope report'}
 & (Join-Path $llvm 'llvm-cov.exe') export $object "-instr-profile=$coverageProfile" > (Join-Path $Output "$name-coverage.json");if($LASTEXITCODE){throw 'DLL scope export'}
}
# Common function names/hashes occur in both DLLs. Merging all modules cannot
# attribute their shared counters to production execution. Classify raw modules
# by their actual function inventory and report each against its OWN profile.
foreach($file in (Get-ChildItem -LiteralPath $Output -Filter '*.profraw')){
 $functions=@(& (Join-Path $llvm 'llvm-profdata.exe') show --all-functions $file.FullName);if($LASTEXITCODE){throw 'Profile inventory'}
 $scope=if($functions-match'txl_experiment_test_fault:'){'proof-hook'}elseif($functions-match'txl_experiment_catalog:'){'production'}else{'test-exe'}
 $functions|Set-Content -LiteralPath (Join-Path $Output "$scope-profile-functions.txt")
 if($scope-eq'test-exe'){continue}
 $one=Join-Path $Output "$scope-only.profdata"
 & (Join-Path $llvm 'llvm-profdata.exe') merge -sparse $file.FullName -o $one;if($LASTEXITCODE){throw 'Module merge'}
 $object=if($scope-eq'production'){Join-Path $Output 'code/spice_txl_experiment.dll'}else{Join-Path $Output 'code/spice_txl_proof.dll'}
 & (Join-Path $llvm 'llvm-cov.exe') report $object "-instr-profile=$one" *> (Join-Path $Output "$scope-only-report.txt");if($LASTEXITCODE){throw 'Module report'}
 & (Join-Path $llvm 'llvm-cov.exe') export $object "-instr-profile=$one" > (Join-Path $Output "$scope-only-coverage.json");if($LASTEXITCODE){throw 'Module export'}
}