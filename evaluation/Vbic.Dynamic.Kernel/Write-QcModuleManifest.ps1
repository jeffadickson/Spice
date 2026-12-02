#requires -Version 7.0
[CmdletBinding()]
param([Parameter(Mandatory)][string]$ProofManifest,[Parameter(Mandatory)][string]$ProviderDll)
# Model-specific post-build capsule, not a generic manifest framework. The raw
# producer manifest remains authoritative evidence; this file binds its scope
# and exact bytes to a module-adjacent, discoverable companion.
$ErrorActionPreference='Stop'
foreach($file in @($ProofManifest,$ProviderDll)){if(!(Test-Path -LiteralPath $file -PathType Leaf)){throw "Missing artifact: $file"}}
$parent=Split-Path ([IO.Path]::GetFullPath($ProviderDll)) -Parent
if(!(Test-Path -LiteralPath $parent -PathType Container)){throw 'Provider parent missing'}
$run=Get-Content -LiteralPath $ProofManifest -Raw|ConvertFrom-Json -AsHashtable
if($run.native_pin-ne'e8285746c73a8229cf922487c8ccfcf6bea61bce'-or!$run.source_correspondence_valid-or$run.test_exit-ne0){throw 'A passing pinned QC export proof is required'}
$sha=(Get-FileHash -LiteralPath $ProviderDll).Hash.ToLowerInvariant()
if($sha-ne$run.qc_sha256){throw 'Provider differs from actual proved QC module'}
$compiled=@($run.source_before|Where-Object {$_.path-match'(provider_qc\.[ch]|[/\\]provider\.[ch]|ngspice_glue\.c|[/\\]dynamic\.c)$'})
$tools=@($run.source_before|Where-Object {$_.path-match'\.ps1$'})
# Resolve the actual producer bases from its unchanged legacy build manifest
# and recorded builder path. Relative inventory members must stay beneath them.
$compiledCodeRoot=Split-Path ([IO.Path]::GetFullPath($run.qc_dll)) -Parent
$legacyRoot=Split-Path (Split-Path ([IO.Path]::GetFullPath($run.legacy_dll)) -Parent) -Parent
$legacyManifestPath=Join-Path $legacyRoot 'build-manifest.json'
if(!(Test-Path -LiteralPath $legacyManifestPath -PathType Leaf)){throw 'Producer legacy provenance missing'}
$legacy=Get-Content -LiteralPath $legacyManifestPath -Raw|ConvertFrom-Json -AsHashtable
if($legacy.source_commit-ne$run.native_pin){throw 'Producer source pins differ'}
$upstreamCheckout=[IO.Path]::GetFullPath($legacy.source_checkout)
$builderRecord=@($tools|Where-Object {$_.path-match'[/\\]scripts[/\\]Build-VbicProvider\.ps1$'})
if($builderRecord.Count-ne1){throw 'Unique shared provider builder record required'}
$repositoryRoot=Split-Path (Split-Path ([IO.Path]::GetFullPath($builderRecord[0].path)) -Parent) -Parent
$includeRoots=[ordered]@{upstream=(Join-Path $upstreamCheckout 'src/include');compatibility=(Join-Path $repositoryRoot 'evaluation/Bsim482.Kernel/include');staged=(Join-Path $legacyRoot 'include')}
function Check-RelativeRecords([string]$Root,[object[]]$Records,[string]$Key){
 if(!(Test-Path -LiteralPath $Root -PathType Container)){throw "Declared input root unavailable: $Root"}
 $absolute=[IO.Path]::GetFullPath($Root);$prefix=$absolute.TrimEnd('\','/')+[IO.Path]::DirectorySeparatorChar
 foreach($record in $Records){$relative=[string]$record[$Key];if(!$relative-or[IO.Path]::IsPathRooted($relative)){throw 'Canonical relative input member required'};$full=[IO.Path]::GetFullPath((Join-Path $absolute $relative));if(!$full.StartsWith($prefix,[StringComparison]::OrdinalIgnoreCase)){throw 'Input member escapes its declared root'};if(!(Test-Path -LiteralPath $full -PathType Leaf)-or(Get-FileHash -LiteralPath $full).Hash-ne$record.sha256){throw "Declared input member mismatch: $relative"}}
}
Check-RelativeRecords $compiledCodeRoot $run.native_files 'file'
foreach($name in @('upstream','compatibility','staged')){
 $base=$includeRoots[$name];$before=@($run.conservative_include_before[$name]);$after=@($run.conservative_include_after[$name])
 Check-RelativeRecords $base $before 'relative';Check-RelativeRecords $base $after 'relative'
 $actual=@(Get-ChildItem -LiteralPath $base -File -Recurse -Force|Sort-Object FullName|ForEach-Object {[ordered]@{relative=[IO.Path]::GetRelativePath($base,$_.FullName).Replace('\','/');sha256=(Get-FileHash -LiteralPath $_.FullName).Hash.ToLowerInvariant()}})
 if((ConvertTo-Json -InputObject $actual -Depth 5 -Compress)-cne(ConvertTo-Json -InputObject $before -Depth 5 -Compress)-or(ConvertTo-Json -InputObject $actual -Depth 5 -Compress)-cne(ConvertTo-Json -InputObject $after -Depth 5 -Compress)){throw "Include membership/hash changed: $name"}
}
foreach($record in $compiled){$staged=Join-Path $compiledCodeRoot ([IO.Path]::GetFileName($record.path));if(!(Test-Path -LiteralPath $staged -PathType Leaf)-or(Get-FileHash -LiteralPath $staged).Hash-ne$record.sha256){throw 'Owned staged compiler input mismatch'}}
$expectedNative=@('vbicsetup.c','vbictemp.c','vbicload.c','vbicmpar.c','vbicparam.c','vbic.c','vbicacld.c','vbicpzld.c','devsup.c','vbicdefs.h','vbicext.h','vbicitf.h')|Sort-Object
$actualNative=@($run.native_files|ForEach-Object {$_.file}|Sort-Object)
if((ConvertTo-Json -InputObject @($expectedNative) -Compress)-cne(ConvertTo-Json -InputObject @($actualNative) -Compress)){throw 'Curated native allowlist mismatch'}
$manifest=[ordered]@{
 schema_version=1;kind='vbic_qc_fixed_bias_v1';provider_dll_name=[IO.Path]::GetFileName($ProviderDll);provider_dll_sha256=$sha
 source_pin=$run.native_pin;upstream_checkout=$upstreamCheckout;repository_root=$repositoryRoot;compiled_code_root=$compiledCodeRoot;include_roots=$includeRoots;source_lineage=0x00470112;base_abi_version=0x00010000;qc_abi_version=0x00010000;capability_bits=1;coordinate_convention=1;row_convention=1;reference_current_a=1.0;policy_flags=3
 scope='model-only exported fixed-bias normalized1A F/G/Q/C; Windows-x64; ambient thermal clamp; caller-serialized'
 runtime_capability_not_implied=@('AC circuit execution','BE/TR accepted-history integration','PZ roots','noise','active electrothermal port','GPU model evaluation','original-deck gain','Linux qualification')
 compiled_owned_inputs=$compiled;compiled_native_staged_allowlist=$run.native_files;build_tools=$tools
 compiler=@{path=$run.compiler;sha256=$run.compiler_sha256;flags=$run.flags};source_correspondence_valid=$run.source_correspondence_valid
 conservative_include_inventory=@{scope=$run.header_scope;before=$run.conservative_include_before;after=$run.conservative_include_after}
 qualification=@{scope='bounded C model/ABI-only exported proof; not runtime qualification';manifest_path=[IO.Path]::GetFullPath($ProofManifest);manifest_sha256=(Get-FileHash -LiteralPath $ProofManifest).Hash.ToLowerInvariant();test_exit=0;summary=$run.summary;test_executable_sha256=$run.executable_sha256;test_source=@($run.source_before|Where-Object {$_.path-match'export_contracts\.c$'});temperature_celsius=@(27);gmin_siemens=@(0);polarities=@(-1,1);multiplicities=@(1,2);td_seconds=@(0,2e-11);node_counts=@(11,13);random_seed=20261202;allocated_span_cases=128;external_mutex_contexts=2;externally_serialized_calls=64}
 manifest_writer=@{path=$PSCommandPath;sha256=(Get-FileHash -LiteralPath $PSCommandPath).Hash.ToLowerInvariant();scope='post-build capsule producer, not native compiler input'}
 legacy_dc_note='Legacy ABI1/DC source and trusted old DLL untouched; only selected QC module requires this adjacent manifest'
 limitations=@('Potential includes, not actual compiler dependency or SDK-header tracing','Boundary snapshots do not detect edits reverted entirely between them','Finite scenario/derivative/ABI qualification, not formal proof or universal model parameters')
}
$target=[IO.Path]::ChangeExtension([IO.Path]::GetFullPath($ProviderDll),'.manifest.json')
if(Test-Path -LiteralPath $target){throw 'Existing module capsule is immutable; choose a fresh release copy'}
$json=$manifest|ConvertTo-Json -Depth 18
[IO.File]::WriteAllText($target,$json+"`n",[Text.UTF8Encoding]::new($false));Write-Output $target
