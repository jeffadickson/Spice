# ARCH-QUAL-019. Compare saved observations on coincident reference grids.
# This is sensitivity evidence only. No native miss is reclassified as a pass.
param([Parameter(Mandatory)][string]$Stock,[Parameter(Mandatory)][string]$Gear)
$ErrorActionPreference='Stop'
foreach($dir in $Stock,$Gear){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
function Read-Finite([string]$text){
    $x=[double]::Parse($text,[cultureinfo]::InvariantCulture)
    if(![double]::IsFinite($x)){throw 'Invalid sample'}
    $x
}
$baseline=Import-Csv -LiteralPath "$Stock/switching.csv"
$alternative=Import-Csv -LiteralPath "$Gear/switching.csv"
foreach($level in 49,54){
    $a=@($baseline|Where-Object level -eq $level)
    $b=@($alternative|Where-Object level -eq $level)
    if($a.Count -ne 1 -or $b.Count -ne 1 -or $a[0].referenceMethod -ne 'default' -or
       $b[0].referenceMethod -ne 'gear2' -or $a[0].nativeMethod -ne $b[0].nativeMethod -or
       $a[0].nativeStepPs -ne $b[0].nativeStepPs -or $a[0].referenceStepPs -ne $b[0].referenceStepPs){
        throw "Incompatible experiments for level $level"
    }
    $rows=Import-Csv -LiteralPath "$Stock/sw$level-paired.csv"
    $other=Import-Csv -LiteralPath "$Gear/sw$level-paired.csv"
    if($rows.Count -lt 3 -or $rows.Count -ne $other.Count -or $rows.Count -ne [int]$a[0].points -or
       $rows.Count -ne [int]$b[0].points){throw 'Incomplete pair'}
    $disagree=$both=$isolated=$stockOnly=$gearOnly=0
    $last=-1.0
    for($i=0;$i -lt $rows.Count;$i++){
        $s=$rows[$i];$r=$other[$i]
        $t=Read-Finite $s.time_s
        if($t -le $last -or $s.time_s -ne $r.time_s -or $s.native_A -ne $r.native_A -or $s.native_V -ne $r.native_V){
            throw "Different axes or native traces at level $level row $i"
        }
        $last=$t
        $x=Read-Finite $s.native_A
        $y=Read-Finite $s.reference_A
        $z=Read-Finite $r.reference_A
        # Both the native-to-stock and Gear-to-stock checks use the stock magnitude.
        $tol=1e-9+1e-4*[math]::Abs($y)
        $miss=[math]::Abs($x-$y) -gt $tol
        $gearMiss=[math]::Abs($x-$z) -gt (1e-9+1e-4*[math]::Abs($z))
        if([math]::Abs($y-$z) -gt $tol){$disagree++}elseif($miss){$isolated++}
        if($miss -and $gearMiss){$both++}elseif($miss){$stockOnly++}elseif($gearMiss){$gearOnly++}
    }
    if(($both+$stockOnly) -ne ($rows.Count-[int]$a[0].current) -or
       ($both+$gearOnly) -ne ($rows.Count-[int]$b[0].current)){throw 'Current counts disagree with summary'}
    [pscustomobject]@{level=$level;points=$rows.Count;oracleCurrentDifferences=$disagree
        missedBoth=$both;missedStockOnly=$stockOnly;missedGearOnly=$gearOnly;missedStockWhileReferencesAgree=$isolated}
}
