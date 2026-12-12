# ARCH-QUAL-008. Diagnostic for the frozen unity RC ramp, with no changes to the input deck.
param([Parameter(Mandatory)][string]$Engine,[Parameter(Mandatory)][string]$Ngspice,
      [Parameter(Mandatory)][string]$Deck,[Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
foreach($p in $Engine,$Ngspice,$Deck){if(!(Test-Path -LiteralPath $p -PathType Leaf)){throw $p}}
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
if((Get-FileHash -LiteralPath $Deck).Hash -ne '5B2301EB21382BFE972AAD0959661352F9FAED1B2C933378F2FF9E5C104872CE'){
    throw 'Expected the reviewed RC fixture'
}
if(Get-ChildItem -LiteralPath $Output -Force){throw 'Use an empty evidence directory'}
function Read-Number([string]$Token){
    $v=[double]::Parse($Token,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture)
    if(![double]::IsFinite($v)){throw "Nonfinite value $Token"}
    $v
}
function Get-Exact([double]$t){
    # V(out) solves dV/dt + V = min(10t,1). Source current is positive into VIN.
    $vin=[math]::Min(10*$t,1)
    $out=if($t -lt 0.1){10*($t-1+[math]::Exp(-$t))}else{1-10*([math]::Exp(0.1)-1)*[math]::Exp(-$t)}
    @($vin,$out,($out-$vin))
}
& $Ngspice -n -D filetype=ascii -b -r "$Output/ng.raw" -o "$Output/ng.log" $Deck > "$Output/ng.stdout"
if($LASTEXITCODE){throw 'ngspice failed'}
$lines=[IO.File]::ReadAllLines("$Output/ng.raw")
$offset=[array]::IndexOf($lines,'Variables:')
$names=@('time','v(1)','v(2)','i(vin)')
if($offset -lt 0 -or $lines[$offset+5] -ne 'Values:'){throw 'Unexpected transient shape'}
for($i=0;$i -lt 4;$i++){
    if(($lines[$offset+1+$i].Trim() -split '\s+')[1] -ne $names[$i]){throw 'Wrong signal map'}
}
$count=[int](($lines|Where-Object {$_ -match '^No. Points:'}) -split ':')[-1]
$offset+=6
if($count -lt 2 -or $lines.Count -ne $offset+4*$count){throw 'Incomplete reference'}
foreach($mode in 'stock','adaptive'){
    $options=@()
    if($mode -eq 'adaptive'){$options+='--adaptive'}
    & $Engine run $Deck --csv "$Output/$mode.csv" --json "$Output/$mode.json" @options
    if($LASTEXITCODE){throw "$mode execution failed"}
    $last=-1.0
    $samples=@(foreach($row in Import-Csv -LiteralPath "$Output/$mode.csv"){
        $t=Read-Number $row.time_s
        if($t -le $last){throw 'Bad engine time order'}
        $last=$t
        [pscustomobject]@{t=$t;exact=Get-Exact $t;y=@(foreach($name in $names[1..3]){Read-Number $row.$name})}
    })
    if($samples.Count -lt 2 -or $samples[0].t -ne 0 -or $last -ne 7){throw 'Incomplete engine window'}
    $j=1
    $last=-1.0
    $results=for($i=0;$i -lt $count;$i++){
        $k=$offset+4*$i
        $t=Read-Number (($lines[$k] -split '\s+')[-1])
        if($t -le $last -or ($i -eq 0 -and $t -ne 0) -or $t -gt 7){throw 'Bad reference grid'}
        $last=$t
        while($samples[$j].t -lt $t){$j++}
        $left=$samples[$j-1];$right=$samples[$j]
        $alpha=($t-$left.t)/($right.t-$left.t)
        $exact=Get-Exact $t
        for($s=0;$s -lt 3;$s++){
            $ref=Read-Number $lines[$k+1+$s]
            $linear=(1-$alpha)*$left.exact[$s]+$alpha*$right.exact[$s]
            $value=(1-$alpha)*$left.y[$s]+$alpha*$right.y[$s]
            $limit=@(1e-6,1e-6,1e-9)[$s]+1e-4*[math]::Abs($ref)
            # Signed decomposition: candidate-reference = integration + interpolation - oracle.
            [pscustomobject]@{signal=$names[$s+1];time=$t;reference=$ref;candidate=$value
                integration=$value-$linear;interpolation=$linear-$exact[$s];oracle=$ref-$exact[$s]
                error=[math]::Abs($value-$ref);failed=([math]::Abs($value-$ref) -gt $limit)
                exactFails=([math]::Abs($ref-$exact[$s]) -gt $limit)}
        }
    }
    if($last -ne 7){throw 'Incomplete reference window'}
    $results|Export-Csv -LiteralPath "$Output/$mode-errors.csv"
    foreach($g in $results|Group-Object signal){
        $peak=$g.Group|Sort-Object error -Descending|Select-Object -First 1
        [pscustomobject]@{mode=$mode;samples=$samples.Count;signal=$g.Name;points=$count
            failures=@($g.Group|Where-Object failed).Count;exactFails=@($g.Group|Where-Object exactFails).Count
            peak=$peak.error;at=$peak.time}
    }
}
