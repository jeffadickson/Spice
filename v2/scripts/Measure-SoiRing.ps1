# ARCH-QUAL-040. Supplement the full signal comparison with unshifted
# output error and crossing times. A similar period cannot award agreement.
param([Parameter(Mandatory)][string]$Csv,[Parameter(Mandatory)][string]$Raw,[string]$WaveDiff,
      [ValidateSet(6,50)][int]$StopNs=50)
$ErrorActionPreference='Stop'
foreach($file in $Csv,$Raw){
    if(!(Test-Path -LiteralPath $file -PathType Leaf)){throw $file}
}
function Read-Finite([string]$field){
    $value=[double]::Parse($field,[cultureinfo]::InvariantCulture)
    if(![double]::IsFinite($value)){throw 'Nonfinite ring sample'}
    $value
}
function Add-Sample($trace,[double]$time,[double]$volts){
    $last=$trace.Time.Count-1
    if($last -ge 0){
        $prior=$trace.Time[$last]
        $v0=$trace.Volts[$last]
        if($time -le $prior){throw 'Non-increasing ring axis'}
        if($volts -ge 1 -and $v0 -lt 1){
            $cross=$prior+($time-$prior)*(1-$v0)/($volts-$v0)
            if($cross -ge 3e-9){$trace.Edges.Add($cross)}
        }elseif($volts -lt 1 -and $v0 -ge 1){
            # Use the same threshold convention in both directions. A
            # sampled plateau at 1 V belongs to the high state.
            $cross=$prior+($time-$prior)*(1-$v0)/($volts-$v0)
            if($cross -ge 3e-9){$trace.Falls.Add($cross)}
        }
    }
    $trace.Time.Add($time)
    $trace.Volts.Add($volts)
}
function New-Trace{
    @{Time=[Collections.Generic.List[double]]::new()
      Volts=[Collections.Generic.List[double]]::new()
      Falls=[Collections.Generic.List[double]]::new()
      Edges=[Collections.Generic.List[double]]::new()}
}
$native=New-Trace
$reference=New-Trace
foreach($row in Import-Csv -LiteralPath $Csv){
    Add-Sample $native (Read-Finite $row.time_s) (Read-Finite $row.'v(out)')
}
$lines=[IO.File]::ReadAllLines((Resolve-Path -LiteralPath $Raw).Path)
if($lines[4] -ne 'Flags: real' -or $lines[5] -notmatch '^No. Variables:\s+(\d+)'){throw 'Expected real RAW'}
$cols=[int]$Matches[1]
if($lines[6] -notmatch '^No. Points:\s+(\d+)'){throw 'Missing point count'}
$count=[int]$Matches[1]
if($cols -lt 2 -or $lines.Count -ne 9+$cols+$count*$cols -or $lines[8+$cols] -ne 'Values:' -or
   $lines[8] -notmatch '^\s*0\s+time\s+time\s*$'){throw 'Expected one complete transient'}
