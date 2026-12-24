# ARCH-QUAL-035. These are execution and stimulus checks, not an oracle for
# internal nodes. Compare-OriginalCorpus separately checks all mapped values.
param([Parameter(Mandatory)][string]$Corpus,[Parameter(Mandatory)][string]$Engine,
      [Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
foreach($dir in $Corpus,$Output){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
if(!(Test-Path -LiteralPath $Engine -PathType Leaf)){throw $Engine}
$root=Join-Path $Output ('startup-'+[guid]::NewGuid().ToString('N'))
if(Test-Path -LiteralPath $root){throw $root}
New-Item -Path $root -ItemType Directory|Out-Null
if(!(Test-Path -LiteralPath $root -PathType Container)){throw $root}

foreach($name in 'mosmem','fourbitadder'){
    $inputPath=Join-Path $Corpus "general/$name.cir"
    $base=Join-Path $root $name
    & $Engine run $inputPath --csv "$base.csv" --json "$base.json" *> "$base.log"
    if($LASTEXITCODE){throw "Failed $base"}
    $points=Import-Csv -LiteralPath "$base.csv"
    $end=if($name -eq 'mosmem'){2e-6}else{6e-9}
    $rail=if($name -eq 'mosmem'){'v(9)'}else{'v(99)'}
    # Independent ngspice-47+ initial bias, using the corpus voltage bound.
    # A correct source waveform alone cannot detect an incorrect startup root.
    $node,$bias=if($name -eq 'mosmem'){'v(5)',2.668511268524382}else{'v(9)',0.01783979722400932}
    if(!$points -or $null -eq $points[0].$node -or ![double]::IsFinite([double]$points[0].$node) -or
       [math]::Abs([double]$points[0].$node-$bias) -gt (1e-6+1e-4*[math]::Abs($bias))){
        throw "Initial bias $node in $base"
    }
    $last=-1.0
    foreach($row in $points){
        $t=[double]$row.time_s
        if($null -eq $row.time_s -or ![double]::IsFinite($t) -or $t -le $last){throw "Time axis $name"}
        # First bit of the adder rises from 0 to 3 V in 10 ns. The memory
        # word line rises after 20 ns, then falls from 2 V at 240 ns.
        $v=if($name -eq 'fourbitadder'){3e8*$t}else{
            [math]::Max(0.0,[math]::Min(2.0,[math]::Min(($t-20e-9)*1e8,(740e-9-$t)*4e6)))
        }
        foreach($key in $rail,'v(1)'){
            $expected=if($key -eq $rail){5.0}else{$v}
            if($null -eq $row.$key -or ![double]::IsFinite([double]$row.$key) -or
               [math]::Abs([double]$row.$key-$expected) -gt 1e-8){throw "Stimulus $key at $t in $base"}
        }
        $last=$t
    }
    if($points.Count -lt 2 -or [double]$points[0].time_s -ne 0 -or
       [math]::Abs($last-$end) -gt 1e-12*$end){throw "Incomplete $name"}
    "$name completed $($points.Count) samples"
}
# A sufficiently large shunt permits a root, but 1 mA + V^2 is always
# positive without it. No artificial solution may be published.
$base=Join-Path $root 'inconsistent'
[IO.File]::WriteAllText("$base.cir","Impossible KCL`nB1 x 0 I={1m+v(x)*v(x)}`n.op`n.end`n")
& $Engine run "$base.cir" --json "$base.json" --csv "$base.csv" *> "$base.log"
if($LASTEXITCODE -ne 4 -or (Test-Path -LiteralPath "$base.csv") -or
   (Test-Path -LiteralPath "$base.json")){throw "Expected numerical failure at $base"}
'Inconsistent KCL rejected without publication'
