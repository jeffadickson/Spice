#requires -Version 7.0
param([Parameter(Mandatory)][string]$Source,[Parameter(Mandatory)][string]$Output,[Parameter(Mandatory)][string]$Checkout,[Parameter(Mandatory)][string]$SourceCheckout,[Parameter(Mandatory)][string]$ProofInputs,[Parameter(Mandatory)][string]$BaselineModule)
$ErrorActionPreference='Stop'
foreach($directory in @($SourceCheckout)){if(!(Test-Path -LiteralPath $directory -PathType Container)){throw "Missing $directory"}}
if(!(Test-Path -LiteralPath $BaselineModule -PathType Leaf)){throw 'Missing baseline module'}
$artifactRoot=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
if(!(Test-Path -LiteralPath $artifactRoot -PathType Container)){throw 'Missing artifact root'}
if(![IO.Path]::GetFullPath($Output).StartsWith([IO.Path]::GetFullPath($artifactRoot).TrimEnd('\','/')+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){throw 'Output outside artifact root'}
foreach($d in @($Source,$Checkout,$ProofInputs,(Split-Path -Parent $Output))){if(!(Test-Path -LiteralPath $d -PathType Container)){throw "Missing $d"}}
if(Test-Path -LiteralPath $Output){throw 'Fresh fault output'}
$common=(& git -C $Checkout rev-parse --git-common-dir).Trim();$work=Join-Path (Split-Path -Parent $common) 'work';if(!(Test-Path -LiteralPath $work -PathType Container)){throw 'Missing canonical work'}
$lease=$null;$triage=$null
try{
 $lease=[IO.File]::Open((Join-Path $work 'endurance.lock'),'OpenOrCreate','ReadWrite','None');$triage=[IO.File]::Open((Join-Path $work 'mutation-survivor-triage.lock'),'OpenOrCreate','ReadWrite','None')
 New-Item -ItemType Directory -Path $Output|Out-Null
 @{runner=$PID;started=[DateTime]::UtcNow.ToString('o');lease_work=$work;scope='two selected manual implementation faults, not automated mutation score';runaway='native test children30s tree cleanup; serial builds; no RAM caps'}|ConvertTo-Json|Set-Content -LiteralPath (Join-Path $Output 'lease.json')
 $rows=@()
 foreach($name in @('bypass-dc-units','reverse-transient-port-sign')){
  $dir=Join-Path $Output $name;New-Item -ItemType Directory -Path $dir|Out-Null
  foreach($f in @('facade.c','proof.c','txl_experiment.h','Build.ps1')){Copy-Item -LiteralPath (Join-Path $Source $f) -Destination (Join-Path $dir $f)}
  $file=Join-Path $dir 'facade.c';$s=[IO.File]::ReadAllText($file)
  if($name-eq'bypass-dc-units'){$old='double q = value / divisor;';$new='double q = value; /* deliberate unit normalization fault */'}
  else{$old='slots[k].value};';$new='(!dc && slots[k].r>current_nodes && slots[k].c<=current_nodes) ? -slots[k].value : slots[k].value}; /* deliberate endpoint sign fault */'}
  if(!$s.Contains($old)){throw 'Fault location missing; no outcome'}
  [IO.File]::WriteAllText($file,$s.Replace($old,$new),[Text.UTF8Encoding]::new($false))
  $failure=$null;try{& (Join-Path $dir 'Build.ps1') -SourceCheckout $SourceCheckout -HostCheckout $Checkout -ProofInputs $ProofInputs -BaselineModule $BaselineModule -Output (Join-Path $dir 'build') -Run}catch{$failure=$_.Exception.Message}
  $exit=Join-Path $dir 'build/proof.exit.json';if(!(Test-Path -LiteralPath $exit -PathType Leaf)){throw 'Compile/setup failure is NOT a caught fault'}
  $e=Get-Content -LiteralPath $exit -Raw|ConvertFrom-Json
  if($e.timeout-or$e.exit-eq0){throw 'Fault not caught or censored; stop'}
  $rows+=@{fault=$name;status='caught by proof failure';exit=$e.exit;source_sha256=(Get-FileHash -LiteralPath $file).Hash;raw=(Join-Path $dir 'build/proof.stderr.log');failure=$failure}
 }
 $rows|ConvertTo-Json -Depth 5|Set-Content -LiteralPath (Join-Path $Output 'results.json')
}finally{if($triage){$triage.Dispose()};if($lease){$lease.Dispose()};if(Test-Path -LiteralPath $Output -PathType Container){[DateTime]::UtcNow.ToString('o')|Set-Content -LiteralPath (Join-Path $Output 'lease-released.txt')}}
