# ARCH-QUAL-019. Exercise both edges of a loaded complementary inverter.
# Compare on the oracle time axis, but integrate energy on each native mesh.
param([Parameter(Mandatory)][string]$Engine,[Parameter(Mandatory)][string]$Ngspice,
      [Parameter(Mandatory)][string]$Output,
      [ValidateSet(1,2,4,8)][int]$RefineNativeBy=1,[string]$ReferenceDirectory,
      [ValidateSet(1,2)][int]$ReferenceStepPs=2,
      [ValidateSet('default','trap','bdf2')][string]$NativeMethod='default')
$ErrorActionPreference='Stop'
foreach($tool in $Engine,$Ngspice){if(!(Test-Path -LiteralPath $tool -PathType Leaf)){throw $tool}}
if(!(Test-Path -LiteralPath $Output -PathType Container) -or (Get-ChildItem -LiteralPath $Output -Force)){throw $Output}
$Engine=(Resolve-Path -LiteralPath $Engine).Path
$Ngspice=(Resolve-Path -LiteralPath $Ngspice).Path
function Read-Scalar([string]$text){
    $v=[double]::Parse($text,[Globalization.NumberStyles]::Float,[cultureinfo]::InvariantCulture)
    if(![double]::IsFinite($v)){throw 'Nonfinite trace'}
    $v
}
function Measure-Edges($trace){
    if($trace.Count -lt 3 -or $trace[0].t -ne 0 -or [math]::Abs($trace[-1].t-9e-9) -gt 1e-20){throw 'Incomplete trace'}
    $edges=@()
    $energy=0.0
    $a=$trace[0]
    for($i=1;$i -lt $trace.Count;$i++){
        $b=$trace[$i]
        $dt=$b.t-$a.t
        if($dt -le 0){throw 'Unordered trace'}
        # Supply current is positive into its positive terminal.
        $energy-=0.6*($a.amps+$b.amps)*$dt
        if(($a.v -ge 0.6) -ne ($b.v -ge 0.6)){
            $edges+=$a.t+$dt*(0.6-$a.v)/($b.v-$a.v)
        }
        $a=$b
    }
    if($edges.Count -ne 2 -or $trace[0].v -lt 1.19 -or $trace[-1].v -lt 1.19 -or
       $edges[0] -le 1.5e-9 -or $edges[0] -ge 5e-9 -or $edges[1] -le 5.5e-9 -or $energy -le 0){throw 'Unexpected switching or energy'}
    [pscustomobject]@{fall=$edges[0]-1.5e-9;rise=$edges[1]-5.5e-9;energy=$energy}
}
# Refine the native mesh relative to the chosen oracle grid. Replay the frozen
# oracle only when the original deck and reference executable match.
if($ReferenceDirectory){
    if(!(Test-Path -LiteralPath $ReferenceDirectory -PathType Container)){throw $ReferenceDirectory}
    $ReferenceDirectory=(Resolve-Path -LiteralPath $ReferenceDirectory).Path
    $manifest=Import-Csv -LiteralPath "$ReferenceDirectory/reference.csv"
    $hashes=Import-Csv -LiteralPath "$ReferenceDirectory/tools.csv"
    if($hashes.Count -ne 2 -or $hashes[1].Hash -ne (Get-FileHash -LiteralPath $Ngspice).Hash){throw 'Reference executable changed'}
}
Push-Location -LiteralPath $Output
try{
    Get-FileHash -LiteralPath $Engine,$Ngspice|Export-Csv -LiteralPath 'tools.csv'
    $results=foreach($level in 49,54){
        $ox=if($level -eq 49){'tox'}else{'toxe'}
        $card="level=$level $ox=4n u0=350 capmod=0 cgso=1e-10 cgdo=1e-10 cgbo=0 cf=0"
        $id="sw$level"
        @("Switch $level",'Vdd rail 0 1.2','Vin in 0 PWL(0 0 1n 0 2n 1.2 5n 1.2 6n 0 9n 0)',
          'Mn out in 0 0 n w=2u l=0.25u','Mp out in rail rail p w=2u l=0.25u',
          ".model n nmos ($card vth0=0.4)",".model p pmos ($card vth0=-0.4)",
          'Cload out 0 10f',".tran ${ReferenceStepPs}p 9n",'.end')|Set-Content -LiteralPath "$id.cir"
        $nativeDeck="$id.cir"
        if($RefineNativeBy -gt 1){
            $step=($ReferenceStepPs/$RefineNativeBy).ToString([cultureinfo]::InvariantCulture)
            $nativeDeck="$id-refined.cir"
            (Get-Content -LiteralPath "$id.cir" -Raw).Replace(".tran ${ReferenceStepPs}p 9n",".tran ${step}p 9n")|Set-Content -LiteralPath $nativeDeck -NoNewline
        }
        # A method override is a native diagnostic only. Never change the reference deck.
        [string[]]$methodArgs = @(if($NativeMethod -ne 'default'){'--method';$NativeMethod})
        & $Engine run $nativeDeck @methodArgs --csv "$id.csv" --json "$id.json" > "$id.stdout"
        if($LASTEXITCODE){throw "Failed $id"}
        if($ReferenceDirectory){
            if((Get-FileHash -LiteralPath "$id.cir").Hash -ne (Get-FileHash -LiteralPath "$ReferenceDirectory/$id.cir").Hash){throw 'Reference deck changed'}
            foreach($ext in 'raw','log'){Copy-Item -LiteralPath "$ReferenceDirectory/$id.$ext" -Destination "$id.$ext"}
        }else{
            & $Ngspice -n -D filetype=ascii -b -o "$id.log" -r "$id.raw" "$id.cir" > "$id.ng"
            if($LASTEXITCODE){throw "Oracle failed $id"}
        }
        if($ReferenceDirectory){
            # Check the copied bytes, including the log used to reject ignored parameters.
            foreach($ext in 'cir','raw','log'){
                $entry=@($manifest|Where-Object {$_.File -eq "$id.$ext"})
                if($entry.Count -ne 1 -or $entry[0].Hash -ne (Get-FileHash -LiteralPath "$id.$ext").Hash){throw "Reference integrity failure $id.$ext"}
            }
        }
        if((Select-String -LiteralPath "$id.log" -Pattern 'ignored|unrecognized parameter|Error:|aborted')){throw "Check $id.log"}
        # Batch -r and interactive write differ in blank lines between points.
        # Keep all numerical lines and still require the exact declared count.
        $data=@(Get-Content -LiteralPath "$id.raw"|Where-Object {$_.Trim()})
        if($data[0] -ne "Title: switch $level" -or $data -notcontains 'Plotname: Transient Analysis' -or $data -notcontains 'Flags: real'){throw 'Unexpected reference plot'}
        $a=[array]::IndexOf($data,'Variables:')
        $b=[array]::IndexOf($data,'Values:')
        $n=$b-$a-1
        $header=($data|Select-String '^No\. Points:\s+(\d+)\s*$').Matches
        if($a -lt 0 -or $n -lt 3 -or $header.Count -ne 1 -or $data.Count -ne $b+1+$n*[int]$header[0].Groups[1].Value){throw 'Malformed raw plot'}
        $index=@{}
        for($j=0;$j -lt $n;$j++){$index.Add(($data[$a+1+$j].Trim() -split '\s+')[1],$j)}
        foreach($name in 'time','v(out)','i(vdd)'){if(!$index.ContainsKey($name)){throw $name}}
        $ref=@(for($i=$b+1;$i -lt $data.Count;$i+=$n){
            [pscustomobject]@{t=Read-Scalar (($data[$i+$index.time].Trim() -split '\s+')[-1])
                v=Read-Scalar $data[$i+$index['v(out)']];amps=Read-Scalar $data[$i+$index['i(vdd)']]}
        })
        $sim=@(Import-Csv -LiteralPath "$id.csv"|ForEach-Object {
            [pscustomobject]@{t=Read-Scalar $_.time_s;v=Read-Scalar $_.'v(out)';amps=Read-Scalar $_.'i(Vdd)'}
        })
        $x=Measure-Edges $sim
        $y=Measure-Edges $ref
        $j=1
        $voltage=$current=0
        $peakV=$peakA=$vTime=$iTime=0.0
        foreach($pt in $ref){
            while($j -lt $sim.Count-1 -and $sim[$j].t -lt $pt.t){$j++}
            $lo=$sim[$j-1];$hi=$sim[$j]
            $f=($pt.t-$lo.t)/($hi.t-$lo.t)
            if($f -lt -1e-8 -or $f -gt 1.00000001){throw 'No bracketing samples'}
            $dv=[math]::Abs($lo.v+$f*($hi.v-$lo.v)-$pt.v)
            $di=[math]::Abs($lo.amps+$f*($hi.amps-$lo.amps)-$pt.amps)
            if($dv -gt $peakV){$peakV=$dv;$vTime=$pt.t}
            if($di -gt $peakA){$peakA=$di;$iTime=$pt.t}
            if($dv -le 1e-6+1e-4*[math]::Abs($pt.v)){$voltage++}
            if($di -le 1e-9+1e-4*[math]::Abs($pt.amps)){$current++}
        }
        [pscustomobject]@{level=$level;nativeMethod=$NativeMethod;referenceStepPs=$ReferenceStepPs;nativeStepPs=$ReferenceStepPs/$RefineNativeBy;points=$ref.Count;nativePoints=$sim.Count;voltage=$voltage;current=$current
            peakV=$peakV;peakA=$peakA;peakVTimePs=$vTime*1e12;peakATimePs=$iTime*1e12
            fallPs=$x.fall*1e12;refFallPs=$y.fall*1e12;risePs=$x.rise*1e12;refRisePs=$y.rise*1e12
            energyFj=$x.energy*1e15;refEnergyFj=$y.energy*1e15}
    }
    Get-FileHash -LiteralPath 'sw49.cir','sw49.raw','sw49.log','sw54.cir','sw54.raw','sw54.log' |
        Select-Object @{Name='File';Expression={Split-Path -Leaf $_.Path}},Hash | Export-Csv -LiteralPath 'reference.csv'
    $results|Export-Csv -LiteralPath 'switching.csv'
    $results
    if($results|Where-Object {$_.points -ne $_.voltage -or $_.points -ne $_.current}){throw 'Trace mismatch. See switching.csv'}
}finally{Pop-Location}
