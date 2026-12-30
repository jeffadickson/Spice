# WaveDiff --plot samples the candidate at reference knots, without shifting.
# Pair rising edges by ordinal after startup. Never hide lost cycles by
# wrapping delay into a single period or by matching the nearest edge.
function Measure-RingPhase([string]$Path,[int]$Points,[int]$Misses){
    $rows=[IO.File]::ReadAllLines($Path)
    $edges=@([Collections.Generic.List[double]]::new(),[Collections.Generic.List[double]]::new())
    $last=$null
    $observed=0
    $count=0
    foreach($line in $rows){
        if($count++ -eq 0){
            if($line -ne "plot s V v(out) $Misses 0"){throw 'Unexpected or aligned WaveDiff plot'}
            continue
        }
        $fields=$line.Split(' ',[StringSplitOptions]::RemoveEmptyEntries)
        if($fields.Count -ne 4 -or $fields[3] -notin '0','1'){throw 'Incomplete WaveDiff point'}
        $observed+=[int]$fields[3]
        $row=[double[]]::new(3)
        for($j=0;$j -lt 3;$j++){
            $row[$j]=[double]::Parse($fields[$j],[cultureinfo]::InvariantCulture)
            if(![double]::IsFinite($row[$j])){throw 'Nonfinite WaveDiff point'}
        }
        if($null -ne $last){
            if($row[0] -le $last[0]){throw 'Non-increasing WaveDiff axis'}
            for($j=1;$j -le 2;$j++){
                if($last[$j] -lt 1 -and $row[$j] -ge 1){
                    $t=$last[0]+($row[0]-$last[0])*(1-$last[$j])/($row[$j]-$last[$j])
                    if($t -ge 3e-9){$edges[$j-1].Add($t)}
                }
            }
        }
        $last=$row
    }
    if($count -ne $Points+1 -or $observed -ne $Misses){throw 'Truncated WaveDiff plot'}
    $n=[Math]::Min($edges[0].Count,$edges[1].Count)
    [pscustomobject]@{
        CandidateRises=$edges[0].Count
        ReferenceRises=$edges[1].Count
        Paired=$n
        FirstLagPs=if($n){1e12*($edges[0][0]-$edges[1][0])}
        LastLagPs=if($n){1e12*($edges[0][$n-1]-$edges[1][$n-1])}
        DriftPsPerCycle=if($n -gt 1){
            1e12*(($edges[0][$n-1]-$edges[0][0])-($edges[1][$n-1]-$edges[1][0]))/($n-1)
        }
    }
}
