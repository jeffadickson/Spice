# ARCH-QUAL-088. Compare with the unshifted, pre-bypass ARCH-QUAL-086
# envelope. A phase pass does not imply pointwise waveform agreement.
param([Parameter(Mandatory)][string]$WaveDiff,
      [Parameter(Mandatory)][string]$Arrow,
      [Parameter(Mandatory)][string]$Reference,
      [Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
$PSNativeCommandUseErrorActionPreference=$false
foreach($path in $WaveDiff,$Arrow,$Reference){
    if(!(Test-Path -LiteralPath $path -PathType Leaf)){throw $path}
}
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
if((Get-FileHash -LiteralPath $Reference).Hash -ne '9FFD026385FD0C657342EFBFAB81542F5F4288786E4126346C4A4DC872F8907B'){
    throw 'Expected the archived refined 50 ns FD reference'
}
$plot=Join-Path $Output 'fd.plot'
$json=Join-Path $Output 'fd.json'
if((Test-Path -LiteralPath $plot) -or (Test-Path -LiteralPath $json)){throw 'Use fresh output'}
. "$PSScriptRoot/../scripts/RingPhase.ps1"
$options=@('--spice',$Arrow,$Reference,'--reference-grid','--reference-signals','--endpoint-ulp',
           '--rel','1e-4','--volts','1e-6','--amps','1e-9','--threads','2')
& $WaveDiff @options --json > $json
if($LASTEXITCODE -notin 0,1){throw 'WaveDiff comparison failed'}
$data=Get-Content -LiteralPath $json -Raw|ConvertFrom-Json
if($data.grid -ne 'reference' -or $data.aligned -ne $false -or $data.start -ne 0 -or
   $data.stop -ne 5e-8 -or $data.points -ne 25014 -or $data.signals.Count -ne 1 -or
   $data.signals[0].name -ne 'v(out)' -or $null -eq $data.signals[0].rms){
    throw 'Incomplete FD waveform or unexpected signal map'
}
& $WaveDiff @options --plot 'v(out)' > $plot
if($LASTEXITCODE -notin 0,1){throw 'WaveDiff plot failed'}
$phase=Measure-RingPhase $plot $data.points $data.mismatches
$rms=[double]$data.signals[0].rms
if($phase.CandidateRises -ne 22 -or $phase.ReferenceRises -ne 22 -or $phase.Paired -ne 22 -or
   $null -eq $phase.DriftPsPerCycle -or ![double]::IsFinite($phase.DriftPsPerCycle) -or
   [Math]::Abs($phase.DriftPsPerCycle) -gt 1.2633607211258524 -or
   ![double]::IsFinite($rms) -or $rms -lt 0 -or $rms -gt 0.12434725875517813){
    throw "FD phase regression, pairs=$($phase.Paired), ps/cycle=$($phase.DriftPsPerCycle), RMS V=$rms"
}
[pscustomobject]@{DriftPsPerCycle=$phase.DriftPsPerCycle;RmsVolts=$rms;PointwiseMisses=$data.mismatches}
