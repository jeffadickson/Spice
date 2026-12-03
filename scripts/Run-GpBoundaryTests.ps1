#requires -Version 7.0
<# .SYNOPSIS
Runs explicit GP owner/core contracts with complete, source-built fixture setup.
.DESCRIPTION
Use a private source checkout and fresh output below the artifact root. Model and
fixture DLLs are distinct. Core CPU contracts run by name; Intel is opt-in and is
never inferred from an inherited environment. Cargo targets, logs and TEMP stay
under Output. LegacyModule tests version refusal only, even for an actual module.
#>
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Repository,[Parameter(Mandatory)][string]$Output,
 [Parameter(Mandatory)][string]$Module,[string]$FixtureCache,[string]$LegacyModule,
 [string]$IntelModule,[switch]$OwnerOnly,[string]$CargoTarget)
$ErrorActionPreference='Stop'
function Hash([string]$Path){(Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()}
$artifact=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
foreach($p in @($Repository,$artifact,(Split-Path ([IO.Path]::GetFullPath($Output)) -Parent))){if(!(Test-Path -LiteralPath $p -PathType Container)){throw "Missing directory: $p"}}
$outputPath=[IO.Path]::GetFullPath($Output);$prefix=[IO.Path]::GetFullPath($artifact).TrimEnd('/','\')+[IO.Path]::DirectorySeparatorChar
if(!$outputPath.StartsWith($prefix,[StringComparison]::OrdinalIgnoreCase)){throw 'Run output must be below artifact root'}
if(Test-Path -LiteralPath $outputPath){throw 'Fresh run output required; existing files preserved'}
foreach($p in @($Module)+@($LegacyModule,$IntelModule|Where-Object{$_})){if(![IO.Path]::IsPathFullyQualified($p)-or!(Test-Path -LiteralPath $p -PathType Leaf)){throw "Missing explicit DLL: $p"}}
foreach($p in @('Cargo.toml','Cargo.lock','native/gp-host/lib.rs','tests/gp_owner.rs','tests/gp.rs')){if(!(Test-Path -LiteralPath (Join-Path $Repository $p) -PathType Leaf)){throw "Missing source: $p"}}
if(!$FixtureCache){$FixtureCache=Join-Path (Split-Path $outputPath -Parent) 'gp-boundary-fixtures'}
$saved=@{};Get-ChildItem Env:|ForEach-Object{$saved[$_.Name]=$_.Value};$beforeLocation=Get-Location
New-Item -ItemType Directory -Path $outputPath|Out-Null
try{
 $env:TEMP=$outputPath;$env:TMP=$outputPath
 . (Join-Path $Repository 'scripts/HostTools.ps1');Import-SpiceTools -Root $Repository;Import-SpiceMsvc
 $fixtures=& (Join-Path $PSScriptRoot 'Build-GpBoundaryFixtures.ps1') -Repository $Repository -Cache $FixtureCache
 # Query only ABI/lineage from the explicitly trusted DLL; no context/model call.
 if(-not('GpBoundaryIdentity' -as [type])){Add-Type -TypeDefinition @"
using System;using System.Runtime.InteropServices;
public static class GpBoundaryIdentity {
[UnmanagedFunctionPointer(CallingConvention.Cdecl)]delegate uint Version();
public static uint Read(string path,string symbol){var m=NativeLibrary.Load(path);try{return Marshal.GetDelegateForFunctionPointer<Version>(NativeLibrary.GetExport(m,symbol))();}finally{NativeLibrary.Free(m);}}
}
"@}
 $abi=[GpBoundaryIdentity]::Read($Module,'gp_abi_version');$lineage=[GpBoundaryIdentity]::Read($Module,'gp_source_lineage')
 if($abi-ne0x10001-or$lineage-ne0x00470110){throw 'Trusted provider ABI/lineage mismatch'}
 $legacyKind='caller-supplied module; only ABI refusal is exercised'
 if(!$LegacyModule){$LegacyModule=Join-Path $fixtures.Root 'legacy-abi-only.dll';$legacyKind='ABI-only0x10000 stub; NOT historical temperature/model evidence'}
 $legacyAbi=[GpBoundaryIdentity]::Read($LegacyModule,'gp_abi_version');if($legacyAbi-ne0x10000){throw 'Legacy version-refusal input must advertise ABI0x10000'}
 $env:SPICE_GP_HOST=$Module;$env:SPICE_GP_REFERENCE=$Module;$env:SPICE_GP_TEST_MODULE_ROOT=$fixtures.Root;$env:SPICE_GP_LEGACY_HOST=$LegacyModule
 foreach($name in @('GP_MISSING_CHILD','GP_BAD_METADATA_CHILD','GP_LEGACY_ABI_CHILD','SPICE_INTEL_HOST')){Remove-Item -LiteralPath ('Env:'+$name) -ErrorAction SilentlyContinue}
 $gpuCache=$null
 if($IntelModule){
  # Match the maintained Intel gate: ViennaCL requires the trailing separator.
  $gpuCache=Join-Path $outputPath 'opencl-cache'
  if(Test-Path -LiteralPath $gpuCache){throw 'Fresh GPU cache required; existing files preserved'}
  New-Item -ItemType Directory -Path $gpuCache|Out-Null
  $env:SPICE_INTEL_HOST=$IntelModule;$env:NEO_CACHE_DIR=$gpuCache
  $env:VIENNACL_CACHE_PATH=$gpuCache+[IO.Path]::DirectorySeparatorChar
 }
 Set-Location -LiteralPath $Repository
 # Re-enumerate after execution: additions/deletions of optional configuration
 # inputs are changes too, not just edits to the initially present files.
 function SourceCensus {
  $paths=@('native/gp-host/lib.rs','tests/gp_owner.rs','tests/gp.rs','Cargo.toml','Cargo.lock','rust-toolchain.toml')
  foreach($optional in @('build.rs','.cargo/config','.cargo/config.toml')){if(Test-Path -LiteralPath (Join-Path $Repository $optional) -PathType Leaf){$paths+=$optional}}
  foreach($pattern in @('*.rs','Cargo.toml')){$paths+=@(Get-ChildItem -LiteralPath (Join-Path $Repository 'native') -Recurse -Filter $pattern -File|ForEach-Object{[IO.Path]::GetRelativePath($Repository,$_.FullName)})}
  $paths+=@(Get-ChildItem -LiteralPath (Join-Path $Repository 'src') -Recurse -Filter '*.rs' -File|ForEach-Object{[IO.Path]::GetRelativePath($Repository,$_.FullName)})
  @($paths|ForEach-Object{$_.Replace('\','/')}|Sort-Object -Unique|ForEach-Object{@{path=$_;sha256=Hash (Join-Path $Repository $_)}})
 }
 $toolPaths=@($PSCommandPath,(Join-Path $PSScriptRoot 'Build-GpBoundaryFixtures.ps1'),(Join-Path $Repository 'scripts/HostTools.ps1'))
 $toolHashes=@($toolPaths|ForEach-Object{@{path=$_;sha256=Hash $_}})
 $sourceHashes=@(SourceCensus)
 if(!$CargoTarget){$CargoTarget=Join-Path $outputPath 'cargo-target'}
 $CargoTarget=[IO.Path]::GetFullPath($CargoTarget)
 if(!$CargoTarget.StartsWith($prefix,[StringComparison]::OrdinalIgnoreCase)){throw 'Cargo target must be below artifact root'}
 # CACHEDIR.TAG is optional on supported Windows/exFAT Cargo layouts, and is
 # generic cache metadata rather than evidence of a Cargo-owned output tree.
 $targetLayout=@{kind='fresh';path=$CargoTarget}
 if(Test-Path -LiteralPath $CargoTarget){
  $infoPath=Join-Path $CargoTarget '.rustc_info.json'
  try{
   if(!(Test-Path -LiteralPath $CargoTarget -PathType Container)-or!(Test-Path -LiteralPath $infoPath -PathType Leaf)-or(Get-Item -LiteralPath $infoPath).Length-gt4194304){throw 'metadata missing/oversized'}
   $info=Get-Content -LiteralPath $infoPath -Raw|ConvertFrom-Json -ErrorAction Stop
   [ulong]$fingerprint=0
   if(![ulong]::TryParse([string]$info.rustc_fingerprint,[ref]$fingerprint)){throw 'invalid compiler fingerprint'}
   $version=@($info.outputs.psobject.Properties.Value|Where-Object{$_.success-eq$true-and$_.code-eq0-and$_.stdout-match'(?m)^rustc \d+\.\d+'-and$_.stdout-match'(?m)^host: [A-Za-z0-9_-]+'})
   if(!$version.Count){throw 'compiler identity result missing'}
   $profiles=@()
   foreach($name in @('debug','release')){
    $cargoProfile=Join-Path $CargoTarget $name;$deps=Join-Path $cargoProfile 'deps';$prints=Join-Path $cargoProfile '.fingerprint'
    if(!(Test-Path -LiteralPath (Join-Path $cargoProfile '.cargo-lock') -PathType Leaf)-or!(Test-Path -LiteralPath $deps -PathType Container)-or!(Test-Path -LiteralPath $prints -PathType Container)){continue}
    $artifact=Get-ChildItem -LiteralPath $deps -File|Where-Object Extension -in @('.rlib','.rmeta','.exe','.dll','.so','.dylib')|Select-Object -First 1
    if(!$artifact){continue}
    $valid=$false
    foreach($record in Get-ChildItem -LiteralPath $prints -Recurse -Filter '*.json' -File){
     if($record.Length-gt1048576){continue}
     try{$data=Get-Content -LiteralPath $record.FullName -Raw|ConvertFrom-Json -ErrorAction Stop;if($null-ne$data.rustc-and$null-ne$data.target-and$null-ne$data.profile-and$null-ne$data.deps){$valid=$true;break}}catch{continue}
    }
    if($valid){$profiles+=$name}
   }
   if(!$profiles.Count){throw 'complete Cargo profile evidence missing'}
   $targetLayout=@{kind='validated Cargo metadata/profile layout';path=$CargoTarget;rustc_info_sha256=Hash $infoPath;profiles=$profiles;scope='Accidental-directory protection, not authentication or compiled-artifact qualification'}
  }catch{throw ('Unknown or malformed existing Cargo target preserved: '+$_.Exception.Message)}
 }
 $moduleHash=Hash $Module;$legacyHash=Hash $LegacyModule;$intelHash=if($IntelModule){Hash $IntelModule}else{$null};$rustc=(Get-Command rustc -ErrorAction Stop).Source;$cargo=(Get-Command cargo -ErrorAction Stop).Source
 $rlib=Join-Path $outputPath 'libspice_gp_host.rlib';$owner=Join-Path $outputPath 'gp-owner-tests.exe'
 & $rustc --edition=2024 --crate-type=rlib --crate-name spice_gp_host (Join-Path $Repository 'native/gp-host/lib.rs') -o $rlib *> (Join-Path $outputPath 'owner-build.log');if($LASTEXITCODE){throw 'Owner build failed'}
 & $rustc --edition=2024 --test (Join-Path $Repository 'tests/gp_owner.rs') --extern "spice_gp_host=$rlib" -o $owner *> (Join-Path $outputPath 'owner-test-build.log');if($LASTEXITCODE){throw 'Owner contract build failed'}
 & $owner --include-ignored --test-threads=1 *> (Join-Path $outputPath 'gp_owner.log');if($LASTEXITCODE){throw 'Owner contracts failed'}
 if((Get-Content -LiteralPath (Join-Path $outputPath 'gp_owner.log') -Raw)-notmatch '(?m)^test result: ok\. 8 passed; 0 failed; 0 ignored;'){throw 'Expected all eight owner contracts, not an empty/partial run'}
 $names=@('wire_and_internal_ownership_are_validated_without_loading_module','full_node_newton_currents_and_power_are_physical','variable_base_resistance_is_not_admitted_as_true_jacobian','unqualified_dynamics_refuse_instead_of_zero_charge','raw_and_case_duplicate_scalar_keys_cannot_be_erased_by_maps','seeded_dc_biases_obey_independent_series_current_and_power_laws','aliased_ground_terminals_retain_nonzero_substrate_current','two_gp_devices_sharing_public_terminals_keep_private_nodes_and_multiplicity','pnp_whole_circuit_preserves_polarity_power_and_backend_identity')
 if($IntelModule){$names+='complete_gp_series_circuit_matches_selected_cpu_and_intel_backends'}
 $executed=@();if(!$OwnerOnly){foreach($name in $names){$arguments=@('test','--locked','-j','1','--target-dir',$CargoTarget,'--test','gp');if($IntelModule){$arguments+=@('--features','intel-opencl')};$arguments+=@($name,'--','--exact','--include-ignored','--test-threads=1');& $cargo @arguments *> (Join-Path $outputPath ($name+'.log'));if($LASTEXITCODE){throw "GP contract failed: $name"};if((Get-Content -LiteralPath (Join-Path $outputPath ($name+'.log')) -Raw)-notmatch '(?m)^test result: ok\. 1 passed; 0 failed; 0 ignored;'){throw "Expected exactly one executed GP contract: $name"};$executed+=$name}}
 foreach($tool in $toolHashes){if((Hash $tool.path)-ne$tool.sha256){throw 'Runner/tool source changed during execution'}}
 $afterSources=@(SourceCensus)
 if(($sourceHashes.path -join '|')-cne($afterSources.path -join '|')){throw 'Build source census membership changed during run'}
 for($i=0;$i-lt$sourceHashes.Count;$i++){if($sourceHashes[$i].sha256-ne$afterSources[$i].sha256){throw 'Test source changed during run'}}
 if($IntelModule-and(Hash $IntelModule)-ne$intelHash){throw 'Selected Intel module changed during run'}
 if((Hash $Module)-ne$moduleHash-or(Hash $LegacyModule)-ne$legacyHash){throw 'Selected module changed during run'}
 [ordered]@{status='passed';finished_utc=[DateTimeOffset]::UtcNow;repository=$Repository;module=@{path=$Module;sha256=$moduleHash;abi=$abi;lineage=$lineage};legacy=@{path=$LegacyModule;sha256=$legacyHash;abi=$legacyAbi;scope=$legacyKind};fixtures=$fixtures;owner_binary_sha256=Hash $owner;owner_contract_log='gp_owner.log';core_named_contracts=$executed;intel=$(if($IntelModule){@{path=$IntelModule;sha256=$intelHash;neo_cache_dir=$gpuCache;viennacl_cache_path=$gpuCache+[IO.Path]::DirectorySeparatorChar;scope='Selected input; hardware execution requires the named core Intel contract'}}else{'not selected; no hardware claim'});rustc=@{path=$rustc;version=(& $rustc --version);sha256=Hash $rustc};cargo=@{path=$cargo;version=(& $cargo --version);sha256=Hash $cargo};sources=$sourceHashes;tools=$toolHashes;cargo_target=$CargoTarget;cargo_target_layout=$targetLayout;limitations=@('External user Cargo configuration, toolchain installation/cache contents and registry sources are not exhaustively bound.','No new model/original qualification claim.','OwnerOnly does not execute core contracts.','Fixture cache inventories potential inputs, not a compiler include-use trace.','No coverage collected by this runner; coverage helper may inherit these explicit fixture environment paths.')}|ConvertTo-Json -Depth 15|Set-Content -LiteralPath (Join-Path $outputPath 'run.json')
}finally{
 Set-Location -LiteralPath $beforeLocation.Path
 Get-ChildItem Env:|Where-Object{!$saved.ContainsKey($_.Name)}|ForEach-Object{Remove-Item -LiteralPath ('Env:'+$_.Name) -ErrorAction SilentlyContinue}
 foreach($name in $saved.Keys){[Environment]::SetEnvironmentVariable($name,$saved[$name],'Process')}
}
