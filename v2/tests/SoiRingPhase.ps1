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
& $measure -Csv $csv -Raw $raw -StopNs 6 | Out-Null
foreach($interval in 50,6){
    if($interval -eq 6){$short.Replace("6e-9","5.8e-9") | Set-Content -LiteralPath $raw -NoNewline}
    $rejected=$false
    try{& $measure -Csv $csv -Raw $raw -StopNs $interval | Out-Null}catch{$rejected=$true}
    if(!$rejected){throw "Accepted partial $interval ns interval"}
}
"Ordinal phase, explicit 6 ns selection, three malformed traces and two incomplete runs checked"