$out=@(for($j=1;$j -lt $cols;$j++){
    if($lines[8+$j] -match "^\s*$j\s+v\(out\)\s+voltage\s*$"){$j}
})
if($out.Count -ne 1){throw 'Missing or duplicate output'}
for($i=0;$i -lt $count;$i++){
    $offset=9+$cols+$i*$cols
    $pair=$lines[$offset].Trim() -split '\s+'
    if($pair.Count -ne 2 -or [int]$pair[0] -ne $i){throw 'Bad RAW row'}
    Add-Sample $reference (Read-Finite $pair[1]) (Read-Finite $lines[$offset+$out[0]])
}
# Require the caller to identify a shortened diagnostic. Never infer
# completion from the last row of a potentially aborted oracle file.
$stop=$StopNs * 1e-9
foreach($trace in $native,$reference){
    if($trace.Time.Count -lt 2 -or $trace.Time[0] -ne 0 -or
       [math]::Abs($trace.Time[-1]-$stop) -gt $stop * 1e-12){throw "Expected the complete $StopNs ns ring51 interval"}
}
$right=1
$sum=0.0
$lateSum=0.0
$lateCount=0
# Track the unshifted reference-grid error before the phase window.
# Missing threshold crossings and a zero peak have no event time.
$earlySum=0.0
$earlyPeak=0.0
$earlyTime=$null
$earlyFirst=$null
for($i=0;$i -lt $count;$i++){
    $t=$reference.Time[$i]
    while($right -lt $native.Time.Count-1 -and $native.Time[$right] -lt $t){$right++}
    $left=$right-1
    $weight=[math]::Clamp(($t-$native.Time[$left])/($native.Time[$right]-$native.Time[$left]),0.0,1.0)
    $errorV=$native.Volts[$left]+$weight*($native.Volts[$right]-$native.Volts[$left])-$reference.Volts[$i]
    $sum+=$errorV*$errorV
    if($t -ge 3e-9){$lateSum+=$errorV*$errorV;$lateCount++}
    else{
        $earlySum+=$errorV*$errorV
        $absolute=[math]::Abs($errorV)
        if($absolute -gt $earlyPeak){$earlyPeak=$absolute;$earlyTime=1e9*$t}
        if($null -eq $earlyFirst -and $absolute -gt 0.01){$earlyFirst=1e9*$t}
    }
}
if(![double]::IsFinite($sum)){throw 'RMS overflow'}
# Match by ordinal after startup. Pairing nearest edges can hide a
# cycle slip. Keep both counts and report signed native minus oracle.
$paired=[math]::Min($native.Edges.Count,$reference.Edges.Count)
$falls=[math]::Min($native.Falls.Count,$reference.Falls.Count)
$metrics=[pscustomobject]@{
    StartupFirst10mVNs=$earlyFirst
    StartupPeakVolts=$earlyPeak
    StartupPeakNs=$earlyTime
    StartupRmsVolts=[math]::Sqrt($earlySum/($count-$lateCount))
    NativeFalls=$native.Falls.Count
    ReferenceFalls=$reference.Falls.Count
    PairedFalls=$falls
    FirstFallLagPs=if($falls){1e12*($native.Falls[0]-$reference.Falls[0])}
    LastPairedFallLagPs=if($falls){1e12*($native.Falls[$falls-1]-$reference.Falls[$falls-1])}
    # Compare equal ordinal spans even when only one trace has an extra edge.
    RiseDriftPerCyclePs=if($paired -ge 2){
        1e12*(($native.Edges[$paired-1]-$native.Edges[0])-($reference.Edges[$paired-1]-$reference.Edges[0]))/($paired-1)
    }
    PostStartupRmsVolts=[math]::Sqrt($lateSum/$lateCount)
    PairedEdges=$paired
    FirstLagPs=if($paired){1e12*($native.Edges[0]-$reference.Edges[0])}
    LastPairedLagPs=if($paired){1e12*($native.Edges[$paired-1]-$reference.Edges[$paired-1])}
    ReferenceSamples=$count
    OutputRmsVolts=[math]::Sqrt($sum/$count)
    ReferenceEdges=$reference.Edges.Count
    NativeEdges=$native.Edges.Count
    ReferenceLastPeriodPs=if($reference.Edges.Count -ge 2){1e12*($reference.Edges[-1]-$reference.Edges[-2])}
    NativeLastPeriodPs=if($native.Edges.Count -ge 2){1e12*($native.Edges[-1]-$native.Edges[-2])}
}
# Optional WF-TOOLS-02 cross-check. Never upgrade a partial map to a pass.
if($WaveDiff){
    if(!(Test-Path -LiteralPath $WaveDiff -PathType Leaf)){throw 'Missing wavediff executable'}
    $PSNativeCommandUseErrorActionPreference=$false
    # The independent calculation samples at the reference knots. WaveDiff
    # otherwise uses a union grid, changing both the count and the RMS.
    $report=@(& $WaveDiff --spice $Csv $Raw --reference-grid)
    $code=$LASTEXITCODE
    if($code -notin 0,1 -or $report.Count -ne $cols -or
       $report[-1] -notmatch '^SPICE mismatches=(\d+)/(\d+)$'){throw 'Invalid wavediff report'}
    $missed=[long]$Matches[1]
    $total=[long]$Matches[2]
    if($total -ne [long]$count*($cols-1) -or $missed -gt $total -or
       (($code -eq 0) -ne ($missed -eq 0))){throw 'Inconsistent wavediff count or exit status'}
    $outputRow=@($report | Where-Object {$_ -match '^v\(out\) '})
    if($outputRow.Count -ne 1 -or $outputRow[0] -notmatch ' rms=(\S+) max='){throw 'Missing wavediff output RMS'}
    $other=Read-Finite $Matches[1]
    if([math]::Abs($other-$metrics.OutputRmsVolts) -gt 1e-12*[math]::Max(1,$other)){
        throw 'WaveDiff and independent output RMS disagree'
    }
    $metrics|Add-Member -NotePropertyName SignalMismatches -NotePropertyValue $missed
    $metrics|Add-Member -NotePropertyName SignalChecks -NotePropertyValue $total
}
$metrics
