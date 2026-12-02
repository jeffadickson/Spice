#requires -Version 7.0
[CmdletBinding()]
param(
 [Parameter(Mandatory)][string]$Provider,
 [Parameter(Mandatory)][string]$Oracle,
 [Parameter(Mandatory)][string]$Output
)
$ErrorActionPreference='Stop'
# Model-only reference qualification. Native-grid replay is explicitly a
# diagnostic, never a product runtime or newly agreeing original-deck result.
foreach($p in @($Provider,$Oracle)) {
 if(![IO.Path]::IsPathFullyQualified($p)-or!(Test-Path -LiteralPath $p -PathType Leaf)){throw 'Existing absolute trusted provider/oracle paths required'}
}
$root=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
foreach($p in @($root,(Split-Path $Output -Parent))) {
 if(!(Test-Path -LiteralPath $p -PathType Container)){throw "Missing existing directory: $p"}
}
$Output=[IO.Path]::GetFullPath($Output)
$prefix=[IO.Path]::GetFullPath($root).TrimEnd('\','/')+[IO.Path]::DirectorySeparatorChar
if(!$Output.StartsWith($prefix,[StringComparison]::OrdinalIgnoreCase)){throw 'Fresh output must be beneath the artifact root'}
if(Test-Path -LiteralPath $Output){throw 'Preserve existing evidence; use a fresh output directory'}
New-Item -ItemType Directory -Path $Output|Out-Null
foreach($name in @('Probe-LtraHistory.cs','Compare-LtraHistory.cs')) {
 if(!(Test-Path -LiteralPath (Join-Path $PSScriptRoot $name) -PathType Leaf)){throw "Missing maintained helper: $name"}
}
$repository=Split-Path $PSScriptRoot -Parent
if(!(Test-Path -LiteralPath $repository -PathType Container)){throw 'Missing source checkout'}
$previous=Get-Location
$saved=@{TEMP=$env:TEMP;TMP=$env:TMP}
try {
 Set-Location -LiteralPath $repository # Respect the repository SDK pin for file-based helpers.
 $env:TEMP=$Output;$env:TMP=$Output
 foreach($case in @(@{Name='lc';R=0},@{Name='rlc';R=10})) {
  $dataLeaf=$case.Name+'-ngspice.dat'
  $data=Join-Path $Output $dataLeaf
  $deck=@"
Authored matched source and load history reference; not an original corpus gain
Vdrive source 0 PWL(0 0 .5n 0 1n 1 20n 1)
Rsource source input 50
Oline input 0 output 0 wave
Rload output 0 50
.model wave ltra r=$($case.R) l=2.5e-7 c=1e-10 g=0 len=1 rel=1 abs=1 steplimit compactrel=1e-3 compactabs=1e-12
.tran .1n 20n 0 .1n
.control
set wr_singlescale
set wr_vecnames
set numdgt=17
run
wrdata $dataLeaf v(input) v(output) i(vdrive)
quit 0
.endc
.end
"@
  $inputFile=Join-Path $Output ($case.Name+'-ngspice.cir')
  $log=Join-Path $Output ($case.Name+'-ngspice.log')
  Set-Content -LiteralPath $inputFile -Value $deck
  $info=[Diagnostics.ProcessStartInfo]::new([IO.Path]::GetFullPath($Oracle))
  $info.UseShellExecute=$false;$info.CreateNoWindow=$true;$info.WorkingDirectory=$Output
  $info.RedirectStandardOutput=$true;$info.RedirectStandardError=$true
  foreach($arg in @('-b','-o',$log,$inputFile)){$info.ArgumentList.Add($arg)}
  $process=[Diagnostics.Process]::new();$process.StartInfo=$info
  try {
   [void]$process.Start();$stdout=$process.StandardOutput.ReadToEndAsync();$stderr=$process.StandardError.ReadToEndAsync()
   if(!$process.WaitForExit(30000)){$process.Kill($true);$process.WaitForExit();throw 'Native reference exceeded30seconds'}
   Set-Content -LiteralPath (Join-Path $Output ($case.Name+'-stdout.log')) -Value $stdout.GetAwaiter().GetResult()
   Set-Content -LiteralPath (Join-Path $Output ($case.Name+'-stderr.log')) -Value $stderr.GetAwaiter().GetResult()
   if($process.ExitCode-ne0-or!(Test-Path -LiteralPath $data -PathType Leaf)){throw "Native reference failed: $log"}
  }finally{$process.Dispose()}
 }
 foreach($mode in @('fixed','native')) {
  & dotnet run --file (Join-Path $PSScriptRoot 'Probe-LtraHistory.cs') --artifacts-path (Join-Path $Output 'probe-build') -- $Provider $Output $mode *> (Join-Path $Output ("probe-$mode.log"))
  if($LASTEXITCODE){throw "Native model replay failed: probe-$mode.log"}
  & dotnet run --file (Join-Path $PSScriptRoot 'Compare-LtraHistory.cs') --artifacts-path (Join-Path $Output 'compare-build') -- $Output $mode *> (Join-Path $Output ("compare-$mode.log"))
  if($LASTEXITCODE){throw "Reference comparison failed: compare-$mode.log"}
 }
 $native=Get-Content -LiteralPath (Join-Path $Output 'native-history-native-comparison.json') -Raw|ConvertFrom-Json
 $fixed=Get-Content -LiteralPath (Join-Path $Output 'native-history-fixed-comparison.json') -Raw|ConvertFrom-Json
 $nativeFailures=($native.signals|Measure-Object -Property failures -Sum).Sum
 $fixedFailures=($fixed.signals|Measure-Object -Property failures -Sum).Sum
 $sourceFiles=@((Join-Path $Output 'lc-ngspice.cir'),(Join-Path $Output 'rlc-ngspice.cir'),$PSCommandPath,(Join-Path $PSScriptRoot 'Probe-LtraHistory.cs'),(Join-Path $PSScriptRoot 'Compare-LtraHistory.cs'))
 $manifest=[ordered]@{
  state=if($nativeFailures-ne0){'native_replay_failed'}elseif($fixedFailures-ne0){'completed_with_fixed_grid_differences'}else{'completed_model_only_comparison'}
  native_grid_failures=$nativeFailures;fixed_grid_failures=$fixedFailures
  scope='Model-only boundary with independent terminated-line equations. Oracle-grid replay diagnoses constitutive reuse; fixed-grid differences remain. No product or original-deck gains.'
  module=[IO.Path]::GetFullPath($Provider);module_sha256=(Get-FileHash -LiteralPath $Provider).Hash.ToLowerInvariant()
  oracle=[IO.Path]::GetFullPath($Oracle);oracle_sha256=(Get-FileHash -LiteralPath $Oracle).Hash.ToLowerInvariant()
  sdk=(& dotnet --version);helper_mode='JIT qualification apps; NativeAOT/line/branch helper coverage unmeasured'
  inputs=@($sourceFiles|ForEach-Object {@{path=$_;sha256=(Get-FileHash -LiteralPath $_).Hash.ToLowerInvariant()}})
 }
 $manifest|ConvertTo-Json -Depth 7|Set-Content -LiteralPath (Join-Path $Output 'summary.json')
 if($nativeFailures-ne0){throw 'Native-grid constitutive replay did not agree; preserve failed evidence'}
 Write-Output (Join-Path $Output 'summary.json')
}finally{$env:TEMP=$saved.TEMP;$env:TMP=$saved.TMP;if(Test-Path -LiteralPath $previous.Path -PathType Container){Set-Location -LiteralPath $previous.Path}}
