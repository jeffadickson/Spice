# ARCH-QUAL-041. Reproducible timing checks without a provider installation.
param([Parameter(Mandatory)][string]$Output,[string]$WaveDiff)
$ErrorActionPreference='Stop'
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
$csv=Join-Path $Output 'lag.csv'
$raw=Join-Path $Output 'lag.raw'
if((Test-Path -LiteralPath $csv) -or (Test-Path -LiteralPath $raw)){throw 'Use fresh output'}
$measure=Join-Path $PSScriptRoot '../scripts/Measure-SoiRing.ps1'
# Two reference crossings at 4 and 14 ns, three delayed native edges.
$rows=@('time_s,v(out)','0,0','4e-9,0','6e-9,2','8e-9,0','15e-9,0','17e-9,2','19e-9,0','21e-9,2','50e-9,0')
$rows|Set-Content -LiteralPath $csv
@('Title: lag','Date: test','Command: fixture','Plotname: Transient Analysis','Flags: real','No. Variables: 2',
  'No. Points: 6','Variables:','0 time time','1 v(out) voltage','Values:',
  '0 0','0','1 3e-9','0','2 5e-9','2','3 13e-9','0','4 15e-9','2','5 50e-9','0') |
    Set-Content -LiteralPath $raw
$m=& $measure -Csv $csv -Raw $raw -WaveDiff $WaveDiff
if($WaveDiff -and ($m.SignalChecks -ne 6 -or $m.SignalMismatches -le 0)){throw "Missing full signal result"}
if($m.ReferenceEdges -ne 2 -or $m.NativeEdges -ne 3 -or $m.PairedEdges -ne 2 -or
   [math]::Abs($m.FirstLagPs-1000) -gt 1e-8 -or [math]::Abs($m.LastPairedLagPs-2000) -gt 1e-8 -or
   $m.OutputRmsVolts -le 0){throw 'Incorrect crossing count, ordinal lag or RMS'}
# Native falls at 7, 18 and 35.5 ns. Oracle falls at 9 and 32.5 ns.
# The third native pulse cannot replace the second in the comparison.
if($m.NativeFalls -ne 3 -or $m.ReferenceFalls -ne 2 -or $m.PairedFalls -ne 2 -or
   [math]::Abs($m.FirstFallLagPs+2000) -gt 1e-8 -or
   [math]::Abs($m.LastPairedFallLagPs+14500) -gt 1e-8 -or
   [math]::Abs($m.RiseDriftPerCyclePs-1000) -gt 1e-8 -or
   [math]::Abs($m.PostStartupRmsVolts-$m.OutputRmsVolts*[math]::Sqrt(6/5)) -gt 1e-12){
    throw 'Incorrect falling-edge timing, cycle drift or post-startup RMS'
}
if($null -ne $m.StartupFirst10mVNs -or $null -ne $m.StartupPeakNs -or $m.StartupRmsVolts -ne 0){
    throw 'Fabricated startup event'
}
# Inject a known signed discrepancy at t=0, then restore the original fixture.
$rows[1]='0,-0.125'
$rows|Set-Content -LiteralPath $csv
$early=& $measure -Csv $csv -Raw $raw
if($early.StartupPeakVolts -ne 0.125 -or $early.StartupRmsVolts -ne 0.125 -or
    $early.StartupPeakNs -ne 0 -or $early.StartupFirst10mVNs -ne 0 -or
    $early.PostStartupRmsVolts -eq 0){throw 'Startup measurement failed'}
$rows[1]='0,0'
foreach($last in '49e-9,0','21e-9,0','50e-9,NaN'){
    $rows[-1]=$last
    $rows|Set-Content -LiteralPath $csv
    $rejected=$false
    try{& $measure -Csv $csv -Raw $raw|Out-Null}catch{$rejected=$true}
    if(!$rejected){throw "Accepted malformed sample $last"}
}
# Matching truncated files are still incomplete. A shorter interval
# requires explicit selection and must finish at the requested stop.
@("time_s,v(out)","0,0","6e-9,2") | Set-Content -LiteralPath $csv
$short=(Get-Content -LiteralPath $raw -Raw).Replace("50e-9","6e-9").Replace("13e-9","5.2e-9").Replace("15e-9","5.5e-9")
$short | Set-Content -LiteralPath $raw -NoNewline
$single=& $measure -Csv $csv -Raw $raw -StopNs 6
if($single.PairedEdges -ne 1 -or $null -ne $single.RiseDriftPerCyclePs -or
   $single.PairedFalls -ne 0 -or $null -ne $single.LastPairedFallLagPs){
    throw 'Missing edges cannot imply zero drift or zero falling lag'
}
foreach($interval in 50,6){
    if($interval -eq 6){$short.Replace("6e-9","5.8e-9") | Set-Content -LiteralPath $raw -NoNewline}
    $rejected=$false
    try{& $measure -Csv $csv -Raw $raw -StopNs $interval | Out-Null}catch{$rejected=$true}
    if(!$rejected){throw "Accepted partial $interval ns interval"}
}
"Ordinal phase, explicit 6 ns selection, three malformed traces and two incomplete runs checked"

# Exercise the same WaveDiff plot reader used for Arrow and multi-plot PD.
. "$PSScriptRoot/../scripts/RingPhase.ps1"
$plot=Join-Path $Output 'edge.plot'
if(Test-Path -LiteralPath $plot){throw 'Use a fresh phase plot'}
$fixture=@('plot s V v(out) 4 0','0 0 0 0','4e-9 0 2 1','6e-9 2 2 0',
    '8e-9 0 0 0','10e-9 0 2 1','14e-9 2 2 0','16e-9 0 2 1','18e-9 2 0 1')
# Rising crossings at 2 ns (excluded) and 9 ns in the reference.
$fixture|Set-Content -LiteralPath $plot
$m=Measure-RingPhase $plot 8 4
if($m.CandidateRises -ne 3 -or $m.ReferenceRises -ne 1 -or
    [math]::Abs($m.FirstLagPs+4000) -gt 1e-7 -or $null -ne $m.DriftPsPerCycle){throw 'Lost cycle or invented drift'}
$fixture[1]='3e-9 0 0 0'
$fixture|Set-Content -LiteralPath $plot
$m=Measure-RingPhase $plot 8 4
if($m.Paired -ne 2 -or [math]::Abs($m.DriftPsPerCycle-1500) -gt 1e-7){throw 'Wrong drift'}
foreach($bad in '3e-9 0 2 1','4e-9 NaN 2 1','4e-9 0 2 0'){
    $fixture[2]=$bad
    $fixture|Set-Content -LiteralPath $plot
    $rejected=$false
    try{Measure-RingPhase $plot 8 4|Out-Null}catch{$rejected=$true}
    if(!$rejected){throw "Accepted bad point $bad"}
}
