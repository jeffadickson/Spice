#requires -Version 7.0
[CmdletBinding()]
param(
    [string]$SourceCheckout,
    [string]$Output,
    [switch]$Coverage,
    [switch]$TestHeaderInventory
)
# Conservative include-directory census: all file memberships and bytes, including
# .inc/config files, not a claim about which headers the compiler actually used.
function Get-ProofHeaderInventory {
    param([Parameter(Mandatory)][string]$Root)
    if(!(Test-Path -LiteralPath $Root -PathType Container)){throw "Header root missing: $Root"}
    $links=@(Get-ChildItem -LiteralPath $Root -Directory -Recurse -Force | Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint })
    if($links.Count){throw 'Reparse-point include directories are outside this bounded census'}
    Get-ChildItem -LiteralPath $Root -File -Recurse -Force | Sort-Object FullName | ForEach-Object {
        [ordered]@{relative_path=[IO.Path]::GetRelativePath($Root,$_.FullName).Replace('\','/');sha256=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()}
    }
}
function Test-ProofInventoryEqual {
    param([AllowEmptyCollection()][object[]]$Before,[AllowEmptyCollection()][object[]]$After)
    (ConvertTo-Json -InputObject @($Before) -Depth 4 -Compress) -ceq (ConvertTo-Json -InputObject @($After) -Depth 4 -Compress)
}
function Get-ProofToolInventory {
    param([string[]]$Files)
    foreach($inputFile in $Files){
        if(!(Test-Path -LiteralPath $inputFile -PathType Leaf)){throw "Reused tool missing: $inputFile"}
        [ordered]@{path=$inputFile;sha256=(Get-FileHash -LiteralPath $inputFile -Algorithm SHA256).Hash.ToLowerInvariant()}
    }
}
# Evaluation-only model proof. Reuse the existing DC provider context/build;
# never compile a foreign Newton, integration, sparse-solver or analysis loop.
$ErrorActionPreference='Stop'
if(!$IsWindows){throw 'This evaluation helper is qualified on Windows x64 only'}
$repo=Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
if(!(Test-Path -LiteralPath $repo -PathType Container)){throw 'Checkout missing'}
if(!$SourceCheckout){$SourceCheckout=Join-Path (Split-Path $repo -Parent) 'ngspice-ngspice'}
if(!(Test-Path -LiteralPath $SourceCheckout -PathType Container)){throw 'Existing pinned ngspice checkout required'}
$SourceCheckout=[IO.Path]::GetFullPath($SourceCheckout)
$artifactRoot=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
if(!(Test-Path -LiteralPath $artifactRoot -PathType Container)){throw 'Existing artifact root required'}
$artifactRoot=[IO.Path]::GetFullPath($artifactRoot)
if(!$Output){$Output=Join-Path $artifactRoot ('Spice-vbic-dynamic-'+[DateTime]::UtcNow.ToString('yyyyMMddTHHmmssZ')+'-'+[Guid]::NewGuid().ToString('N').Substring(0,8))}
$Output=[IO.Path]::GetFullPath($Output)
$prefix=$artifactRoot.TrimEnd('\','/')+[IO.Path]::DirectorySeparatorChar
if(!$Output.StartsWith($prefix,[StringComparison]::OrdinalIgnoreCase)){throw 'Output must be beneath the artifact root'}
if(Test-Path -LiteralPath $Output){throw 'Fresh output path required; existing evidence is never overwritten'}
if(!(Test-Path -LiteralPath (Split-Path $Output -Parent) -PathType Container)){throw 'Output parent missing'}
$builder=Join-Path $repo 'scripts/Build-VbicProvider.ps1'
$hostTools=Join-Path $repo 'scripts/HostTools.ps1'
foreach($file in @($builder,$hostTools,(Join-Path $PSScriptRoot 'dynamic.c'),(Join-Path $PSScriptRoot 'contracts.c'))){if(!(Test-Path -LiteralPath $file -PathType Leaf)){throw "Required source missing: $file"}}
# The shared provider builder validates this exact upstream pin and clean model,
# support/header/license inputs before copying its existing curated allowlist.
$pin='e8285746c73a8229cf922487c8ccfcf6bea61bce'
$modelRelative='src/spicelib/devices/vbic'
$models=@('vbicsetup.c','vbictemp.c','vbicload.c','vbicmpar.c','vbicparam.c','vbic.c','vbicacld.c','vbicpzld.c')
$headers=@('vbicdefs.h','vbicext.h','vbicitf.h')
$owned=@('provider.c','provider.h','ngspice_glue.c')
foreach($file in $models+$headers){if(!(Test-Path -LiteralPath (Join-Path $SourceCheckout "$modelRelative/$file") -PathType Leaf)){throw "Pinned model input missing: $file"}}
New-Item -ItemType Directory -Path $Output|Out-Null
$tmp=Join-Path $Output 'tmp';$code=Join-Path $Output 'code';$logs=Join-Path $Output 'model-logs'
foreach($directory in @($tmp,$code,$logs)){New-Item -ItemType Directory -Path $directory|Out-Null}
# This self-check touches only newly owned E fixtures, never real upstream inputs.
if($TestHeaderInventory){
    $fixtures=Join-Path $Output 'inventory-fixtures';New-Item -ItemType Directory -Path $fixtures|Out-Null
    $fixtureResults=@();$reference=$null
    foreach($case in @('baseline','unchanged','changed','added','deleted')){
        $fixture=Join-Path $fixtures $case;New-Item -ItemType Directory -Path $fixture|Out-Null
        Set-Content -LiteralPath (Join-Path $fixture 'a.h') -Value 'known original header' -Encoding utf8
        Set-Content -LiteralPath (Join-Path $fixture 'b.inc') -Value 'known original include' -Encoding utf8
        if($case-eq'changed'){Set-Content -LiteralPath (Join-Path $fixture 'a.h') -Value 'changed header bytes' -Encoding utf8}
        if($case-eq'added'){Set-Content -LiteralPath (Join-Path $fixture 'new.h') -Value 'added header' -Encoding utf8}
        if($case-eq'deleted'){Remove-Item -LiteralPath (Join-Path $fixture 'a.h')}
        $observed=@(Get-ProofHeaderInventory $fixture)
        if($case-eq'baseline'){$reference=$observed;continue}
        $equal=Test-ProofInventoryEqual $reference $observed;$expected=$case-eq'unchanged'
        if($equal-ne$expected){throw "Header inventory self-check failed: $case"}
        $fixtureResults+=@{case=$case;passed=$true;equality=$equal;inventory=$observed}
    }
    @{passed=4;failed=0;scope='unchanged plus changed/added/deleted E-only include-directory fixtures';cases=$fixtureResults;helper_sha256=(Get-FileHash -LiteralPath $PSCommandPath).Hash.ToLowerInvariant()}|ConvertTo-Json -Depth 8|Set-Content -LiteralPath (Join-Path $Output 'inventory-self-check.json') -Encoding utf8
    Write-Output (Join-Path $Output 'inventory-self-check.json');return
}
$saved=@{TEMP=$env:TEMP;TMP=$env:TMP;LLVM_PROFILE_FILE=$env:LLVM_PROFILE_FILE}
try {
    $env:TEMP=$tmp;$env:TMP=$tmp
    $upstreamIncludes=Join-Path $SourceCheckout 'src/include'
    $compatibilityIncludes=Join-Path $repo 'evaluation/Bsim482.Kernel/include'
    $upstreamBefore=@(Get-ProofHeaderInventory $upstreamIncludes)
    $compatibilityBefore=@(Get-ProofHeaderInventory $compatibilityIncludes)
    $toolPaths=@($builder,$hostTools,$PSCommandPath)
    $toolsBefore=@(Get-ProofToolInventory $toolPaths)
    $native=Join-Path $Output 'native'
    $baselineDll=& $builder -SourceCheckout $SourceCheckout -Output $native
    if($LASTEXITCODE){throw 'Existing DC provider build failed'}
    $nativeIncludes=Join-Path $native 'include'
    $stagedBefore=@(Get-ProofHeaderInventory $nativeIncludes)
    # Reuse that exact unmodified facade and pinned sources, staged only on E.
    foreach($file in ($models|Where-Object {$_-notin @('vbicacld.c','vbicpzld.c')})+$headers+$owned+@('devsup.c')){
        Copy-Item -LiteralPath (Join-Path $native "code/$file") -Destination $code
    }
    foreach($file in @('vbicacld.c','vbicpzld.c')){Copy-Item -LiteralPath (Join-Path $SourceCheckout "$modelRelative/$file") -Destination $code}
    foreach($file in @('dynamic.c','contracts.c')){Copy-Item -LiteralPath (Join-Path $PSScriptRoot $file) -Destination $code}
    Copy-Item -LiteralPath (Join-Path $native 'NGSPICE-COPYING.txt') -Destination $Output
    Copy-Item -LiteralPath (Join-Path $native 'SOURCE-NOTICE.txt') -Destination $Output
    . $hostTools;Import-SpiceMsvc
    $compiler=(Get-Command cl.exe -ErrorAction Stop).Source
    $flags=@('/nologo','/O2','/Oi','/fp:precise','/D_CRT_SECURE_NO_WARNINGS','/DSPICE_NGSPICE_VBIC')
    if($Coverage){
        $llvm=Join-Path $env:ProgramFiles 'LLVM/bin'
        $compiler=Join-Path $llvm 'clang-cl.exe'
        foreach($tool in @('clang-cl.exe','llvm-profdata.exe','llvm-cov.exe')){if(!(Test-Path -LiteralPath (Join-Path $llvm $tool) -PathType Leaf)){throw "Existing LLVM tool required: $tool"}}
        $flags+=@('/clang:-fprofile-instr-generate','/clang:-fcoverage-mapping')
        $env:LLVM_PROFILE_FILE=Join-Path $Output 'proof-%p.profraw'
        & $compiler --version *> (Join-Path $Output 'compiler-version.txt')
    }else{Remove-Item Env:LLVM_PROFILE_FILE -ErrorAction SilentlyContinue}
    $units=$models+@('devsup.c','ngspice_glue.c','contracts.c')
    $exe=Join-Path $code 'contracts.exe'
    Push-Location -LiteralPath $code
    try {
        & $compiler @flags "/I$native/include" "/I$SourceCheckout/src/include" "/I$SourceCheckout/src/include/ngspice" @units "/Fe:$exe" *> (Join-Path $Output 'compile.log')
        if($LASTEXITCODE){throw 'Model-only contract build failed; inspect compile.log'}
    }finally{Pop-Location}
    & $exe $logs *> (Join-Path $Output 'results.txt');$testExit=$LASTEXITCODE
    # Snapshot actual inputs and linked executable before any subsequent build.
    $sha={param($path)(Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()}
    $baseline=Get-Content -LiteralPath (Join-Path $native 'build-manifest.json') -Raw|ConvertFrom-Json
    $inputs=@($models+$headers+@('devsup.c')|ForEach-Object {$file=$_;$relative=if($file-eq'devsup.c'){'src/spicelib/devices/devsup.c'}else{"$modelRelative/$file"};@{path=$relative;sha256=(& $sha (Join-Path $SourceCheckout $relative));staged_sha256=(& $sha (Join-Path $code $file));license='ngspice Modified BSD; retained original file author notices'}})
    $facade=@($owned|ForEach-Object {@{path="evaluation/Vbic.Kernel/$_";sha256=(& $sha (Join-Path $repo "evaluation/Vbic.Kernel/$_"));staged_sha256=(& $sha (Join-Path $code $_))}})
    $proofSources=@('dynamic.c','contracts.c','Run-Proof.ps1','README.md')|ForEach-Object {$name=$_;@{path="evaluation/Vbic.Dynamic.Kernel/$name";sha256=(& $sha (Join-Path $PSScriptRoot $name));staged_sha256=if($name-in @('dynamic.c','contracts.c')){& $sha (Join-Path $code $name)}else{$null}}}
    $sourceValid=(@($inputs|Where-Object {$_.sha256-ne$_.staged_sha256}).Count-eq0)-and(@($facade|Where-Object {$_.sha256-ne$_.staged_sha256}).Count-eq0)-and(@($proofSources|Where-Object {$_.staged_sha256-and$_.sha256-ne$_.staged_sha256}).Count-eq0)
    $upstreamAfter=@(Get-ProofHeaderInventory $upstreamIncludes)
    $compatibilityAfter=@(Get-ProofHeaderInventory $compatibilityIncludes)
    $stagedAfter=@(Get-ProofHeaderInventory $nativeIncludes)
    $toolsAfter=@(Get-ProofToolInventory $toolPaths)
    $headerValid=(Test-ProofInventoryEqual $upstreamBefore $upstreamAfter)-and(Test-ProofInventoryEqual $compatibilityBefore $compatibilityAfter)-and(Test-ProofInventoryEqual $stagedBefore $stagedAfter)-and(Test-ProofInventoryEqual $compatibilityBefore $stagedBefore)-and(Test-ProofInventoryEqual $compatibilityAfter $stagedAfter)
    $toolsValid=Test-ProofInventoryEqual $toolsBefore $toolsAfter
    $sourceValid=$sourceValid-and$headerValid-and$toolsValid
    $summary=(Select-String -LiteralPath (Join-Path $Output 'results.txt') -Pattern '^SUMMARY').Line
    $manifest=[ordered]@{schema_version=2;source_correspondence_valid=$sourceValid;source_correspondence_scope='declared/staged source equality plus before/after conservative include-directory membership/hash and reused-tool checks; not compiler actual-use trace or SDK-header binding';header_correspondence_valid=$headerValid;reused_tool_correspondence_valid=$toolsValid;header_inventory=@{scope='conservative all-file include-directory census, not compiler actual-use trace';roots=@{upstream=$upstreamIncludes;compatibility_source=$compatibilityIncludes;staged_native=$nativeIncludes};before=@{upstream=$upstreamBefore;compatibility_source=$compatibilityBefore;staged_native=$stagedBefore};after=@{upstream=$upstreamAfter;compatibility_source=$compatibilityAfter;staged_native=$stagedAfter}};reused_tools=@{before=$toolsBefore;after=$toolsAfter};scope='model-only fixed-bias full-node F/G/Q/C; no runtime ABI/AC/transient/PZ/noise integration';source_checkout=$SourceCheckout;source_pin=$pin;baseline=$baseline;compiled_native_allowlist=$inputs;unmodified_shared_facade=$facade;owned_proof_sources=$proofSources;translation_units=$units;compiler=$compiler;compiler_sha256=(& $sha $compiler);compiler_file_version=(Get-Item -LiteralPath $compiler).VersionInfo.FileVersion;flags=$flags;coverage=[bool]$Coverage;executable=$exe;executable_sha256=(& $sha $exe);results_sha256=(& $sha (Join-Path $Output 'results.txt'));test_exit=$testExit;summary=$summary;artifact_root=$artifactRoot;temp=$tmp;raw_model_logs=$logs;coverage_scope='only this linked native proof; not production/Rust/managed/cross-platform coverage';limitations=@('Successful output arrays must be disjoint; no alias detection','Ambient-only thermal reference','Current-normalized TD rows are excluded from physical electrical Q/KCL','No native accepted-history integrator or foreign Newton/analysis runtime','No original-deck gain or general Linux claim')}
    if($Coverage){
        $profiles=@(Get-ChildItem -LiteralPath $Output -Filter 'proof-*.profraw' -File|ForEach-Object FullName)
        if(!$profiles.Count){throw 'Instrumented executable produced no coverage profile'}
        $coverageProfile=Join-Path $Output 'coverage.profdata'
        & (Join-Path $llvm 'llvm-profdata.exe') merge -sparse @profiles -o $coverageProfile
        if($LASTEXITCODE){throw 'Coverage profile merge failed'}
        & (Join-Path $llvm 'llvm-cov.exe') report $exe "-instr-profile=$coverageProfile" *> (Join-Path $Output 'coverage-report.txt')
        if($LASTEXITCODE){throw 'Coverage report failed'}
        & (Join-Path $llvm 'llvm-cov.exe') export $exe "-instr-profile=$coverageProfile" *> (Join-Path $Output 'coverage-export.json')
        if($LASTEXITCODE){throw 'Coverage export failed'}
        $manifest.coverage_profile_sha256=& $sha $coverageProfile
        $manifest.coverage_report_sha256=& $sha (Join-Path $Output 'coverage-report.txt')
    }
    $manifest|ConvertTo-Json -Depth 16|Set-Content -LiteralPath (Join-Path $Output 'manifest.json') -Encoding utf8
    Write-Output $summary;Write-Output (Join-Path $Output 'manifest.json')
    if(!$sourceValid){throw 'Source correspondence failed; evidence retained'}
    if($testExit){throw 'Model-only contracts failed; raw outputs retained'}
}finally{$env:TEMP=$saved.TEMP;$env:TMP=$saved.TMP;$env:LLVM_PROFILE_FILE=$saved.LLVM_PROFILE_FILE}
