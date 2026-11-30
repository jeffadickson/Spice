#requires -Version 7.0
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Qualification,[Parameter(Mandatory)][string]$Corpus,
 [Parameter(Mandatory)][string]$QualificationAssemblyDirectory,[Parameter(Mandatory)][string]$Antlr,
 [Parameter(Mandatory)][string]$Worker,[Parameter(Mandatory)][string]$Ngspice,
 [Parameter(Mandatory)][string]$Output,[switch]$ReplayNativeGrid)
function Scalar($syntax,$scope){$v=[Simulator.Syntax.ParameterEvaluator]::EvaluateValue($catalog,$environment,$syntax,$scope);if($null -eq $v.Value -or ![double]::IsFinite($v.Value)){throw 'Unevaluated/nonfinite field'};return [double]$v.Value}
function Child($exe,$argsList,$cwd,$label){
 $info=[Diagnostics.ProcessStartInfo]::new($exe);$info.WorkingDirectory=$cwd;$info.UseShellExecute=$false;$info.CreateNoWindow=$true;$info.RedirectStandardOutput=$true;$info.RedirectStandardError=$true;foreach($arg in $argsList){$info.ArgumentList.Add($arg)}
 $watch=[Diagnostics.Stopwatch]::StartNew();$process=[Diagnostics.Process]::Start($info);$stdout=$process.StandardOutput.ReadToEndAsync();$stderr=$process.StandardError.ReadToEndAsync();$timeout=!$process.WaitForExit(30000);if($timeout){$process.Kill($true);$process.WaitForExit()};$stdout.GetAwaiter().GetResult()|Set-Content -LiteralPath (Join-Path $case "$label.stdout");$stderr.GetAwaiter().GetResult()|Set-Content -LiteralPath (Join-Path $case "$label.stderr");$code=$process.ExitCode;$process.Dispose();return @{exit=$code;timeout=$timeout;wall_ms=$watch.Elapsed.TotalMilliseconds}
}
function Save($state){@{state=$state;rows=$rows;qualification_sha256=(Get-FileHash -LiteralPath $Qualification).Hash.ToLowerInvariant();worker_sha256=(Get-FileHash -LiteralPath $Worker).Hash.ToLowerInvariant();ngspice_sha256=(Get-FileHash -LiteralPath $Ngspice).Hash.ToLowerInvariant();native_grid_diagnostic=$ReplayNativeGrid.IsPresent;scope='Independent SpiceSharpBSIM candidate DC assessment; not native product execution or repaired-original count'}|ConvertTo-Json -Depth 16|Set-Content -LiteralPath (Join-Path $Output 'summary.json')}

