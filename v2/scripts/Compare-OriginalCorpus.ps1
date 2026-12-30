# Compare single-grid Arrow or CSV with a complete ngspice ASCII RAW plot.
# Refuse incomplete reference axes or unknown signal mappings. A mismatched
# observable disproves agreement even when additional vectors are unavailable.
param([Parameter(Mandatory)][string]$Run,[Parameter(Mandatory)][string]$Reference,[string]$Corpus,[string]$WaveDiff)
if($Corpus -and !(Test-Path -LiteralPath $Corpus -PathType Container)){throw $Corpus}
$ErrorActionPreference='Stop'
foreach($dir in $Run,$Reference){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
function Read-Number([string]$text){
    $value=[double]::Parse($text,[cultureinfo]::InvariantCulture)
    if(![double]::IsFinite($value)){throw 'nonfinite sample'}
    $value
}
# Match complete single-plot root multisets, including multiplicity. A count
# discrepancy is a failure even when the solver returned success.
function Compare-Roots($native,$raw){
    $a=(Get-Content -LiteralPath $native -Raw|ConvertFrom-Json).analyses
    if($a.Count -ne 1 -or $a[0].kind -ne 'pz'){return 'no single CSV'}
    $lines=[IO.File]::ReadAllLines($raw)
    if($lines[3] -ne 'Plotname: Pole-Zero Analysis' -or $lines[4] -ne 'Flags: complex' -or
       $lines[5] -notmatch '^No. Variables:\s+(\d+)\s*$'){throw 'expected PZ plot'}
    $n=[int]$Matches[1]
    if($n -lt 1 -or $lines[6].Trim() -ne 'No. Points: 1' -or $lines.Count -ne 9+2*$n -or
       $lines[8+$n] -ne 'Values:'){throw 'incomplete or multiple PZ plots'}
    $left=@{pole=[Collections.ArrayList]::new();zero=[Collections.ArrayList]::new()}
    foreach($kind in 'pole','zero'){
        $field=$kind+'s_rad_per_s'
        $count=$kind+'s'
        if($null -eq $a[0].$field -or $a[0].$field.Count -ne $a[0].$count){throw 'missing roots'}
        foreach($pair in $a[0].$field){
            if($pair.Count -ne 2){throw 'invalid root'}
            [void]$left[$kind].Add([Numerics.Complex]::new((Read-Number $pair[0]),(Read-Number $pair[1])))
        }
    }
    for($i=0;$i -lt $n;$i++){
        if($lines[8+$i].Trim() -notmatch "^$i\s+v\((pole|zero)\(\d+\)\)\s+voltage$"){throw 'unknown root'}
        $kind=$Matches[1]
        $pair=($lines[9+$n+$i].Trim() -replace '^0\s+','').Split(',')
        if($pair.Count -ne 2){throw 'invalid reference root'}
        $want=[Numerics.Complex]::new((Read-Number $pair[0]),(Read-Number $pair[1]))
        $roots=$left[$kind]
        if(!$roots.Count){return "mismatch missing $kind"}
        $best=0
        for($k=1;$k -lt $roots.Count;$k++){
            if(($roots[$k]-$want).Magnitude -lt ($roots[$best]-$want).Magnitude){$best=$k}
        }
        if(($roots[$best]-$want).Magnitude -gt 1e-6+1e-4*$want.Magnitude){return "mismatch $kind"}
        $roots.RemoveAt($best)
    }
    if($left.pole.Count+$left.zero.Count){return 'mismatch extra roots'}
    "agree 0/$n roots"
}
function Compare-Grid($native,$raw,$source){
    $data=@(Import-Csv -LiteralPath $native)
    if(!$data.Count){throw 'empty CSV'}
    $names=@($data[0].PSObject.Properties.Name)
    $axis=$names[0]
    if($axis -notin 'time_s','sweep','freq_hz'){throw 'unsupported grid'}
    # Frequency and DC sweeps have deterministic row order. Do not interpolate
    # across secondary sweep boundaries. Compare both complex components.
    $complex=$axis -eq 'freq_hz'
    $indexed=$complex -or 'outer' -in $names

    $lines=[IO.File]::ReadAllLines($raw)
    $flags=if($complex){'Flags: complex'}else{'Flags: real'}
    if($lines[4] -ne $flags -or $lines[5] -notmatch '^No. Variables:\s+(\d+)'){throw 'unexpected RAW format'}
    $cols=[int]$Matches[1]
    if($lines[6] -notmatch '^No. Points:\s+(\d+)'){throw 'missing count'}
    $points=[int]$Matches[1]
    if($cols -lt 2 -or $points -lt 1 -or $lines.Count -ne 9+$cols+$points*$cols -or $lines[8+$cols] -ne 'Values:'){throw 'incomplete or multiple RAW plots'}
    $map=@{}
    $missing=@()
    for($i=0;$i -lt $cols;$i++){
        $parts=$lines[8+$i].Trim() -split '\s+'
        if([int]$parts[0] -ne $i){throw 'signal index'}
        $name=$parts[1]
        # A saved VBS is a voltage difference, not the limited debug vector.
        # Require a single original top-level device and both named waveforms.
        if($source -and $name -match "^v\(@(m[a-z0-9_]+)\[vbs\]\)$"){
            $device=$Matches[1]
            $cards=@($source -split "\r?\n"|Where-Object {$_ -match "^\s*$device\s+"})
            $body="v(${device}:Body)"
            if($cards.Count -eq 1 -and $body -in $names){
                $src="v($(($cards[0].Trim() -split "\s+")[3]))"
                if($src -in $names -and $name -notin $names){
                    foreach($sample in $data){
                        $sample.PSObject.Properties.Add([psnoteproperty]::new($name,((Read-Number $sample.$body)-(Read-Number $sample.$src))))
                    }
                    $names+=$name
                }
            }
        }
        # OSDI internal nodes use a colon where Berkeley RAW uses a hash.
        if($name -notin $names -and $name -match "^v\(m[^()#]+#[a-z0-9]+\)$"){
            $internal=$name.Replace("#",":")
            # ngspice prefixes a flattened MOS path with its device class.
            # V2 retains the instance path and MOS leaf without that prefix.
            if($internal -match '^v\(m\.(x[^():]+\.m[^.():]+):body\)$' -and $internal -notin $names){
                $pathName="v($($Matches[1]):Body)"
                if($pathName -in $names){$internal=$pathName}
            }
            if($internal -in $names -or ($complex -and "${internal}_re" -in $names -and "${internal}_im" -in $names)){$name=$internal}
        }
        if(!$i){
            if(($complex -and $name -ne 'frequency') -or ($axis -eq 'time_s' -and $name -ne 'time') -or ($axis -eq 'sweep' -and $name -notmatch 'sweep')){throw 'axis kind'}
        }elseif(((!$complex -and $name -in $names) -or
                 ($complex -and "${name}_re" -in $names -and "${name}_im" -in $names)) -and $name -match '^[vi]\('){
            if($name -in $map.Values){throw 'duplicate signal'}
            $map[$i]=$name
        }else{$missing+=$name}
    }
    if(!$map.Count){throw 'no shared signals'}
    $times=@($data|ForEach-Object {Read-Number $_.$axis})
    if($indexed){
        if($points -ne $times.Count){throw 'grid length'}
        $checks=0
        $errors=0
        for($i=0;$i -lt $points;$i++){
            $offset=9+$cols+$i*$cols
            $pair=$lines[$offset].Trim() -split '\s+'
            if([int]$pair[0] -ne $i){throw 'point index'}
            $x=Read-Number $pair[1].Split(',')[0]
            if([math]::Abs($times[$i]-$x) -gt 1e-12*[math]::Max(1.0,[math]::Abs($x))){throw 'grid axis'}
            foreach($col in $map.Keys){
                $name=$map[$col]
                $components=$lines[$offset+$col].Trim().Split(',')
                $keys=if($complex){@("${name}_re","${name}_im")}else{$name}
                if($components.Count -ne $keys.Count){throw 'invalid component count'}
                $abs=if($name -like 'i(*)'){1e-9}else{1e-6}
                for($k=0;$k -lt $components.Count;$k++){
                    $want=Read-Number $components[$k]
                    $key=@($keys)[$k]
                    $actual=Read-Number $data[$i].$key
                    if([math]::Abs($actual-$want) -gt $abs+1e-4*[math]::Abs($want)){$errors++}
                    $checks++
                }
            }
        }
        $status=if($errors){'mismatch'}elseif($missing.Count){'unmapped'}else{'agree'}
        return "$status $errors/$checks missing=$($missing -join ',')"
    }
    for($i=1;$i -lt $times.Count;$i++){if($times[$i] -le $times[$i-1]){throw 'non-increasing native axis'}}
    $right=0
    $errors=0
    $checks=0
    $last=[double]::NegativeInfinity
    for($i=0;$i -lt $points;$i++){
        $offset=9+$cols+$i*$cols
        $pair=$lines[$offset].Trim() -split '\s+'
        if([int]$pair[0] -ne $i){throw 'point index'}
        $x=Read-Number $pair[1]
        if($x -le $last){throw 'non-increasing reference axis'}
        $last=$x
        $eps=1e-12*[math]::Max([math]::Abs($x),1e-30)
        if($x -lt $times[0]-$eps -or $x -gt $times[-1]+$eps){throw 'reference outside native axis'}
        while($right -lt $times.Count-1 -and $times[$right] -lt $x){$right++}
        $left=[math]::Max(0,$right-1)
        $u=if($left -eq $right){0.0}else{[math]::Clamp(($x-$times[$left])/($times[$right]-$times[$left]),0.0,1.0)}
        foreach($col in $map.Keys){
            $name=$map[$col]
            $want=Read-Number $lines[$offset+$col]
            $a=Read-Number $data[$left].$name
            $b=Read-Number $data[$right].$name
            $actual=$a+$u*($b-$a)
            $abs=if($name -like 'i(*)'){1e-9}else{1e-6}
            if(![double]::IsFinite($actual) -or [math]::Abs($actual-$want) -gt $abs+1e-4*[math]::Abs($want)){$errors++}
            $checks++
        }
    }
    $status=if($errors){'mismatch'}elseif($missing.Count){'unmapped'}else{'agree'}
    "$status $errors/$checks missing=$($missing -join ',')"
}
# WF-TOOLS-06. Require a complete reference-grid report. An invalid
# input (exit 2) is not a numerical mismatch (exit 1).
function Compare-Wave($candidate,$raw,$path) {
    if(!$WaveDiff -or !(Test-Path -LiteralPath $WaveDiff -PathType Leaf)){throw 'WaveDiff required'}
    $PSNativeCommandUseErrorActionPreference=$false
    # RAW may save fewer channels than the solver. Still require every
    # reference channel and record how many candidate columns are extra.
    $projection=@()
    if($candidate.EndsWith('.arrow')){$projection+= '--reference-signals'}
    & $WaveDiff --spice $candidate $raw @projection --reference-grid --rel 1e-4 --volts 1e-6 --amps 1e-9 --threads 2 --json > "$path.json" 2> "$path.err"
    $code=$LASTEXITCODE
    if($code -notin 0,1){throw "WaveDiff exit $code $(Get-Content -LiteralPath "$path.err" -First 1)"}
    $data=Get-Content -LiteralPath "$path.json" -Raw | ConvertFrom-Json
    if($data.grid -ne 'reference' -or $data.aligned -or $data.points -lt 2 -or
        !$data.signals.Count -or $null -eq $data.mismatches -or
        $data.values -ne $data.points*$data.signals.Count -or
        ($code -eq 0) -ne ($data.mismatches -eq 0)){throw 'incomplete WaveDiff report'}
    $status=if($code){'mismatch'}else{'agree'}
    $extra=if($projection){" extra=$($data.extra_candidate_signals)"}
    "$status $($data.mismatches)/$($data.values) WaveDiff$extra"
}
$refs=@{}
Import-Csv -LiteralPath "$Reference/runs.csv"|ForEach-Object {$refs.Add($_.deck,$_)}
$report=foreach($row in Import-Csv -LiteralPath "$Run/runs.csv"){
    $ref=$refs[$row.deck]
    if(!$ref -or $ref.sha256 -ne $row.sha256){throw "Source mismatch $($row.deck)"}
    $key=$row.deck -replace '[\\/]','__'
    $raw="$Reference/$key.raw"
    $csv="$Run/$key.csv"
    $arrow="$Run/$key.arrow"
    $result=if($row.exit -ne '0'){"native $($row.exit)"}
    elseif($ref.oracle -ne '0' -or !(Test-Path -LiteralPath $raw -PathType Leaf)){'no oracle'}
    elseif(Test-Path -LiteralPath $arrow -PathType Leaf){
        try{Compare-Wave $arrow $raw "$Run/$key.diff"}catch{"unavailable $($_.Exception.Message)"}
    }
    elseif(!(Test-Path -LiteralPath $csv -PathType Leaf)){try{Compare-Roots "$Run/$key.json" $raw}catch{"unavailable $($_.Exception.Message)"}}
    else{try{
        $source=$null
        if($Corpus){
            $file=Join-Path $Corpus $row.deck
            if((Get-FileHash -LiteralPath $file).Hash -ne $row.sha256){throw "source hash"}
            $source=[IO.File]::ReadAllText($file)
        }
        # Keep multi-million-point simple transient plots out of Import-Csv.
        # Special signal translations continue to use the general comparator.
        if ($WaveDiff -and (Get-Content -LiteralPath $csv -First 1) -match '^(time_s|freq_hz),') {
            Compare-Wave $csv $raw "$Run/$key.diff"
        } elseif ((Get-Item -LiteralPath $csv).Length -gt 8MB -and
            (Get-Content -LiteralPath $csv -First 1).StartsWith("time_s,") -and
            !((Get-Content -LiteralPath $raw -First 128) -match "v\(@")) {
            if (!("Spice.Qualification.TransientGrid" -as [type])) {
                Add-Type -Path (Join-Path $PSScriptRoot "TransientGrid.cs")
            }
            [Spice.Qualification.TransientGrid]::Compare($csv,$raw)
        } else {Compare-Grid $csv $raw $source}}catch{"unavailable $($_.Exception.Message)"}}
    [pscustomobject]@{deck=$row.deck;result=$result}
}
if($report.Count -ne $refs.Count){throw 'Deck count mismatch'}
$report|Export-Csv -LiteralPath "$Run/comparison.csv"
$report|Where-Object result -notlike 'native *'
