# ARCH-QUAL-006. Pair observations by physical bias rather than row order.
# Recompute errors against the same oracle. Report origin separately because
# zero current at zero Vds is a weak test of differential conductance.
param([Parameter(Mandatory)][string]$Before,[Parameter(Mandatory)][string]$After)
$ErrorActionPreference='Stop'
function Read-Grid([string]$File){
    if(!(Test-Path -LiteralPath $File -PathType Leaf)){throw $File}
    $map=@{}
    foreach($row in Import-Csv -LiteralPath $File){
        # The original diagnostic and holdout CSVs predate factorial profiles.
        if(!$row.PSObject.Properties['profile']){$row|Add-Member NoteProperty profile nominal}
        foreach($field in 'current','reference','ac','referenceSlope','gate','body','drain'){
            $v=[double]::Parse($row.$field,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture)
            if(![double]::IsFinite($v)){throw "Invalid $field in $File"}
            $row.$field=$v
        }
        if($row.terminal -notin 'g','b','d' -or $row.level -notin '49','54' -or !$row.profile -or !$row.length){
            throw "Invalid identity in $File"
        }
        $key=@($row.level,$row.profile,$row.terminal,$row.length,$row.gate,$row.drain,$row.body) -join '|'
        $map.Add($key,$row)
    }
    if(!$map.Count){throw "Empty grid $File"}
    # A balanced total cannot detect a missing terminal on one cell and
    # an extra partial cell elsewhere. Require complete triples per bias.
    foreach($row in $map.Values){
        foreach($terminal in 'g','d','b'){
            $key=@($row.level,$row.profile,$terminal,$row.length,$row.gate,$row.drain,$row.body) -join '|'
            if(!$map.ContainsKey($key)){throw "Missing terminal $key in $File"}
        }
    }
    $map
}
$old=Read-Grid $Before
$new=Read-Grid $After
if($old.Count -ne $new.Count){throw 'Observation count changed'}
$pairs=foreach($key in $old.Keys){
    $x=$old[$key];$y=$new[$key]
    if(!$y -or $x.reference -ne $y.reference -or $x.referenceSlope -ne $y.referenceSlope){
        throw "Reference or observation changed at $key"
    }
    $region=if($x.drain -eq 0){'origin'}elseif([math]::Abs($x.drain) -le 0.1){'linear'}else{'high'}
    [pscustomobject]@{level=$x.level;profile=$x.profile;region=$region;terminal=$x.terminal
        oldA=[math]::Abs($x.current-$x.reference);newA=[math]::Abs($y.current-$y.reference)
        oldS=[math]::Abs($x.ac-$x.referenceSlope);newS=[math]::Abs($y.ac-$y.referenceSlope)}
}
foreach($group in $pairs|Group-Object level,profile,region){
    $dc=@($group.Group|Where-Object terminal -eq g)
    $slopes=if($group.Group[0].region -eq 'origin'){@($group.Group|Where-Object terminal -eq d)}else{$group.Group}
    if(!$dc.Count -or $group.Count -ne 3*$dc.Count){throw "Incomplete terminal group $($group.Name)"}
    [pscustomobject]@{group=$group.Name;currents=$dc.Count
        oldMeanA=($dc|Measure-Object oldA -Average).Average;newMeanA=($dc|Measure-Object newA -Average).Average
        worseA=@($dc|Where-Object {$_.newA -gt $_.oldA}).Count;slopes=$slopes.Count
        oldMeanS=($slopes|Measure-Object oldS -Average).Average;newMeanS=($slopes|Measure-Object newS -Average).Average
        worseS=@($slopes|Where-Object {$_.newS -gt $_.oldS}).Count}
}
