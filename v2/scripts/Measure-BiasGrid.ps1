# ARCH-QUAL-006. Perturb one independent terminal at a time on isolated MOS cells.
# The DC central difference measures signed current entering the drain supply.
param([Parameter(Mandatory)][string]$Engine,[Parameter(Mandatory)][string]$Ngspice,
      [Parameter(Mandatory)][string]$Output,[switch]$Holdout,[switch]$LowField,[switch]$Saturation,[switch]$Geometry,[switch]$Pmos)
# Hold these distinct biases apart from the grid used to diagnose the models.
$lengths=if($Holdout){'0.22u','0.35u'}else{'0.18u','0.5u'}
$gates=if($Holdout){'0.5','0.7','0.9'}else{'0.4','0.6','0.8'}
$drains=if($Holdout){'0.1','0.9'}else{'0.05','1'}
$bodies=if($Holdout){'-0.3','-0.1'}else{'-0.4','0'}
$ErrorActionPreference='Stop'
$profiles=[ordered]@{nominal=''}
if($Geometry){
    if($LowField -or $Saturation){throw 'Run geometry controls independently'}
    # Separate channel reduction, inverse geometry coefficients and their interaction.
    $profiles=[ordered]@{nominal='';offset='lint=10n wint=30n';signed='lint=-5n wint=-10n'
        threshold='lint=10n wint=30n lvth0=0.01 wvth0=-0.005 pvth0=0.002'
        short='ldvt0=0.05 wdvt1=0.02 pdvt2=0.005 lk3=0.1 wk3b=0.02 pw0=1e-7'
        bulk='la0=0.01 wags=0.02 pketa=0.005 lxj=1e-9 wprwg=0.1 pprwb=0.01 rdsw=150'
        combined='lint=10n wint=30n ldvt0=0.05 wdvt1=0.02 pdvt2=0.005 la0=0.01 wags=0.02 pketa=0.005 lvth0=0.01'}
}
if($LowField){
    if($Holdout){throw 'The independent holdout and low-field experiment are separate grids'}
    # Factorial controls isolate mobility degradation and RDSW. Retain each
    # family's original defaults separately, including the zero RDSW of level 49.
    $profiles=[ordered]@{nominal='';bare='ua=0 ub=0 uc=0 rdsw=0';mobility='rdsw=0';
        resistance='ua=0 ub=0 uc=0 rdsw=200';both='rdsw=200'}
    $gates='0.8','0.9'
    $drains='0','0.0001','0.001','0.01','0.05','0.1'
}
if($Saturation){
    if($Holdout -or $LowField){throw 'Run saturation controls on their own grid'}
    # Hold threshold DIBL fixed when varying the output length dependence.
    $profiles=[ordered]@{nominal='';noCentroid='ados=0';shape='ados=0.8 bdos=1.2'
        noOutputDibl='pdiblc1=0 pdiblc2=0';shortOutput='drout=0.48 dsub=0.56'
        lengthModulation='pclm=0.7'}
    $lengths='0.2u','0.45u'
    $gates='0.65','0.85'
    $drains='0.15','0.45','0.75','1.05'
    $bodies='-0.2','0'
}
$type='nmos'
$threshold='0.4'
if($Pmos){
    if(!$Geometry){throw 'PMOS requires the geometry grid'}
    # Reflect DC terminal potentials, but keep the differential drive positive.
    $type='pmos'
    $threshold='-0.4'
    $gates=@($gates|ForEach-Object {"-$_"})
    $drains=@($drains|ForEach-Object {"-$_"})
    $bodies=@($bodies|ForEach-Object {$_.TrimStart('-')})
}
foreach($p in $Engine,$Ngspice){if(!(Test-Path -LiteralPath $p -PathType Leaf)){throw $p}}
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
if(Get-ChildItem -LiteralPath $Output -Force){throw 'Use an empty output directory'}
$Engine=(Resolve-Path -LiteralPath $Engine).Path
$Ngspice=(Resolve-Path -LiteralPath $Ngspice).Path
$Output=(Resolve-Path -LiteralPath $Output).Path
function Read-Value($text){
    if([string]::IsNullOrWhiteSpace($text)){throw 'Missing observation'}
    $v=[double]::Parse($text,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture)
    if(![double]::IsFinite($v)){throw 'Nonfinite observation'}
    $v
}
function Read-Plot($file){
    $lines=[IO.File]::ReadAllLines($file)
    $a=[array]::IndexOf($lines,'Variables:')
    $b=[array]::IndexOf($lines,'Values:')
    $n=$b-$a-1
    if($a -lt 0 -or $n -lt 2 -or $lines.Count -ne $b+1+3*$n){throw "Bad raw data $file"}
    $map=@{}
    for($i=0;$i -lt $n;$i++){
        $name=($lines[$a+1+$i].Trim() -split '\s+')[1]
        $values=@(foreach($j in 0..2){Read-Value (($lines[$b+1+$i+$j*$n] -split '\s+')[-1])})
        $map.Add($name,$values)
    }
    $map
}
function Read-AcConductance($id){
    # The real component of the signed drain current for a unit voltage drive
    # is the small-signal conductance. Do not substitute a DC secant here.
    & $Ngspice -n -D filetype=ascii -b -r "$id-ac.raw" -o "$id-ac.log" "$id-ac.cir" > "$id-ac.stdout"
    if($LASTEXITCODE -or (Select-String -LiteralPath "$id-ac.log" -Pattern 'ignored|unrecognized parameter|Error:')){throw "Check $id-ac.log"}
    $data=Get-Content -LiteralPath "$id-ac.raw"
    $a=[array]::IndexOf($data,'Variables:')
    $b=[array]::IndexOf($data,'Values:')
    $n=$b-$a-1
    # ngspice 47+ emits only the first point for LIN 2. Check the declared
    # size and the complete plot, and compare only the shared 1 Hz point.
    $points=($data|Select-String '^No\. Points:\s+([12])\s*$').Matches
    if($points.Count -ne 1){throw "Bad AC point count $id"}
    $size=[int]$points[0].Groups[1].Value
    if($a -lt 0 -or $n -lt 2 -or $data.Count -ne $b+1+$size*$n){throw "Bad AC plot $id"}
    $map=@{}
    for($i=0;$i -lt $size;$i++){
        for($j=0;$j -lt $n;$j++){
            $key=($data[$a+1+$j].Trim() -split '\s+')[1]
            $pair=($data[$b+1+$j+$i*$n].Trim() -split '\s+')[-1].Split(',')
            if($pair.Length -ne 2){throw "Missing complex data for $key"}
            $real=Read-Value $pair[0]
            $imag=Read-Value $pair[1]
            if($key -eq 'frequency' -and $real -ne ($i+1)){throw 'Wrong frequency'}
            if($key -eq 'v(x)' -and ($real -ne 1 -or $imag -ne 0)){throw 'Wrong excitation'}
            if(!$i){$map.Add($key,$real)}
        }
    }
    if(!$map.ContainsKey('frequency') -or !$map.ContainsKey('v(x)')){throw 'Missing axis or drive'}
    $map
}
Push-Location -LiteralPath $Output
try {
    $levels=if($Saturation){54}else{49,54}
    $results=foreach($level in $levels){
        $oxide=if($level -eq 49){'tox'}else{'toxe'}
        foreach($terminal in 'g','d','b'){
            $id="L$level-$terminal"
            $lines=[Collections.Generic.List[string]]::new()
            $lines.Add("Bias grid $id")
            $lines.Add('Vx x 0 0 AC 1')
            foreach($profile in $profiles.Keys){
                $lines.Add(".model n_$profile $type (level=$level $oxide=4n vth0=$threshold eta0=0.08 etab=-0.07 $($profiles[$profile]))")
            }
            $k=0
            $cells=foreach($profile in $profiles.Keys){foreach($l in $lengths){foreach($g in $gates){
                foreach($d in $drains){foreach($b in $bodies){
                    $k++
                    foreach($pin in 'g','d','b'){
                        $base=if($pin -eq $terminal){'x'}else{'0'}
                        $bias=@{g=$g;d=$d;b=$b}[$pin]
                        $lines.Add("v$pin$k $pin$k $base $bias")
                    }
                    $lines.Add("m$k d$k g$k 0 b$k n_$profile W=2u L=$l")
                    [pscustomobject]@{profile=$profile;signal="i(vd$k)";length=$l;vg=$g;vd=$d;vb=$b}
                }}
            }}}
            foreach($kind in 'dc','ac'){
                $analysis=if($kind -eq 'dc'){'.dc Vx -10u 10u 10u'}else{'.ac lin 2 1 2'}
                $deck="$id-$kind.cir"
                [IO.File]::WriteAllLines((Join-Path $Output $deck),[string[]](@($lines)+@($analysis,'.end')))
                & $Engine run $deck --csv "$id-$kind.csv" --json "$id-$kind.json" > "$id-$kind.out"
                if($LASTEXITCODE){throw "V2 failed $deck"}
            }
            & $Ngspice -n -D filetype=ascii -b -r "$id.raw" -o "$id.log" "$id-dc.cir" > "$id.stdout"
            if($LASTEXITCODE -or (Select-String -LiteralPath "$id.log" -Pattern 'ignored|unrecognized parameter|Error:')){throw "Check $id.log"}
            $ref=Read-Plot (Join-Path $Output "$id.raw")
            if($Geometry){$direct=Read-AcConductance $id}
            $dc=@(Import-Csv -LiteralPath "$id-dc.csv")
            $ac=@(Import-Csv -LiteralPath "$id-ac.csv")
            if($dc.Count -ne 3 -or $ac.Count -ne 2 -or (Read-Value $ac[0].freq_hz) -ne 1){throw 'Wrong grid'}
            foreach($i in 0..2){
                $expected=($i-1)*1e-5
                if([math]::Abs((Read-Value $dc[$i].sweep)-$expected) -gt 1e-15 -or
                   [math]::Abs((Read-Value $ref['v(v-sweep)'][$i])-$expected) -gt 1e-15){throw 'DC axis mismatch'}
            }
            foreach($cell in $cells){
                $s=$cell.signal
                if(!$ref.ContainsKey($s)){throw "missing $s"}
                $y=@($dc|ForEach-Object {Read-Value $_.$s})
                $v=$ref[$s]
                $acSlope=Read-Value $ac[0]."${s}_re"
                $fd=($y[2]-$y[0])/2e-5
                $oracle=($v[2]-$v[0])/2e-5
                if($Geometry -and !$direct.ContainsKey($s)){throw "Missing AC $s"}
                [pscustomobject]@{polarity=$type;directS=if($Geometry){$direct[$s]};profile=$cell.profile;level=$level;terminal=$terminal;length=$cell.length;gate=$cell.vg
                    drain=$cell.vd;body=$cell.vb;signal=$s;current=$y[1];reference=$v[1]
                    absA=[math]::Abs($y[1]-$v[1]);agrees=([math]::Abs($y[1]-$v[1]) -le 1e-9+1e-4*[math]::Abs($v[1]))
                    slope=$fd;ac=$acSlope;referenceSlope=$oracle;absS=[math]::Abs($oracle-$acSlope)
                    consistent=([math]::Abs($acSlope-$fd) -le 1e-12+1e-6*[math]::Abs($fd))}
            }
        }
    }
    $results|Export-Csv -LiteralPath 'grid.csv'
    foreach($group in $results|Group-Object level,profile){
        $dcRows=@($group.Group|Where-Object terminal -eq g)
        [pscustomobject]@{level=$group.Group[0].level;profile=$group.Group[0].profile;points=$dcRows.Count;agree=@($dcRows|Where-Object agrees).Count
            meanAbsA=($dcRows|Measure-Object absA -Average).Average;slopes=$group.Count
            meanAbsS=($group.Group|Measure-Object absS -Average).Average;consistent=@($group.Group|Where-Object consistent).Count}
    }
} finally {Pop-Location}
