# ARCH-QUAL-067. Preserve original time axes, including adaptive knots.
# For multi-plot PD and peer comparisons select the same external signals
# by name, never by implicit column position. Keep the source data intact.
param([Parameter(Mandatory)][string]$Native,[Parameter(Mandatory)][string]$Reference,
      [Parameter(Mandatory)][string]$WaveDiff,[Parameter(Mandatory)][string]$Output,
      [ValidateSet('fd','pd','dd','buck','boost')][Parameter(Mandatory)][string[]]$Cases)
$ErrorActionPreference='Stop'
$PSNativeCommandUseErrorActionPreference=$false
foreach($dir in $Native,$Reference,(Split-Path $Output)){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
if(Test-Path -LiteralPath $Output){throw "Use a fresh directory"}
New-Item -ItemType Directory -Path $Output|Out-Null
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
. "$PSScriptRoot/DynamicRaw.ps1"
. "$PSScriptRoot/RingPhase.ps1"
$failed=$false
foreach($case in $Cases){
    # Reject stale output, different input decks and partial recordings.
    $runs=@(Import-Csv -LiteralPath "$Native/times.csv"|Where-Object {$_.deck -eq $case -and $_.tool -eq 'native'})
    foreach($ref in 'ng','peer'){
        $runs+=@(Import-Csv -LiteralPath "$Reference/times.csv"|Where-Object {$_.deck -eq $case -and $_.tool -eq $ref})
    }
    if($runs.Count -ne 3 -or ($runs.tool|Sort-Object -Unique).Count -ne 3 -or
       ($runs.hash|Sort-Object -Unique) -match '^$' -or @($runs.hash|Sort-Object -Unique).Count -ne 1 -or
       @($runs|Where-Object {$_.exit -ne '0' -or $_.timeout -ne 'False' -or $_.hash -notmatch '^[0-9a-f]{64}$'}).Count){
        throw "Incomplete or inconsistent runs for $case"
    }
    $names=if($case -in 'buck','boost'){'v(gate)','v(in)','v(sw)','v(copper)','v(out)','v(cap)','i(l1)','i(vin)','i(vgate)'}
           elseif($case -eq 'pd'){'v(out)'}
           else{'v(in)','v(out)','v(dd)','v(ss)','v(sub)','v(out25)','v(out50)','v(buf)','i(vin)','i(vdd)','i(vss)','i(ve)'}
    $candidate="$Native/$case-native.arrow"
    $options=@('--reference-signals','--endpoint-ulp')
    if($case -eq 'pd'){
        # Trust the recorded invocation, never a leftover file of another format.
        $isRaw=$runs[0].args -match '(?:^|\s)--raw(?:\s|$)'
        $isArrow=$runs[0].args -match '(?:^|\s)--arrow(?:\s|$)'
        $report=Get-Content -LiteralPath "$Native/pd-native.json" -Raw|ConvertFrom-Json
        $plots=$report.analyses
        if($isRaw -eq $isArrow -or $plots.Count -ne 2 -or $plots[0].kind -ne 'dc' -or
           $plots[0].points -ne 201 -or $plots[1].kind -ne 'tran' -or
           $plots[1].samples -lt 2 -or $plots[1].samples -ne 1+$plots[1].accepted_steps){
            throw 'Incomplete or ambiguous PD sweep and transient'
        }
        if($isRaw){
            $candidate="$Output/pd.csv"
            [DynamicRaw]::Project("$Native/pd-native.raw",$candidate,[string[]]@($names),$true)
            $options=@()
        } elseif($plots[1].arrow_delivery -notin 'leased','append' -or
                 ($null -ne $report.arrow_profile.rows -and $report.arrow_profile.rows -ne $plots[1].samples)){
            throw 'Inconsistent PD Arrow metadata'
        } elseif(!(Test-Path -LiteralPath $candidate -PathType Leaf)){
            throw 'Missing PD Arrow recording'
        }
    }
    foreach($tool in 'ng','peer'){
        $stem="$Output/$case-$tool"
        $raw="$Reference/$case-$tool.raw"
        if($case -eq 'pd' -and $tool -eq 'peer'){$raw="$Reference/pd-peer.tran-001.raw"}
        if($tool -eq 'peer' -or $case -eq 'pd'){
            [DynamicRaw]::Project($raw,"$stem.raw",[string[]]@($names),$false)
            $raw="$stem.raw"
        }
        & $WaveDiff --spice $candidate $raw --reference-grid @options --rel 1e-4 --volts 1e-6 --amps 1e-9 --threads 2 --json > "$stem.json" 2> "$stem.err"
        $code=$LASTEXITCODE
        if($code -notin 0,1){throw "WaveDiff failed $stem $(Get-Content "$stem.err" -First 1)"}
        $data=Get-Content "$stem.json" -Raw|ConvertFrom-Json
        $out=@($data.signals|Where-Object name -eq 'v(out)')
        if($data.grid -ne 'reference' -or $data.aligned -or $data.points -lt 2 -or $out.Count -ne 1 -or
           $data.values -ne $data.points*$data.signals.Count -or ($code -eq 0) -ne ($data.mismatches -eq 0)){
            throw "Incomplete $stem"
        }
        "$case $tool $($data.mismatches)/$($data.values) out RMS=$($out[0].rms) max=$($out[0].max)"
        if($case -in 'fd','pd','dd'){
            & $WaveDiff --spice $candidate $raw --reference-grid @options --rel 1e-4 --volts 1e-6 --amps 1e-9 --threads 2 --plot 'v(out)' > "$stem.plot" 2> "$stem.plot.err"
            if($LASTEXITCODE -notin 0,1){throw "WaveDiff plot failed $stem"}
            $phase=Measure-RingPhase "$stem.plot" $data.points $out[0].misses
            $phase|ConvertTo-Json|Set-Content -LiteralPath "$stem.phase.json"
        }
        if($code){$failed=$true}
    }
}
if($failed){throw 'Waveform disagreement. See comparison JSON files.'}
