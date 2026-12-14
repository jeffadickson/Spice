# Compare single-grid native CSV with a complete real ngspice ASCII RAW plot.
# Refuse incomplete reference axes or unknown signal mappings. A mismatched
# observable disproves agreement even when additional vectors are unavailable.
param([Parameter(Mandatory)][string]$Run,[Parameter(Mandatory)][string]$Reference)
$ErrorActionPreference='Stop'
foreach($dir in $Run,$Reference){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
function Read-Number([string]$text){
    $value=[double]::Parse($text,[cultureinfo]::InvariantCulture)
    if(![double]::IsFinite($value)){throw 'nonfinite sample'}
    $value
}
function Compare-Grid($native,$raw){
    $data=@(Import-Csv -LiteralPath $native)
    if(!$data.Count){throw 'empty CSV'}
    $names=@($data[0].PSObject.Properties.Name)
    $axis=$names[0]
    if($axis -notin 'time_s','sweep'){throw 'unsupported grid'}
    $lines=[IO.File]::ReadAllLines($raw)
    if($lines[4] -ne 'Flags: real' -or $lines[5] -notmatch '^No. Variables:\s+(\d+)'){throw 'expected real RAW'}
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
        if(!$i){
            if(($axis -eq 'time_s' -and $name -ne 'time') -or ($axis -eq 'sweep' -and $name -notmatch 'sweep')){throw 'axis kind'}
        }elseif($name -in $names -and $name -match '^[vi]\('){
            if($name -in $map.Values){throw 'duplicate signal'}
            $map[$i]=$name
        }else{$missing+=$name}
    }
    if(!$map.Count){throw 'no shared signals'}
    $times=@($data|ForEach-Object {Read-Number $_.$axis})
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
$refs=@{}
Import-Csv -LiteralPath "$Reference/runs.csv"|ForEach-Object {$refs.Add($_.deck,$_)}
$report=foreach($row in Import-Csv -LiteralPath "$Run/runs.csv"){
    $ref=$refs[$row.deck]
    if(!$ref -or $ref.sha256 -ne $row.sha256){throw "Source mismatch $($row.deck)"}
    $key=$row.deck -replace '[\\/]','__'
    $raw="$Reference/$key.raw"
    $csv="$Run/$key.csv"
    $result=if($row.exit -ne '0'){"native $($row.exit)"}
    elseif($ref.oracle -ne '0' -or !(Test-Path -LiteralPath $raw -PathType Leaf)){'no oracle'}
    elseif(!(Test-Path -LiteralPath $csv -PathType Leaf)){'no single CSV'}
    else{try{Compare-Grid $csv $raw}catch{"unavailable $($_.Exception.Message)"}}
    [pscustomobject]@{deck=$row.deck;result=$result}
}
if($report.Count -ne $refs.Count){throw 'Deck count mismatch'}
$report|Export-Csv -LiteralPath "$Run/comparison.csv"
$report|Where-Object result -notlike 'native *'
