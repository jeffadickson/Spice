#requires -Version 7.0
param(
 [Parameter(Mandatory)][string]$Repository,
 [Parameter(Mandatory)][string]$Output,
 [Parameter(Mandatory)][string]$Module,
 [Parameter(Mandatory)][string]$DiagnosticDirectory
)
# Standalone std-only owner instrumentation avoids instrumenting vendor solvers.
# Canonical LLVM file summaries are authoritative, not an annotated-counter subset.
$ErrorActionPreference='Stop'
if(!$IsWindows-or[IntPtr]::Size-ne8){throw 'Windows x64 qualification required'}
foreach($p in @($Repository,(Split-Path $Output -Parent),$DiagnosticDirectory)){if(!(Test-Path -LiteralPath $p -PathType Container)){throw "Missing directory: $p"}}
if(![IO.Path]::IsPathFullyQualified($Module)-or!(Test-Path -LiteralPath $Module -PathType Leaf)){throw 'Select an explicit trusted provider DLL'}
$artifact=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
if(!(Test-Path -LiteralPath $artifact -PathType Container)){throw 'Missing artifact root'}
$prefix=[IO.Path]::GetFullPath($artifact).TrimEnd('\','/')+[IO.Path]::DirectorySeparatorChar
if(![IO.Path]::GetFullPath($Output).StartsWith($prefix,[StringComparison]::OrdinalIgnoreCase)){throw 'Coverage output must be under artifact root'}
if(Test-Path -LiteralPath $Output){throw 'Fresh output required'}
$source=Join-Path $Repository 'native/bsim1-host/lib.rs';$test=Join-Path $Repository 'tests/bsim1_owner.rs'
foreach($p in @($source,$test)){if(!(Test-Path -LiteralPath $p -PathType Leaf)){throw $p}}
$before=@{};foreach($p in @($source,$test,$Module)){$before[$p]=(Get-FileHash -LiteralPath $p).Hash.ToLowerInvariant()}
New-Item -ItemType Directory -Path $Output|Out-Null
$saved=@{};foreach($name in @('SPICE_BSIM1_HOST','SPICE_BSIM1_LOG_ROOT','LLVM_PROFILE_FILE','TEMP','TMP')){$saved[$name]=[Environment]::GetEnvironmentVariable($name,'Process')}
try {
 $env:SPICE_BSIM1_HOST=$Module;$env:SPICE_BSIM1_LOG_ROOT=$DiagnosticDirectory
 $env:LLVM_PROFILE_FILE=Join-Path $Output '%m-%p.profraw';$env:TEMP=$Output;$env:TMP=$Output
 $rlib=Join-Path $Output 'libspice_bsim1_host.rlib';$binary=Join-Path $Output 'owner-tests.exe'
 & rustc --edition=2024 --crate-type=rlib --crate-name spice_bsim1_host -C instrument-coverage $source -o $rlib *> (Join-Path $Output 'build.log')
 if($LASTEXITCODE){throw 'Instrumented owner build failed'}
 & rustc --edition=2024 --test $test --extern "spice_bsim1_host=$rlib" -o $binary *> (Join-Path $Output 'test-build.log')
 if($LASTEXITCODE){throw 'Owner fixture build failed'}
 & $binary --include-ignored --test-threads=1 *> (Join-Path $Output 'test.log');if($LASTEXITCODE){throw 'Owner tests failed'}
 $sysroot=(& rustc --print sysroot).Trim();$llvm=Join-Path $sysroot 'lib/rustlib/x86_64-pc-windows-msvc/bin'
 foreach($tool in @('llvm-profdata.exe','llvm-cov.exe')){if(!(Test-Path -LiteralPath (Join-Path $llvm $tool) -PathType Leaf)){throw 'Matching LLVM tools missing'}}
 $profiles=@(Get-ChildItem -LiteralPath $Output -Filter '*.profraw' -File|ForEach-Object FullName)
 if(!$profiles.Count){throw 'No coverage profiles'}
 $merged=Join-Path $Output 'merged.profdata'
 & (Join-Path $llvm 'llvm-profdata.exe') merge -sparse @profiles -o $merged;if($LASTEXITCODE){throw 'Profile merge failed'}
 $json=& (Join-Path $llvm 'llvm-cov.exe') export $binary "-instr-profile=$merged" 2> (Join-Path $Output 'llvm.log')
 if($LASTEXITCODE){throw 'Canonical coverage export failed'}
 $text=$json-join"`n";[IO.File]::WriteAllText((Join-Path $Output 'raw.json'),$text)
 $doc=$text|ConvertFrom-Json
 $files=@($doc.data[0].files|Where-Object {[IO.Path]::GetFullPath($_.filename).Equals([IO.Path]::GetFullPath($source),[StringComparison]::OrdinalIgnoreCase)})
 if($files.Count-ne1-or$files[0].summary.lines.count-le0){throw 'Exact owner file coverage missing'}
 foreach($p in $before.Keys){if((Get-FileHash -LiteralPath $p).Hash.ToLowerInvariant()-ne$before[$p]){throw 'Qualification input changed'}}
 [ordered]@{status='measured';tool='rustc instrumented std-only rlib + matching LLVM canonical export';rustc=(& rustc --version);inputs=$before;lines=$files[0].summary.lines;branches=$null;scope='Production owner built without cfg(test), exercised by three explicit trusted-provider interface tests';limitations=@('Rust branch coverage unavailable.','Native C DLL is not instrumented by this run.','Other platforms, concurrent misuse and OOM not qualified.')}|ConvertTo-Json -Depth 7|Set-Content -LiteralPath (Join-Path $Output 'summary.json')
} finally {foreach($name in $saved.Keys){[Environment]::SetEnvironmentVariable($name,$saved[$name],'Process')}}
