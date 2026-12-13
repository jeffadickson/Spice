# ARCH-QUAL-015. Gate DC agreement on every cell. Report derivative gaps
# independently so failures cannot disappear into an average across devices.
param([Parameter(Mandatory)][string]$Grid,[switch]$Holdout)
$ErrorActionPreference='Stop'
if(!(Test-Path -LiteralPath $Grid -PathType Container)){throw $Grid}
$rows=@(Import-Csv -LiteralPath (Join-Path $Grid 'grid.csv'))
if($rows.Count -ne 1008){throw 'Incomplete geometry sweep'}
$lengths=if($Holdout){'0.22u','0.35u'}else{'0.18u','0.5u'}
$gates=if($Holdout){'0.5','0.7','0.9'}else{'0.4','0.6','0.8'}
$drains=if($Holdout){'0.1','0.9'}else{'0.05','1'}
$bodies=if($Holdout){'-0.3','-0.1'}else{'-0.4','0'}
$seen=[Collections.Generic.HashSet[string]]::new()
$dc=$slopes=$internal=0
foreach($r in $rows){
    $key=@($r.profile,$r.level,$r.terminal,$r.length,$r.gate,$r.drain,$r.body) -join '|'
    if($r.profile -cnotin 'nominal','offset','signed','threshold','short','bulk','combined' -or
       $r.level -notin '49','54' -or $r.terminal -cnotin 'g','d','b' -or
       $r.length -cnotin $lengths -or $r.gate -notin $gates -or
       $r.drain -notin $drains -or $r.body -notin $bodies -or !$seen.Add($key)){throw $key}
    foreach($name in 'current','reference','slope','ac','referenceSlope'){
        $v=[double]::Parse($r.$name,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture)
        if(![double]::IsFinite($v)){throw "$key $name"}
        $r.$name=$v
    }
    if([math]::Abs($r.current-$r.reference) -gt 1e-9+1e-4*[math]::Abs($r.reference)){throw "DC mismatch $key"}
    # Count the common DC point just once across the three perturbations.
    if($r.terminal -eq 'g'){$dc++}
    if([math]::Abs($r.ac-$r.referenceSlope) -le 1e-12+1e-4*[math]::Abs($r.referenceSlope)){$slopes++}
    if([math]::Abs($r.ac-$r.slope) -le 1e-12+1e-6*[math]::Abs($r.slope)){$internal++}
}
[pscustomobject]@{dc=$dc;oracleSlopes=$slopes;internalSlopes=$internal;totalSlopes=$rows.Count}
