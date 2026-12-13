# ARCH-QUAL-006. Supply a completed Measure-BiasGrid -LowField directory.
# Check both sides of a source/drain swap or, with -BodyZero, a body transition.
param([Parameter(Mandatory)][string]$Engine,[Parameter(Mandatory)][string]$Ngspice,
      [Parameter(Mandatory)][string]$Grid,[switch]$BodyZero,[switch]$Geometry)
$ErrorActionPreference='Stop'
if(!(Test-Path -LiteralPath $Grid -PathType Container)){throw $Grid}
foreach($path in $Engine,$Ngspice,"$Grid/grid.csv"){
    if(!(Test-Path -LiteralPath $path -PathType Leaf)){throw $path}
}
$Engine=(Resolve-Path -LiteralPath $Engine).Path
$Ngspice=(Resolve-Path -LiteralPath $Ngspice).Path
function Read-Number($value){
    $number=[double]::Parse($value,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture)
    if(![double]::IsFinite($number)){throw 'Nonfinite observation'}
    $number
}
$source=Import-Csv -LiteralPath "$Grid/grid.csv"
$terminal=if($BodyZero){'b'}else{'d'}
$run=Join-Path $Grid $(if($BodyZero){'body-origin'}else{'origin'})
if(Test-Path -LiteralPath $run){throw "Preserve prior evidence in $run"}
New-Item -Path $run -ItemType Directory|Out-Null
if(!(Test-Path -LiteralPath $run -PathType Container)){throw $run}
Push-Location -LiteralPath $run
try {
    $report=foreach($level in 49,54){
        $id="L$level-$terminal"
        $cells=@($source|Where-Object {$_.level -eq $level -and $_.terminal -eq $terminal -and
            $(if($BodyZero){(Read-Number $_.body) -eq 0 -and ((Read-Number $_.drain) -gt 0 -or ($Geometry -and $_.polarity -eq 'pmos' -and (Read-Number $_.drain) -lt 0))}
              else{(Read-Number $_.drain) -eq 0})})
        # The geometry grid has seven profiles with twelve zero-body cells each.
        if($Geometry -and (!$BodyZero -or $source.Count -ne 1008 -or
            ($cells.profile|Sort-Object -Unique).Count -ne 7 -or
            @($cells|Group-Object profile|Where-Object Count -ne 12).Count)){
            throw 'Incomplete geometry body grid'
        }
        $expected=if($Geometry){84}elseif(!$BodyZero){40}elseif($source.Count -eq 144){12}else{100}
        if($cells.Count -ne $expected -or ($cells.signal|Sort-Object -Unique).Count -ne $expected){throw 'Incomplete origin grid'}
        # Use five DC points. Fitting each side separately cancels the
        # first-order error of a centered secant across a curvature change.
        $deck=Get-Content -LiteralPath "../$id-dc.cir" -Raw
        if(!$deck.Contains('.dc Vx -10u 10u 10u')){throw 'Unexpected sweep'}
        Set-Content -LiteralPath "$id.cir" -Value $deck.Replace('.dc Vx -10u 10u 10u','.dc Vx -10u 10u 5u')
        & $Engine run "$id.cir" --csv "$id.csv" --json "$id.json" > "$id.stdout"
        if($LASTEXITCODE){throw "DC failed $id"}
        $samples=@(Import-Csv -LiteralPath "$id.csv")
        if($samples.Count -ne 5){throw 'Expected five samples'}
        foreach($i in 0..4){
            if([math]::Abs((Read-Number $samples[$i].sweep)-($i-2)*5e-6) -gt 1e-15){throw 'Wrong DC axis'}
        }
        # Read the same 1 Hz AC drive using ngspice's complex ASCII plot.
        & $Ngspice -n -D filetype=ascii -b -r "$id.raw" -o "$id.log" "../$id-ac.cir" > "$id.ng"
        if($LASTEXITCODE -or (Select-String -LiteralPath "$id.log" -Pattern 'ignored|unrecognized parameter|Error:')){throw "AC failed $id"}
        & $Engine run "../$id-ac.cir" --csv "$id-ac.csv" --json "$id-ac.json" > "$id-ac.stdout"
        if($LASTEXITCODE){throw "AC failed $id"}
        $native=@(Import-Csv -LiteralPath "$id-ac.csv")
        if($native.Count -ne 2 -or (Read-Number $native[0].freq_hz) -ne 1){throw 'Wrong AC axis'}
        $data=Get-Content -LiteralPath "$id.raw"
        $a=[array]::IndexOf($data,'Variables:')
        $b=[array]::IndexOf($data,'Values:')
        $count=$b-$a-1
        if($a -lt 0 -or $count -lt 2 -or $data.Count -lt $b+1+$count){throw 'Incomplete AC plot'}
        $real=@{}
        for($j=0;$j -lt $count;$j++){
            $key=($data[$a+1+$j].Trim() -split '\s+')[1]
            $pair=($data[$b+1+$j].Trim() -split '\s+')[-1].Split(',')
            if($pair.Length -ne 2){throw "Missing complex value $key"}
            $real.Add($key,(Read-Number $pair[0]))
        }
        if($real.frequency -ne 1 -or $real['v(x)'] -ne 1){throw 'Wrong AC frequency or excitation'}
        foreach($cell in $cells){
            $s=$cell.signal
            if(!$real.ContainsKey($s)){throw "Missing $s"}
            $y=@($samples|ForEach-Object {Read-Number $_.$s})
            $left=(3*$y[2]-4*$y[1]+$y[0])/1e-5
            $right=(-3*$y[2]+4*$y[3]-$y[4])/1e-5
            $ac=Read-Number $native[0]."${s}_re"
            if($ac -ne (Read-Number $cell.ac) -or $y[2] -ne (Read-Number $cell.current)){throw "Stale grid at $s"}
            $oracle=$real[$s]
            $okLeft=[math]::Abs($ac-$left) -le 1e-12+1e-6*[math]::Abs($left)
            $okRight=[math]::Abs($ac-$right) -le 1e-12+1e-6*[math]::Abs($right)
            [pscustomobject]@{level=$level;profile=$cell.profile;signal=$s;coarse=$cell.consistent
                left=$left;right=$right;leftOk=$okLeft;rightOk=$okRight;native=$ac;ngspice=$oracle;consistent=$okLeft -and $okRight
                agrees=[math]::Abs($ac-$oracle) -le 1e-12+1e-4*[math]::Abs($oracle)}
        }
    }
    $report|Export-Csv -LiteralPath 'derivatives.csv'
    if(!$BodyZero -and @($report|Where-Object {!$_.consistent -or !$_.agrees}).Count){
        throw 'Zero-drain check failed. See derivatives.csv'
    }
    foreach($group in $report|Group-Object level){
        $rows=$group.Group
        [pscustomobject]@{level=$group.Name;points=$rows.Count;coarse=@($rows|Where-Object coarse -eq True).Count
            consistent=@($rows|Where-Object consistent).Count;agree=@($rows|Where-Object agrees).Count}
    }
} finally {Pop-Location}
