param($Stage,$Repository,$Cache,$RunRoot,$Module,$CargoTarget,$PlatformCargoTarget)
BeforeAll {
 $builder=Join-Path $Stage 'scripts/Build-GpBoundaryFixtures.ps1'
 $runner=Join-Path $Stage 'scripts/Run-GpBoundaryTests.ps1'
 $scratch=Join-Path $RunRoot ('pester-'+[guid]::NewGuid().ToString('N'))
 New-Item -ItemType Directory -Path $scratch|Out-Null
 $ownerStubProof=Join-Path $scratch 'stub-label'
 & $runner -Repository $Repository -Output $ownerStubProof -Module $Module -FixtureCache $Cache -OwnerOnly
}
Describe 'GP boundary input and validated-cache contracts' {
 It 'reuses the unchanged source/compiler/header/config cache without rewriting DLLs' {
  $first=& $builder -Repository $Repository -Cache $Cache
  $before=@{};Get-ChildItem -LiteralPath $first.Root -Filter '*.dll'|ForEach-Object{$before[$_.Name]=@($_.LastWriteTimeUtc,(Get-FileHash -LiteralPath $_.FullName).Hash)}
  $second=& $builder -Repository $Repository -Cache $Cache
  $second.Reused|Should -BeTrue;$second.Key|Should -Be $first.Key
  foreach($name in $before.Keys){$file=Get-Item -LiteralPath (Join-Path $first.Root $name);$file.LastWriteTimeUtc|Should -Be $before[$name][0];(Get-FileHash -LiteralPath $file.FullName).Hash|Should -Be $before[$name][1]}
 }
 It 'refuses missing fixture inputs before starting compiler work' {
  $empty=Join-Path $scratch 'empty';New-Item -ItemType Directory -Path $empty|Out-Null
  {& $builder -Repository $empty -Cache (Join-Path $scratch 'missing-cache')}|Should -Throw '*Missing fixture input*'
  Test-Path -LiteralPath (Join-Path $scratch 'missing-cache')|Should -BeFalse
 }
 It 'preserves a changed DLL in an isolated copied cache and refuses reuse' {
  $valid=& $builder -Repository $Repository -Cache $Cache;$copy=Join-Path $scratch 'changed-cache';New-Item -ItemType Directory -Path $copy|Out-Null
  Copy-Item -LiteralPath $valid.Root -Destination $copy -Recurse
  $file=Join-Path (Join-Path $copy $valid.Key) 'bad-abi.dll';[IO.File]::AppendAllText($file,'causal changed output');$hash=(Get-FileHash -LiteralPath $file).Hash
  {& $builder -Repository $Repository -Cache $copy}|Should -Throw '*Changed fixture output preserved*'
  (Get-FileHash -LiteralPath $file).Hash|Should -Be $hash
 }
 It 'refuses a forged header hash without modifying actual SDK headers' {
  $valid=& $builder -Repository $Repository -Cache $Cache;$copy=Join-Path $scratch 'header-cache';New-Item -ItemType Directory -Path $copy|Out-Null
  Copy-Item -LiteralPath $valid.Root -Destination $copy -Recurse
  $path=Join-Path (Join-Path $copy $valid.Key) 'fixtures.json';$data=Get-Content -LiteralPath $path -Raw|ConvertFrom-Json;$data.headers[0].sha256='0'*64;$data|ConvertTo-Json -Depth 15|Set-Content -LiteralPath $path
  {& $builder -Repository $Repository -Cache $copy}|Should -Throw '*Changed captured compiler header preserved*'
 }
 It 'refuses a missing provider without creating a run output' {
  $out=Join-Path $scratch 'missing-module'
  {& $runner -Repository $Repository -Output $out -Module (Join-Path $scratch 'absent.dll') -OwnerOnly}|Should -Throw '*Missing explicit DLL*'
  Test-Path -LiteralPath $out|Should -BeFalse
 }
 It 'preserves an existing run output' {
  $out=Join-Path $scratch 'existing';New-Item -ItemType Directory -Path $out|Out-Null;Set-Content -LiteralPath (Join-Path $out 'unknown.txt') -Value 'preserve'
  {& $runner -Repository $Repository -Output $out -Module $Module -OwnerOnly}|Should -Throw '*Fresh run output required*'
  Get-Content -LiteralPath (Join-Path $out 'unknown.txt')|Should -Be 'preserve'
 }
 It 'labels the version-only stub without claiming historical temperature behavior' {
  $data=Get-Content -LiteralPath (Join-Path $ownerStubProof 'run.json') -Raw|ConvertFrom-Json
  $data.legacy.scope|Should -Match 'NOT historical';$data.legacy.abi|Should -Be 65536
 }
 It 'clears inherited child markers for execution and restores the caller environment' {
  $names=@('GP_MISSING_CHILD','GP_BAD_METADATA_CHILD','GP_LEGACY_ABI_CHILD','SPICE_GP_HOST');$saved=@{};foreach($name in $names){$saved[$name]=Get-Item -LiteralPath ('Env:'+$name) -ErrorAction SilentlyContinue;Set-Item -LiteralPath ('Env:'+$name) -Value 'caller-marker'}
  $location=(Get-Location).Path
  try{& $runner -Repository $Repository -Output (Join-Path $scratch 'environment') -Module $Module -FixtureCache $Cache -OwnerOnly;foreach($name in $names){(Get-Item -LiteralPath ('Env:'+$name)).Value|Should -Be 'caller-marker'};(Get-Location).Path|Should -Be $location}
  finally{foreach($name in $names){if($null-eq$saved[$name]){Remove-Item -LiteralPath ('Env:'+$name) -ErrorAction SilentlyContinue}else{Set-Item -LiteralPath ('Env:'+$name) -Value $saved[$name].Value}}}
 }
 It 'runs exactly the nine named CPU contracts with explicit ignored admission' {
  $target=if($CargoTarget){$CargoTarget}else{Join-Path $scratch 'cargo-target'}
  & $runner -Repository $Repository -Output (Join-Path $scratch 'all-cpu') -Module $Module -FixtureCache $Cache -CargoTarget $target
  $data=Get-Content -LiteralPath (Join-Path $scratch 'all-cpu/run.json') -Raw|ConvertFrom-Json
  $data.core_named_contracts.Count|Should -Be 9;$data.fixtures.Reused|Should -BeTrue;$data.intel|Should -Match 'not selected'
 }
 It 'refuses a successful command that executes zero named tests' {
  # Test-only Cargo stand-in challenges driver result parsing, not model physics.
  $tools=Join-Path $scratch 'zero-test-tools';New-Item -ItemType Directory -Path $tools|Out-Null
  Set-Content -LiteralPath (Join-Path $tools 'cargo.ps1') -Value 'if($args -contains "--version"){Write-Output "test-only cargo stand-in"}else{Write-Output "test result: ok. 0 passed; 0 failed; 0 ignored;"};$global:LASTEXITCODE=0'
  $pathBefore=$env:PATH;$out=Join-Path $scratch 'zero-test-result'
  try{$env:PATH=$tools+[IO.Path]::PathSeparator+$env:PATH;{& $runner -Repository $Repository -Output $out -Module $Module -FixtureCache $Cache}|Should -Throw '*Expected exactly one executed GP contract*';Test-Path -LiteralPath (Join-Path $out 'run.json')|Should -BeFalse}
  finally{$env:PATH=$pathBefore}
 }
 It 'rejects disposable changed build inputs: <kind>' -TestCases @(@{kind='manifest'},@{kind='config-add'},@{kind='intel'}) {
  param($kind)
  # A test-only Cargo stand-in changes only disposable inputs while reporting
  # one test per invocation, so the provenance guard is the required refusal.
  $copy=Join-Path $scratch ('repo-'+$kind);New-Item -ItemType Directory -Path $copy|Out-Null
  foreach($relative in @('scripts','tests/gp_fixtures','native/gp-host','src','evaluation/GummelPoon.Kernel')){New-Item -ItemType Directory -Path (Join-Path $copy $relative) -Force|Out-Null}
  foreach($relative in @('Cargo.toml','Cargo.lock','rust-toolchain.toml','scripts/HostTools.ps1','tests/gp_owner.rs','tests/gp.rs','tests/gp_fixtures/BadAbi.c','tests/gp_fixtures/Forward.c','native/gp-host/lib.rs','native/gp-host/Cargo.toml','evaluation/GummelPoon.Kernel/provider.h')){Copy-Item -LiteralPath (Join-Path $Repository $relative) -Destination (Join-Path $copy $relative)}
  Set-Content -LiteralPath (Join-Path $copy 'src/census.rs') -Value '// Disposable census fixture; never compiled by Cargo.'
  $intel=Join-Path $copy 'intel-input.dll';Copy-Item -LiteralPath $Module -Destination $intel
  $target=if($kind-eq'manifest'){Join-Path $copy 'native/gp-host/Cargo.toml'}elseif($kind-eq'config-add'){Join-Path $copy '.cargo/config.toml'}else{$intel}
  $escaped=$target.Replace("'","''");$tools=Join-Path $scratch ('tools-'+$kind);New-Item -ItemType Directory -Path $tools|Out-Null
  $program="if(`$args -contains '--version'){Write-Output 'test-only Cargo'}else{`$p='$escaped';`$parent=Split-Path `$p -Parent;if(!(Test-Path -LiteralPath `$parent -PathType Container)){New-Item -ItemType Directory -Path `$parent|Out-Null};[IO.File]::AppendAllText(`$p,'# changed disposable input');Write-Output 'test result: ok. 1 passed; 0 failed; 0 ignored;'};`$global:LASTEXITCODE=0"
  Set-Content -LiteralPath (Join-Path $tools 'cargo.ps1') -Value $program
  $before=(Get-FileHash -LiteralPath (Join-Path $Repository 'native/gp-host/Cargo.toml')).Hash;$pathBefore=$env:PATH;$out=Join-Path $scratch ('changed-input-'+$kind)
  $extra=if($kind-eq'intel'){@{IntelModule=$intel}}else{@{}}
  $expected=if($kind-eq'manifest'){'*Test source changed*'}elseif($kind-eq'config-add'){'*census membership changed*'}else{'*Intel module changed*'}
  try{$env:PATH=$tools+[IO.Path]::PathSeparator+$env:PATH;{& $runner -Repository $copy -Output $out -Module $Module -FixtureCache $Cache @extra}|Should -Throw $expected;Test-Path -LiteralPath (Join-Path $out 'run.json')|Should -BeFalse;(Get-FileHash -LiteralPath (Join-Path $Repository 'native/gp-host/Cargo.toml')).Hash|Should -Be $before}
  finally{$env:PATH=$pathBefore}
 }
 It 'binds inherited CL and trailing _CL_ compiler flags in the fixture key' {
  $before=@{CL=Get-Item Env:CL -ErrorAction SilentlyContinue;_CL_=Get-Item Env:_CL_ -ErrorAction SilentlyContinue}
  try{
   $a=& $builder -Repository $Repository -Cache $Cache
   $env:CL=([string]$env:CL)+' /DGP_CACHE_FLAG_PROBE=1';$env:_CL_=([string]$env:_CL_)+' /DGP_CACHE_TRAILING_PROBE=1'
   $b=& $builder -Repository $Repository -Cache $Cache;$b.Key|Should -Not -Be $a.Key
   $data=Get-Content -LiteralPath $b.Manifest -Raw|ConvertFrom-Json;$data.config.cl_environment|Should -Match 'GP_CACHE_FLAG_PROBE';$data.config.trailing_cl_environment|Should -Match 'GP_CACHE_TRAILING_PROBE'
  }finally{foreach($name in @('CL','_CL_')){if($null-eq$before[$name]){Remove-Item -LiteralPath ('Env:'+$name) -ErrorAction SilentlyContinue}else{Set-Item -LiteralPath ('Env:'+$name) -Value $before[$name].Value}}}
 }

 It 'accepts the actual supported Cargo target layout without adding a marker' -Skip:(!$PlatformCargoTarget) {
  $metadata=Join-Path $PlatformCargoTarget '.rustc_info.json';$before=(Get-FileHash -LiteralPath $metadata).Hash;$marker=Test-Path -LiteralPath (Join-Path $PlatformCargoTarget 'CACHEDIR.TAG')
  $out=Join-Path $scratch 'platform-cargo-target'
  & $runner -Repository $Repository -Output $out -Module $Module -FixtureCache $Cache -CargoTarget $PlatformCargoTarget -OwnerOnly
  $result=Get-Content -LiteralPath (Join-Path $out 'run.json') -Raw|ConvertFrom-Json
  $result.cargo_target_layout.kind|Should -Be 'validated Cargo metadata/profile layout'
  $result.cargo_target_layout.profiles.Count|Should -BeGreaterThan 0
  (Get-FileHash -LiteralPath $metadata).Hash|Should -Be $before
  (Test-Path -LiteralPath (Join-Path $PlatformCargoTarget 'CACHEDIR.TAG'))|Should -Be $marker
 }
 It 'preserves and rejects unknown or malformed Cargo target: <kind>' -TestCases @(@{kind='unknown'},@{kind='marker-only'},@{kind='malformed-metadata'},@{kind='incomplete-profile'}) {
  param($kind)
  $target=Join-Path $scratch ('target-'+$kind);New-Item -ItemType Directory -Path $target|Out-Null
  $unknown=Join-Path $target 'unknown.txt';Set-Content -LiteralPath $unknown -Value 'preserve this directory';$hash=(Get-FileHash -LiteralPath $unknown).Hash
  if($kind-eq'marker-only'){Set-Content -LiteralPath (Join-Path $target 'CACHEDIR.TAG') -Value 'Signature: 8a477f597d28d172789f06886806bc55'}
  if($kind-eq'malformed-metadata'){Set-Content -LiteralPath (Join-Path $target '.rustc_info.json') -Value '{ malformed'}
  if($kind-eq'incomplete-profile'){@{rustc_fingerprint=1;outputs=@{identity=@{success=$true;code=0;stdout="rustc 1.99.1`nhost: x86_64-pc-windows-msvc"}}}|ConvertTo-Json -Depth 6|Set-Content -LiteralPath (Join-Path $target '.rustc_info.json');New-Item -ItemType Directory -Path (Join-Path $target 'debug/deps') -Force|Out-Null}
  {& $runner -Repository $Repository -Output (Join-Path $scratch ('rejected-'+$kind)) -Module $Module -FixtureCache $Cache -CargoTarget $target -OwnerOnly}|Should -Throw '*Unknown or malformed existing Cargo target preserved*'
  (Get-FileHash -LiteralPath $unknown).Hash|Should -Be $hash
 }

 It 'redirects optional Intel cache environment and restores caller values without GPU execution' {
  # OwnerOnly never loads the Intel input. The inert GP DLL is used solely to
  # exercise cache selection/restoration, not as an Intel provider qualification.
  $names=@('NEO_CACHE_DIR','VIENNACL_CACHE_PATH','SPICE_INTEL_HOST');$saved=@{}
  foreach($name in $names){$saved[$name]=Get-Item -LiteralPath ('Env:'+$name) -ErrorAction SilentlyContinue;Set-Item -LiteralPath ('Env:'+$name) -Value ('caller-'+$name)}
  try{
   $out=Join-Path $scratch 'intel-cache-environment'
   & $runner -Repository $Repository -Output $out -Module $Module -IntelModule $Module -FixtureCache $Cache -OwnerOnly
   $data=Get-Content -LiteralPath (Join-Path $out 'run.json') -Raw|ConvertFrom-Json
   $expected=Join-Path $out 'opencl-cache';Test-Path -LiteralPath $expected -PathType Container|Should -BeTrue
   $data.intel.neo_cache_dir|Should -Be $expected;$data.intel.viennacl_cache_path|Should -Be ($expected+[IO.Path]::DirectorySeparatorChar)
   $data.core_named_contracts.Count|Should -Be 0
   foreach($name in $names){(Get-Item -LiteralPath ('Env:'+$name)).Value|Should -Be ('caller-'+$name)}
   $badTarget=Join-Path $scratch 'unknown-intel-cache-target';New-Item -ItemType Directory -Path $badTarget|Out-Null
   {& $runner -Repository $Repository -Output (Join-Path $scratch 'intel-cache-failure') -Module $Module -IntelModule $Module -FixtureCache $Cache -CargoTarget $badTarget -OwnerOnly}|Should -Throw '*Unknown or malformed existing Cargo target preserved*'
   foreach($name in $names){(Get-Item -LiteralPath ('Env:'+$name)).Value|Should -Be ('caller-'+$name)}
  }finally{foreach($name in $names){if($null-eq$saved[$name]){Remove-Item -LiteralPath ('Env:'+$name) -ErrorAction SilentlyContinue}else{Set-Item -LiteralPath ('Env:'+$name) -Value $saved[$name].Value}}}
 }
 It 'removes optional Intel cache variables that were absent in the caller' {
  $names=@('NEO_CACHE_DIR','VIENNACL_CACHE_PATH');$saved=@{};foreach($name in $names){$saved[$name]=Get-Item -LiteralPath ('Env:'+$name) -ErrorAction SilentlyContinue;Remove-Item -LiteralPath ('Env:'+$name) -ErrorAction SilentlyContinue}
  try{& $runner -Repository $Repository -Output (Join-Path $scratch 'intel-cache-absent') -Module $Module -IntelModule $Module -FixtureCache $Cache -OwnerOnly;foreach($name in $names){Test-Path -LiteralPath ('Env:'+$name)|Should -BeFalse}}
  finally{foreach($name in $names){if($null-eq$saved[$name]){Remove-Item -LiteralPath ('Env:'+$name) -ErrorAction SilentlyContinue}else{Set-Item -LiteralPath ('Env:'+$name) -Value $saved[$name].Value}}}
 }
}
