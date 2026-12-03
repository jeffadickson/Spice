#requires -Version 7.0
param([Parameter(Mandatory)][string]$SourceCheckout,[Parameter(Mandatory)][string]$HostCheckout,[Parameter(Mandatory)][string]$ProofInputs,[Parameter(Mandatory)][string]$BaselineModule,[Parameter(Mandatory)][string]$Output,[switch]$Run)
$ErrorActionPreference='Stop'
foreach($d in @($SourceCheckout,$HostCheckout,$ProofInputs,(Split-Path -Parent $Output))){if(!(Test-Path -LiteralPath $d -PathType Container)){throw "Missing $d"}}
if(!(Test-Path -LiteralPath $BaselineModule -PathType Leaf)){throw 'Missing historical baseline module'};;
if(Test-Path -LiteralPath $Output){throw 'Fresh output required'}
if((& git -C $SourceCheckout rev-parse HEAD).Trim()-ne'e8285746c73a8229cf922487c8ccfcf6bea61bce'){throw 'Source pin'}
if(& git -C $SourceCheckout status --porcelain -- src/spicelib/devices/txl src/include/ngspice COPYING){throw 'Modified source inputs'}
$root=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
if(!(Test-Path -LiteralPath $root -PathType Container)){throw 'Missing artifact root'}
if(![IO.Path]::GetFullPath($Output).StartsWith([IO.Path]::GetFullPath($root).TrimEnd('\','/')+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){throw 'Output outside artifact root'}
New-Item -ItemType Directory -Path $Output|Out-Null
foreach($d in @('code','tmp','include/ngspice')){New-Item -ItemType Directory -Path (Join-Path $Output $d)-Force|Out-Null}
$native=@('txlsetup.c','txlload.c','txldefs.h','txlext.h');$owned=@('facade.c','proof.c','txl_experiment.h')
foreach($f in $native){Copy-Item -LiteralPath (Join-Path $SourceCheckout "src/spicelib/devices/txl/$f") -Destination (Join-Path $Output 'code')}
foreach($f in $owned){Copy-Item -LiteralPath (Join-Path $PSScriptRoot $f) -Destination (Join-Path $Output 'code')}
Copy-Item -LiteralPath (Join-Path $ProofInputs 'terminated-history.full17.h') -Destination (Join-Path $Output 'code/terminated-history.h')
Copy-Item -LiteralPath (Join-Path $ProofInputs 'shared-history.h') -Destination (Join-Path $Output 'code/shared-history.h')
Copy-Item -LiteralPath (Join-Path $SourceCheckout 'COPYING') -Destination (Join-Path $Output 'NGSPICE-COPYING.txt')
Copy-Item -LiteralPath (Join-Path $HostCheckout 'evaluation/Bsim482.Kernel/include/ngspice/config.h') -Destination (Join-Path $Output 'include/ngspice')
$inputs=@($native|ForEach-Object{@{path=$_;sha256=(Get-FileHash -LiteralPath (Join-Path $Output "code/$_")).Hash.ToLowerInvariant()}})
$canonical=($inputs|ForEach-Object{"$($_.path):$($_.sha256)"})-join"`n"
$modelHash=[Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($canonical))).ToLowerInvariant()
$facadeHash=(Get-FileHash -LiteralPath (Join-Path $PSScriptRoot 'facade.c')).Hash.ToLowerInvariant()
@("#define TXL_MODEL_HASH `"$modelHash`"","#define TXL_FACADE_HASH `"$facadeHash`"")|Set-Content -LiteralPath (Join-Path $Output 'code/producer_hash.h') -Encoding ascii
$saveTemp=$env:TEMP;$saveTmp=$env:TMP
try{
 $env:TEMP=Join-Path $Output 'tmp';$env:TMP=$env:TEMP
 . (Join-Path $HostCheckout 'scripts/HostTools.ps1');Import-SpiceMsvc
 Push-Location -LiteralPath (Join-Path $Output 'code')
 try{
  & cl.exe /nologo /std:c11 /O2 /W4 /showIncludes /D_CRT_SECURE_NO_WARNINGS "/I$Output/include" "/I$SourceCheckout/src/include" /LD facade.c /Fe:spice_txl_experiment.dll *> (Join-Path $Output 'compile.log');if($LASTEXITCODE){throw 'Facade compile failed'}
  & cl.exe /nologo /std:c11 /O2 /W4 /D_CRT_SECURE_NO_WARNINGS /DTXL_ENABLE_PROOF_HOOKS "/I$Output/include" "/I$SourceCheckout/src/include" /LD facade.c /Fe:spice_txl_proof.dll *> (Join-Path $Output 'proof-dll-compile.log');if($LASTEXITCODE){throw 'Proof DLL compile failed'}
  & cl.exe /nologo /std:c11 /O2 /W4 /D_CRT_SECURE_NO_WARNINGS proof.c /Fe:proof.exe *> (Join-Path $Output 'proof-compile.log');if($LASTEXITCODE){throw 'Proof compile failed'}
 }finally{Pop-Location}
 if($Run){
  $si=[Diagnostics.ProcessStartInfo]::new((Join-Path $Output 'code/proof.exe'));$si.ArgumentList.Add((Join-Path $Output 'code/spice_txl_experiment.dll'));$si.ArgumentList.Add((Join-Path $Output 'code/spice_txl_proof.dll'));$si.ArgumentList.Add($BaselineModule);$si.UseShellExecute=$false;$si.CreateNoWindow=$true;$si.RedirectStandardOutput=$true;$si.RedirectStandardError=$true;$watch=[Diagnostics.Stopwatch]::StartNew();$child=[Diagnostics.Process]::Start($si);$o=$child.StandardOutput.ReadToEndAsync();$e=$child.StandardError.ReadToEndAsync();$timeout=$false
  try{if(!$child.WaitForExit(30000)){$timeout=$true;$child.Kill($true);$child.WaitForExit()};$o.GetAwaiter().GetResult()|Set-Content -LiteralPath (Join-Path $Output 'proof.stdout.log');$e.GetAwaiter().GetResult()|Set-Content -LiteralPath (Join-Path $Output 'proof.stderr.log');@{pid=$child.Id;exit=$child.ExitCode;timeout=$timeout;seconds=$watch.Elapsed.TotalSeconds}|ConvertTo-Json|Set-Content -LiteralPath (Join-Path $Output 'proof.exit.json');if($timeout-or$child.ExitCode){throw 'Proof boundary failed; stop/minimize'}}finally{if(!$child.HasExited){$child.Kill($true);$child.WaitForExit()};$child.Dispose()}
 }
 # Record the actual production include closure, not a guessed header list.
 # This MSVC profile uses English /showIncludes; another locale must fail
 # explicitly instead of silently claiming a complete dependency census.
 $dependencies=@(Get-Content -LiteralPath (Join-Path $Output 'compile.log')|ForEach-Object{
  if($_ -match '^Note: including file:\s*(.+)$'){[IO.Path]::GetFullPath($Matches[1].Trim())}
 }|Sort-Object -Unique|ForEach-Object{
  if(!(Test-Path -LiteralPath $_ -PathType Leaf)){throw 'Compiled dependency missing'}
  @{path=$_;sha256=(Get-FileHash -LiteralPath $_).Hash.ToLowerInvariant()}
 })
 foreach($name in @('cktdefs.h','config.h','producer_hash.h','txldefs.h')){
  if(!($dependencies|Where-Object{[IO.Path]::GetFileName($_.path)-eq$name})){throw 'Incomplete production include census'}
 }
 $compiler=(Get-Command cl.exe).Source
 @{scope='private model-only ABI';version='0x00010001';production_proof_hooks=$false;dc_voltage_row_transform='divide actual TXLibr2 row by checked finite positive native R*length, reject nonzero subnormal/nonfinite';baseline_module_sha256=(Get-FileHash -LiteralPath $BaselineModule).Hash;proof_dll_sha256=(Get-FileHash -LiteralPath (Join-Path $Output 'code/spice_txl_proof.dll')).Hash;native_pin='e8285746c73a8229cf922487c8ccfcf6bea61bce';model_hash_algorithm='SHA256 UTF8 of LF-joined orderedfilename:lowerhexSHA256, no trailingnewline';model_sources_sha256=$modelHash;facade_sha256=$facadeHash;inputs=$inputs;owned=@($owned|ForEach-Object{@{path=$_;sha256=(Get-FileHash -LiteralPath (Join-Path $PSScriptRoot $_)).Hash}});dll_sha256=(Get-FileHash -LiteralPath (Join-Path $Output 'code/spice_txl_experiment.dll')).Hash;compiler=$compiler;compiler_sha256=(Get-FileHash -LiteralPath $compiler).Hash;compiled_dependencies=$dependencies;config_sha256=(Get-FileHash -LiteralPath (Join-Path $Output "include/ngspice/config.h")).Hash;flags='/std:c11 /O2 /W4 /showIncludes /LD';windows_only=$true}|ConvertTo-Json -Depth 6|Set-Content -LiteralPath (Join-Path $Output 'manifest.json') -Encoding utf8
}finally{$env:TEMP=$saveTemp;$env:TMP=$saveTmp}
