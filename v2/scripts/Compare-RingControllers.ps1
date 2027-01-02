# ARCH-QUAL-092. Score one unmodified ring against one refined v(out) trace.
# Keep original sample counts distinct from internal solver step counters.
param([Parameter(Mandatory)][ValidateSet('fd','dd','pd')][string]$Ring,
      [Parameter(Mandatory)][string]$ReferenceRuns,
      [Parameter(Mandatory)][string]$Guarded,
      [Parameter(Mandatory)][string]$ChargeOnly,
      [Parameter(Mandatory)][string]$Refined,
      [Parameter(Mandatory)][string]$WaveDiff,
      [Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
$PSNativeCommandUseErrorActionPreference=$false
. "$PSScriptRoot/DynamicRaw.ps1"
. "$PSScriptRoot/RingPhase.ps1"
foreach($dir in $ReferenceRuns,$Guarded,$ChargeOnly,(Split-Path $Output)){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
foreach($file in $Refined,$WaveDiff){
    if(!(Test-Path -LiteralPath $file -PathType Leaf)){throw $file}
}
if(Test-Path -LiteralPath $Output){throw 'Use a fresh output directory'}
New-Item -ItemType Directory -Path $Output|Out-Null
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
$hash=$null
$results=foreach($label in 'ng','peer','guarded','charge'){
    $native=$label -in 'guarded','charge'
    $dir=switch($label){guarded {$Guarded} charge {$ChargeOnly} default {$ReferenceRuns}}
    $tool=if($native){'native'}else{$label}
    $runs=@(Import-Csv -LiteralPath "$dir/times.csv"|Where-Object {$_.deck -eq $Ring -and $_.tool -eq $tool})
    if($runs.Count -ne 1 -or $runs[0].exit -ne '0' -or $runs[0].timeout -ne 'False' -or
       $runs[0].hash -notmatch '^[0-9a-f]{64}$' -or ($hash -and $runs[0].hash -ne $hash)){
        throw "Incomplete or inconsistent run for $label"
    }
    $hash=$runs[0].hash
    $stem="$Output/$label"
    $options=@()
    $profile=$null
    if($native){
        $flags=$runs[0].args -split '\s+'
        if('--arrow' -notin $flags -or '--soi-step-control' -notin $flags -or
           '--soi-gear3' -in $flags -or '--soi-forecast' -in $flags -or '--soi-body-forecast' -in $flags -or
           ('--soi-charge-lte' -in $flags) -ne ($label -eq 'charge')){throw "Wrong controller for $label"}
        $record=Get-Content -LiteralPath "$dir/$Ring-native.json" -Raw|ConvertFrom-Json
        $tran=$record.analyses[-1]
        $profile=$tran.profile
        $rows=$tran.samples
        if($tran.kind -ne 'tran' -or $rows -lt 2 -or !$profile -or $rows -ne $tran.accepted_steps+1 -or
           $null -eq $profile.charge_retries -or $null -eq $profile.voltage_only_retries -or
           ($Ring -eq 'pd' -and ($record.analyses.Count -ne 2 -or $record.analyses[0].kind -ne 'dc' -or
                                $record.analyses[0].points -ne 201))){throw "Incomplete analysis for $label"}
        $candidate="$dir/$Ring-native.arrow"
        $options+=@('--reference-signals','--endpoint-ulp')
    }else{
        $raw=if($Ring -eq 'pd' -and $tool -eq 'peer'){"$dir/pd-peer.tran-001.raw"}else{"$dir/$Ring-$tool.raw"}
        $candidate="$stem.csv"
        [DynamicRaw]::Project($raw,$candidate,[string[]]@('v(out)'),$true)
        $rows=[IO.File]::ReadAllLines($candidate).Length-1
    }
    $common=@('--spice',$candidate,$Refined,'--reference-grid','--rel','1e-4',
              '--volts','1e-6','--amps','1e-9','--threads','2')+$options
    & $WaveDiff @common --json > "$stem.json" 2> "$stem.err"
    $code=$LASTEXITCODE
    if($code -notin 0,1){throw "WaveDiff failed for $stem, see $stem.err"}
    $z=Get-Content -LiteralPath "$stem.json" -Raw|ConvertFrom-Json
    if($z.grid -ne 'reference' -or $z.aligned -or $z.points -lt 2 -or $z.values -ne $z.points -or
       $z.signals.Count -ne 1 -or $z.signals[0].name -ne 'v(out)' -or
       ($code -eq 0) -ne ($z.mismatches -eq 0)){throw "Incomplete comparison for $label"}
    & $WaveDiff @common --plot 'v(out)' > "$stem.plot"
    if($LASTEXITCODE -notin 0,1){throw "Plot failed for $label"}
    $phase=Measure-RingPhase "$stem.plot" $z.points $z.mismatches
    if($phase.Paired -lt 2){throw "Insufficient crossings for $label"}
    [pscustomobject]@{
        Ring=$Ring;Tool=$label;Hash=$hash;Binary=$runs[0].binary;CpuSeconds=$runs[0].cpu
        Rows=$rows;Accepted=if($native){$tran.accepted_steps}
        ChargeRetries=$profile.charge_retries;VoltageOnlyRetries=$profile.voltage_only_retries
        Rises=$phase.CandidateRises;Expected=$phase.ReferenceRises;DriftPs=$phase.DriftPsPerCycle
        RmsV=$z.signals[0].rms;Misses=$z.mismatches;Points=$z.points
    }
}
$results|Export-Csv -LiteralPath "$Output/results.csv"
$results
