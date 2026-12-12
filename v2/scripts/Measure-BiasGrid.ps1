# ARCH-QUAL-006. Perturb one independent terminal at a time on isolated NMOS cells.
# The DC central difference measures signed current entering the drain supply.
param([Parameter(Mandatory)][string]$Engine,[Parameter(Mandatory)][string]$Ngspice,
      [Parameter(Mandatory)][string]$Output,[switch]$Holdout)
# Hold these distinct biases apart from the grid used to diagnose the models.
$lengths=if($Holdout){'0.22u','0.35u'}else{'0.18u','0.5u'}
$gates=if($Holdout){'0.5','0.7','0.9'}else{'0.4','0.6','0.8'}
$drains=if($Holdout){'0.1','0.9'}else{'0.05','1'}
$bodies=if($Holdout){'-0.3','-0.1'}else{'-0.4','0'}
$ErrorActionPreference='Stop'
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
Push-Location -LiteralPath $Output
try {
    $results=foreach($level in 49,54){
        $oxide=if($level -eq 49){'tox'}else{'toxe'}
        foreach($terminal in 'g','d','b'){
            $id="L$level-$terminal"
            $lines=[Collections.Generic.List[string]]::new()
            $lines.Add("Bias grid $id")
            $lines.Add('Vx x 0 0 AC 1')
            $lines.Add(".model n1 nmos (level=$level $oxide=4n vth0=0.4 eta0=0.08 etab=-0.07)")
            $k=0
            $cells=foreach($l in $lengths){foreach($g in $gates){
                foreach($d in $drains){foreach($b in $bodies){
                    $k++
                    foreach($pin in 'g','d','b'){
                        $base=if($pin -eq $terminal){'x'}else{'0'}
                        $bias=@{g=$g;d=$d;b=$b}[$pin]
                        $lines.Add("v$pin$k $pin$k $base $bias")
                    }
                    $lines.Add("m$k d$k g$k 0 b$k n1 W=2u L=$l")
                    [pscustomobject]@{signal="i(vd$k)";length=$l;vg=$g;vd=$d;vb=$b}
                }}
            }}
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
                [pscustomobject]@{level=$level;terminal=$terminal;length=$cell.length;gate=$cell.vg
                    drain=$cell.vd;body=$cell.vb;signal=$s;current=$y[1];reference=$v[1]
                    absA=[math]::Abs($y[1]-$v[1]);agrees=([math]::Abs($y[1]-$v[1]) -le 1e-9+1e-4*[math]::Abs($v[1]))
                    slope=$fd;ac=$acSlope;referenceSlope=$oracle;absS=[math]::Abs($oracle-$acSlope)
                    consistent=([math]::Abs($acSlope-$fd) -le 1e-12+1e-6*[math]::Abs($fd))}
            }
        }
    }
    $results|Export-Csv -LiteralPath 'grid.csv'
    foreach($group in $results|Group-Object level){
        $dcRows=@($group.Group|Where-Object terminal -eq g)
        [pscustomobject]@{level=$group.Name;points=$dcRows.Count;agree=@($dcRows|Where-Object agrees).Count
            meanAbsA=($dcRows|Measure-Object absA -Average).Average;slopes=$group.Count
            meanAbsS=($group.Group|Measure-Object absS -Average).Average;consistent=@($group.Group|Where-Object consistent).Count}
    }
} finally {Pop-Location}
