# ARCH-QUAL-090. Validate the original ring profiles before comparing
# solver work. The unshifted phase check remains mandatory for each run.
param([Parameter(Mandatory)][string]$WaveDiff,
      [Parameter(Mandatory)][string]$NativeRoot,
      [Parameter(Mandatory)][string]$Reference,
      [Parameter(Mandatory)][string]$Output,
      [string]$Prefix='final',
      [switch]$ForecastBaseline)
$ErrorActionPreference='Stop'
foreach($dir in $NativeRoot,$Reference,$Output){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
# Original inputs and profile counts from 594449b. The initial point is
# a sample but not an accepted time interval. PD also requests DC.
$cases=@(
    @{id='fd';raw='fd';hash='D1210B755C144F5239A4EA447DACD5C334480C6EDCA51A2C1466FE0E48974CF4'
      steps=23184;retries=8092;iterations=108327;calls=9761198}
    @{id='dd';raw='dd3';hash='A6454F2A8E4B4EBFC62F3A36281511C6C3CD0AFCD87EE104D2CC39F55BEFFFEC'
      steps=44194;retries=17882;iterations=213754;calls=17959786}
    @{id='pd';raw='pd-base';hash='02FAD30229AA1CD78BF9E02F758C21C28A9C566006F476C94B4712DCA7E8462B'
      steps=49434;retries=19785;iterations=246343;calls=21528707}
)
# ARCH-QUAL-091. DD used the forecast at 7b25ed0. Keep this
# stricter reference separate so historical comparisons remain reproducible.
if($ForecastBaseline){
    $dd=$cases[1]
    $dd.steps=44153
    $dd.retries=16197
    $dd.iterations=204663
    $dd.calls=16968597
}
$binary=$null
$rows=foreach($spec in $cases){
    $id=$spec.id
    $dir=Join-Path $NativeRoot "$Prefix-$id"
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
    $run=@(Import-Csv -LiteralPath "$dir/times.csv"|Where-Object {$_.deck -eq $id -and $_.tool -eq 'native'})
    if($run.Count -ne 1 -or $run[0].exit -ne '0' -or $run[0].timeout -ne 'False' -or
       $run[0].hash -ne $spec.hash -or $run[0].binary -notmatch '^[0-9a-f]{64}$' -or
       ($binary -and $binary -ne $run[0].binary)){throw "Inconsistent $id run provenance"}
    # A charge-only recording or a missing bypass flag changes the
    # accuracy/work tradeoff and cannot be compared to this baseline.
    $flags=$run[0].args -split '\s+'
    foreach($required in '--btf-amd-order','--reuse-soi-stamps','--soi-warm-start','--soi-certify','--soi-local-bypass','--soi-step-control','--profile-transient','--arrow'){
        if($required -notin $flags){throw "Missing $id option $required"}
    }
    if('--soi-charge-lte' -in $flags){throw "Missing $id voltage guard"}
    $binary=$run[0].binary
    $stem="$dir/$id-native"
    $a=(Get-Content -LiteralPath "$stem.json" -Raw|ConvertFrom-Json).analyses
    $pd=$id -eq 'pd'
    if($a.Count -ne (1+[int]$pd) -or ($pd -and ($a[0].kind -ne 'dc' -or $a[0].points -ne 201))){
        throw "Unexpected analyses for $id"
    }
    $tr=$a[-1]
    $p=$tr.profile
    foreach($count in $tr.accepted_steps,$tr.rejected_steps,$p.attempts,$p.iterations,$p.osdi_calls){
        if($count -isnot [long] -or $count -lt 0){throw "Missing or invalid $id counter"}
    }
    if($tr.kind -ne 'tran' -or $tr.soi_step_control -ne $true -or $tr.accepted_steps -lt 1 -or
       $tr.samples -ne $tr.accepted_steps+1 -or $p.attempts -ne $tr.accepted_steps+$tr.rejected_steps -or
       $p.iterations -lt $tr.accepted_steps -or $p.osdi_calls -lt 1){throw "Incomplete $id profile"}
    $gear=$null
    if('--soi-gear3' -in $flags){
        $gear=$tr.soi_gear3_steps
        if($gear -isnot [long] -or $gear -le 0 -or $gear -gt $tr.accepted_steps){
            throw "No verified Gear3 intervals for $id"
        }
    }elseif($null -ne $tr.soi_gear3_steps){throw "Unexpected Gear3 telemetry for $id"}
    $phase=& "$PSScriptRoot/SoiFdPhase.ps1" -WaveDiff $WaveDiff -Ring $id -GuardedBaseline -Output $Output -Arrow "$stem.arrow" -Reference "$Reference/$($spec.raw).raw"
    if($ForecastBaseline -and $id -eq 'dd' -and
       ([Math]::Abs($phase.DriftPsPerCycle) -gt 2.379513686049815 -or $phase.RmsVolts -gt 0.20319871738946704)){
        throw "DD regression against the 7b25ed0 forecast baseline"
    }
    [pscustomobject]@{Ring=$id;Gear3Steps=$gear;AcceptedDelta=$tr.accepted_steps-$spec.steps
        RetryDelta=$tr.rejected_steps-$spec.retries;AttemptDelta=$p.attempts-$spec.steps-$spec.retries
        IterationDelta=$p.iterations-$spec.iterations;CallDelta=$p.osdi_calls-$spec.calls
        DriftPs=$phase.DriftPsPerCycle;RmsV=$phase.RmsVolts}
}
$rows