$ErrorActionPreference='Stop'
foreach($dir in @($Corpus,$QualificationAssemblyDirectory,(Split-Path $Output -Parent))){if(!(Test-Path -LiteralPath $dir -PathType Container)){throw "Missing directory: $dir"}}
foreach($file in @($Qualification,$Antlr,$Worker,$Ngspice)){if(!(Test-Path -LiteralPath $file -PathType Leaf)){throw "Missing file: $file"}}
if(Test-Path -LiteralPath $Output){throw 'Fresh output required'}
if([IO.Path]::GetPathRoot([IO.Path]::GetFullPath($Output)) -ne 'E:\'){throw 'Assessment outputs must remain E:'}
New-Item -ItemType Directory -Path $Output|Out-Null
[void][Reflection.Assembly]::LoadFrom($Antlr)
foreach($n in 'Simulator.Client','Simulator.Syntax','Simulator.Frontend','Simulator.RequestedQualification'){[void][Reflection.Assembly]::LoadFrom((Join-Path $QualificationAssemblyDirectory "$n.dll"))}
$priorTemp=$env:TEMP;$priorTmp=$env:TMP;$priorRaw=$env:SPICE_ASCIIRAWFILE
$rows=@();$summary=Get-Content -LiteralPath $Qualification -Raw|ConvertFrom-Json
try{
 $env:TEMP=$Output;$env:TMP=$Output;$env:SPICE_ASCIIRAWFILE='1'
 for($index=0;$index -lt $summary.rows.Count;$index++){
  $entry=$summary.rows[$index];if($entry.path -notmatch '/BSIM4_v4p82/') {continue}
  $case=Join-Path $Output ('case-{0:0000}' -f $index);New-Item -ItemType Directory -Path $case|Out-Null
  $original=[IO.Path]::GetFullPath((Join-Path $Corpus $entry.path))
  $corpusPrefix=[IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetFullPath($Corpus))+[IO.Path]::DirectorySeparatorChar
  if(!$original.StartsWith($corpusPrefix,[StringComparison]::OrdinalIgnoreCase)){throw 'Original escaped corpus root'}
  $expanded=Join-Path (Split-Path $Qualification -Parent) ('cases/{0:0000}/expanded.cir' -f $index)
  if(!(Test-Path -LiteralPath $original -PathType Leaf) -or !(Test-Path -LiteralPath $expanded -PathType Leaf)){throw 'Missing case input'}
  if((Get-FileHash -LiteralPath $original).Hash.ToLowerInvariant() -ne $entry.input_sha256){throw 'Original identity differs'}
  if((Get-FileHash -LiteralPath $expanded).Hash.ToLowerInvariant() -ne $entry.expanded_sha256){throw 'Expanded identity differs from frozen qualification'}
  foreach($source in $entry.sources){if(!(Test-Path -LiteralPath $source.path -PathType Leaf) -or (Get-FileHash -LiteralPath $source.path).Hash.ToLowerInvariant() -ne $source.sha256){throw 'Resolved source identity differs'}}
  $syntax=[Simulator.Syntax.DeckParser]::Parse((Get-Content -LiteralPath $expanded -Raw),$null,$false,$true)
  if($syntax.Status -ne 'accepted_structure' -or !$syntax.Declarations){throw 'Syntax unavailable'}
  $catalog=$syntax.Declarations;$environment=[Simulator.Syntax.ParameterEvaluator]::Evaluate($catalog)
  if(!$environment.Success){throw 'Parameter environment unavailable'}
  $temperature=27.;$temperatureCards=@($catalog.Cards|Where-Object{$null -ne $_.OperatingTemperature});if($temperatureCards.Count -gt 1){throw 'Ambiguous operating temperature'};if($temperatureCards.Count -eq 1){$temperature=Scalar $temperatureCards[0].OperatingTemperature 0};if($temperature -le -273.15){throw 'Invalid operating temperature'}
  foreach($card in $catalog.Cards){if($card.Name -in '.opt','.options','.option','.temp' -and $null -eq $card.OperatingTemperature -and !$card.ReportingOptionsOnly){throw 'Unrepresented candidate option'}}
  $binding=[Simulator.Syntax.InstanceBinder]::Bind($catalog)
  if($binding.Instances.Length -ne 1 -or !$binding.Complete -or $binding.Instances[0].Header.Family -ne 'M'){throw 'Expected exactly one bound MOS'}
  $instance=$binding.Instances[0];$model=$instance.Target
  $parameters=[ordered]@{};foreach($p in $model.Parameters){if(!$p.Name -or $parameters.Contains($p.Name)){throw 'Opaque/duplicate model field'};$parameters[$p.Name]=Scalar $p.Value $model.ScopeId}
  $instanceParameters=[ordered]@{};foreach($p in $instance.Header.Parameters){if(!$p.Name -or $instanceParameters.Contains($p.Name)){throw 'Opaque/duplicate instance field'};$instanceParameters[$p.Name]=Scalar $p.Value $instance.Header.ScopeId}
  $sources=@();foreach($p in $catalog.Primitives){if($p.Family -ne 'V' -or !$p.Supported -or $p.Excitation.Waveform){throw 'Unsupported candidate circuit primitive'};$sources+=@{name=$p.Name;p=$p.P.Text;n=$p.N.Text;value=(Scalar $p.Value $p.ScopeId)}}
  if($catalog.Analyses.Length -ne 1 -or $catalog.Analyses[0].Kind -ne 'dc'){throw 'Expected exactly one original DC sweep'}
  $analysis=$catalog.Analyses[0];$sweeps=@();for($k=0;$k -lt $analysis.Names.Length;$k++){$sweeps+=@{source=$analysis.Names[$k];start=(Scalar $analysis.Values[3*$k] 0);stop=(Scalar $analysis.Values[3*$k+1] 0);step=(Scalar $analysis.Values[3*$k+2] 0)}}
  $version=($model.Parameters|Where-Object Name -eq 'VERSION').Value.Text
  $job=@{original_path=$original;original_sha256=$entry.input_sha256;expanded_path=$expanded;expanded_sha256=(Get-FileHash -LiteralPath $expanded).Hash.ToLowerInvariant();model_name=$model.Name;polarity=$(if($model.ModelFamily -eq 'pmos'){-1}else{1});declared_version=$version;instance_name=$instance.Header.Name;ports=@($instance.Ports|ForEach-Object{$_.Actual.Text});model_parameters=$parameters;instance_parameters=$instanceParameters;sources=$sources;sweeps=$sweeps;temperature_celsius=$temperature}
  $nativeRun=Child $Ngspice @('-b','-a','-r',(Join-Path $case 'native.raw'),'-o',(Join-Path $case 'native.log'),$original) (Split-Path $original -Parent) 'ngspice'
  if($ReplayNativeGrid){
   if($nativeRun.exit -ne 0){throw 'Native grid unavailable'}
   $native=[Simulator.RequestedQualification.AsciiRaw]::Read((Get-Content -LiteralPath (Join-Path $case 'native.raw') -Raw));$replay=@()
   foreach($sweep in $sweeps){
    $source=@($sources|Where-Object name -eq $sweep.source);if($source.Count -ne 1){throw 'Ambiguous sweep source'}
    $names=@($native.Variables|ForEach-Object Name);$pi=$names.IndexOf('v('+$source[0].p+')');$ni=$names.IndexOf('v('+$source[0].n+')')
    if(($source[0].p -ne '0' -and $pi -lt 0) -or ($source[0].n -ne '0' -and $ni -lt 0)){throw 'Native source coordinate missing'}
    $points=[Collections.Generic.List[double]]::new();$seen=[Collections.Generic.HashSet[double]]::new()
    foreach($point in $native.Points){$pv=if($source[0].p -eq '0'){0.}else{$point[$pi].Real};$nv=if($source[0].n -eq '0'){0.}else{$point[$ni].Real};$value=$pv-$nv;if($seen.Add($value)){$points.Add($value)}}
    $replay+=,$points.ToArray()
   }
   $job.replay_points=$replay;$job.native_grid_sha256=(Get-FileHash -LiteralPath (Join-Path $case 'native.raw')).Hash.ToLowerInvariant()
  }
  $job|ConvertTo-Json -Depth 10|Set-Content -LiteralPath (Join-Path $case 'job.json')
  $workerRun=Child 'dotnet' @($Worker,(Join-Path $case 'job.json'),(Join-Path $case 'candidate.json')) $case 'candidate'
  $comparisons=@();$candidate=$null
  if(Test-Path -LiteralPath (Join-Path $case 'candidate.json') -PathType Leaf){$candidate=Get-Content -LiteralPath (Join-Path $case 'candidate.json') -Raw|ConvertFrom-Json}
  if($workerRun.exit -eq 0 -and $nativeRun.exit -eq 0 -and $candidate.status -eq 'executed'){
   $native=[Simulator.RequestedQualification.AsciiRaw]::Read((Get-Content -LiteralPath (Join-Path $case 'native.raw') -Raw))
   if($candidate.samples.Count -ne $native.Points.Length){$comparisons+=@{status='point_count_differs';candidate=$candidate.samples.Count;native=$native.Points.Length}}
   else{foreach($signal in $candidate.samples[0].PSObject.Properties.Name){
    $column=-1;for($j=0;$j -lt $native.Variables.Length;$j++){if($native.Variables[$j].Name -eq $signal){$column=$j;break}}
    if($column -lt 0){$comparisons+=@{signal=$signal;status='missing_native_signal'};continue}
    $absolute=if($signal.StartsWith('i(')){1e-9}else{1e-6};$failed=0;$max=0.
    for($j=0;$j -lt $native.Points.Length;$j++){$a=$candidate.samples[$j].$signal;$b=$native.Points[$j][$column].Real;if($null -eq $a -or ![double]::IsFinite($a) -or ![double]::IsFinite($b)){throw 'Missing/nonfinite comparison sample'};$delta=[math]::Abs($a-$b);$max=[math]::Max($max,$delta);if($delta -gt $absolute+1e-4*[math]::Abs($b)){$failed++}}
    $comparisons+=@{signal=$signal;status='compared';points=$native.Points.Length;failed=$failed;maximum_absolute_error=$max;absolute_tolerance=$absolute;relative_tolerance=1e-4}
   }}
  }
  if((Get-FileHash -LiteralPath $original).Hash.ToLowerInvariant() -ne $entry.input_sha256 -or (Get-FileHash -LiteralPath $expanded).Hash.ToLowerInvariant() -ne $entry.expanded_sha256){throw 'Case input changed during execution'}
  $rows+=@{path=$entry.path;input_sha256=$entry.input_sha256;candidate_run=$workerRun;native_run=$nativeRun;candidate_status=$candidate.status;refused_parameters=$candidate.refused;diagnostics=$candidate.diagnostics;candidate_points=$candidate.samples.Count;comparisons=$comparisons;counts_as_our_original_gain=$false}
  Save 'running'
 }
 Save 'completed'
}finally{$env:TEMP=$priorTemp;$env:TMP=$priorTmp;$env:SPICE_ASCIIRAWFILE=$priorRaw}
