# ARCH-QUAL-088. Compare with the unshifted, pre-bypass ARCH-QUAL-086
# envelope. A phase pass does not imply pointwise waveform agreement.
param([Parameter(Mandatory)][string]$WaveDiff,
      [Parameter(Mandatory)][string]$Arrow,
      [Parameter(Mandatory)][string]$Reference,
      [Parameter(Mandatory)][string]$Output,
      [ValidateSet("fd","dd","pd")][string]$Ring="fd",
      [switch]$GuardedBaseline)
$ErrorActionPreference='Stop'
$PSNativeCommandUseErrorActionPreference=$false
foreach($path in $WaveDiff,$Arrow,$Reference){
    if(!(Test-Path -LiteralPath $path -PathType Leaf)){throw $path}
}
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
# ARCH-QUAL-089. Lock the unshifted refined references and the 594449b
# drift and RMS ceilings. Preserve the original standalone FD comparison.
$spec=switch($Ring){
    fd { @{hash='9FFD026385FD0C657342EFBFAB81542F5F4288786E4126346C4A4DC872F8907B'
           points=25014; rises=22; drift=0.5223549892560743; rms=0.053438885574471323} }
    dd { @{hash='7A73B289FC76884EC7B5C402CD70752FD399DB9C68AC50ABFFC8BF81B2E7204E'
           points=16685; rises=20; drift=2.3965048487767744; rms=0.20460447534705503} }
    pd { @{hash='745BB92649BB74099EAB2DB706AE835A660F0168170AF878684915D2A56C95FC'
           points=25014; rises=31; drift=0.09505499635135987; rms=0.098577513387696825} }
}
if($Ring -eq 'fd' -and !$GuardedBaseline){
    $spec.drift=1.2633607211258524
    $spec.rms=0.12434725875517813
}
if((Get-FileHash -LiteralPath $Reference).Hash -ne $spec.hash){
    throw "Expected the archived refined 50 ns $Ring reference"
}
$plot=Join-Path $Output "$Ring.plot"
$json=Join-Path $Output "$Ring.json"
if((Test-Path -LiteralPath $plot) -or (Test-Path -LiteralPath $json)){throw 'Use fresh output'}
. "$PSScriptRoot/../scripts/RingPhase.ps1"
$options=@('--spice',$Arrow,$Reference,'--reference-grid','--reference-signals','--endpoint-ulp',
           '--rel','1e-4','--volts','1e-6','--amps','1e-9','--threads','2')
& $WaveDiff @options --json > $json
if($LASTEXITCODE -notin 0,1){throw 'WaveDiff comparison failed'}
$data=Get-Content -LiteralPath $json -Raw|ConvertFrom-Json
if($data.grid -ne 'reference' -or $data.aligned -ne $false -or $data.start -ne 0 -or
   $data.stop -ne 5e-8 -or $data.points -ne $spec.points -or $data.signals.Count -ne 1 -or
   $data.signals[0].name -ne 'v(out)' -or $null -eq $data.signals[0].rms){
    throw 'Incomplete ring waveform or unexpected signal map'
}
& $WaveDiff @options --plot 'v(out)' > $plot
if($LASTEXITCODE -notin 0,1){throw 'WaveDiff plot failed'}
$phase=Measure-RingPhase $plot $data.points $data.mismatches
$rms=[double]$data.signals[0].rms
if($phase.CandidateRises -ne $spec.rises -or $phase.ReferenceRises -ne $spec.rises -or $phase.Paired -ne $spec.rises -or
   $null -eq $phase.DriftPsPerCycle -or ![double]::IsFinite($phase.DriftPsPerCycle) -or
   [Math]::Abs($phase.DriftPsPerCycle) -gt $spec.drift -or
   ![double]::IsFinite($rms) -or $rms -lt 0 -or $rms -gt $spec.rms){
    throw "$Ring phase regression, pairs=$($phase.Paired), ps/cycle=$($phase.DriftPsPerCycle), RMS V=$rms"
}
[pscustomobject]@{DriftPsPerCycle=$phase.DriftPsPerCycle;RmsVolts=$rms;PointwiseMisses=$data.mismatches}
