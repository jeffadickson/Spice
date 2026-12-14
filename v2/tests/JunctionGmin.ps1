# ARCH-QUAL-022. Isolate each junction at reverse bias. Only the resistor
# control touches a passive current path. Each AC excitation is one volt.
param([Parameter(Mandatory)][string]$Engine,[Parameter(Mandatory)][string]$Output,
      [string]$Ngspice)
$ErrorActionPreference='Stop'
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
foreach($exe in @($Engine,$Ngspice)){if($exe -and !(Test-Path -LiteralPath $exe -PathType Leaf)){throw $exe}}
$base=Join-Path $Output ('junction-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $base|Out-Null
if(!(Test-Path -LiteralPath $base -PathType Container)){throw $base}
$body=@'
Gmin reference
Vd d 0 -1 ac 1
D1 d 0 dm area=3 m=2
.model dm d(is=1e-20)
Vb b 0 -1 ac 1
Q1 0 b 0 qmod 3 m=2
.model qmod npn(is=1e-20)
Vbulk bulk 0 -1 ac 1
M1 0 0 0 bulk mm w=10u l=1u m=2
.model mm nmos(level=1)
Vgate gate 0 -1 ac 1
J1 0 gate 0 jm 3 m=2
.model jm njf(is=1e-20)
Vz z 0 -1 ac 1
Z1 0 z 0 zm area=3 m=2
.model zm nmf(level=1 is=1e-20)
Vx x 0 -1 ac 1
R1 x 0 1k
'@
function Invoke-Native($id,$text,$exit=0){
    $path=Join-Path $base $id
    [IO.File]::WriteAllText("$path.cir",$text+[char]10+'.end'+[char]10)
    & $Engine run "$path.cir" --csv "$path.csv" --json "$path.json" *> "$path.log"
    if($LASTEXITCODE -ne $exit){throw "$id exit $LASTEXITCODE. See $path.log"}
    if($exit){
        if(Test-Path -LiteralPath "$path.csv"){throw "$id published a rejected run"}
        return
    }
    Import-Csv -LiteralPath "$path.csv"
}
$pushed=$false
$old=$env:SPICE_ASCIIRAWFILE
$checks=0
$refs=0
$worst=0.0
try{
    $Engine=(Resolve-Path -LiteralPath $Engine).Path
    if($Ngspice){$Ngspice=(Resolve-Path -LiteralPath $Ngspice).Path}
    $base=(Resolve-Path -LiteralPath $base).Path
    # BSIM3 writes a model check log in its working directory.
    Push-Location -LiteralPath $base
    $pushed=$true
    $env:SPICE_ASCIIRAWFILE='1'
    foreach($level in 1,49,54){
        foreach($kind in 'op','ac'){
            $directive=if($kind -eq 'op'){'.op'}else{'.ac lin 1 1 1'}
            $id="level-$level-$kind"
            $deck=$body.Replace('level=1)',"level=$level)") + [char]10 + '.options gmin=1u' + [char]10 + $directive
            $rows=@(Invoke-Native $id $deck)
            $values=@{}
            if($kind -eq 'op'){
                foreach($pt in $rows){$values.Add($pt.signal,$pt.value)}
            }else{
                if($rows.Count -ne 1){throw "$id expected one AC point"}
                foreach($field in $rows[0].PSObject.Properties){
                    if($field.Name.EndsWith('_re')){$values.Add(($field.Name -replace '_re$',''),$field.Value)}
                }
            }
            $ref=@{}
            if($Ngspice){
                $path=Join-Path $base $id
                & $Ngspice -n -b -r "$path.raw" -o "$path.ng.log" "$path.cir" *> "$path.stdout"
                if($LASTEXITCODE){throw "$id ngspice failed"}
                $raw=Get-Content -LiteralPath "$path.raw"
                $n=if($kind -eq 'op'){12}else{13}
                if($raw[6] -notmatch '^No. Points:\s+1\s*$' -or $raw.Count -ne 9+2*$n){throw "$id unexpected plot"}
                for($i=0;$i -lt $n;$i++){
                    $name=($raw[8+$i].Trim() -split '\s+')[1]
                    $value=($raw[9+$n+$i].Trim() -split '\s+')[-1].Split(',')[0]
                    $ref.Add($name,[double]::Parse($value,[cultureinfo]::InvariantCulture))
                }
            }
            $multipliers=@{Vd=1;Vb=4;Vbulk=$(if($level -eq 1){2}else{4});Vgate=4;Vz=4;Vx=1000}
            foreach($key in $multipliers.Keys){
                $name="i($key)"
                $actual=[double]::Parse($values[$name],[cultureinfo]::InvariantCulture)
                $expected=$multipliers[$key]*1e-6
                if($kind -eq 'ac'){$expected=-$expected}
                if(!([math]::Abs($actual-$expected) -le 1e-12)){throw "$id $name = $actual expected $expected"}
                $checks++
                if($Ngspice){
                    if(!$ref.ContainsKey($name)){throw "missing $name"}
                    $err=[math]::Abs($actual-$ref[$name])
                    if(!($err -le 1e-12)){throw "$id $name error $err"}
                    $worst=[math]::Max($worst,$err)
                    $refs++
                }
            }
        }
    }
    $simple="Diode control"+[char]10+"V1 d 0 -1"+[char]10+"D1 d 0 dm"+[char]10
    foreach($case in @(@('zero','0','',0),@('local','1u','gmin=0',0),@('override','1u','gmin=2u',2e-6))){
        $deck=$simple+".model dm D(is=1e-20 $($case[2]))"+[char]10+".opt gmin=$($case[1])"+[char]10+'.tran 1n 3n'
        $rows=@(Invoke-Native $case[0] $deck)
        if($rows.Count -lt 2){throw 'missing transient'}
        foreach($pt in $rows){
            if(!([math]::Abs([double]::Parse($pt.'i(V1)',[cultureinfo]::InvariantCulture)-$case[3]) -lt 1e-15)){throw $case[0]}
            $checks++
        }
    }
    # Exercise the live checkpoint path with an explicit nonzero floor.
    $pulse=$simple+'.model dm D(is=1e-20)'+[char]10+'.options gmin=1u'+[char]10+'.tran 1n 3n'
    $batch=@(Invoke-Native 'leak' $pulse)
    & $Engine run leak.cir --checkpoint state.json --csv live.csv --json live.json *> live.log
    if($LASTEXITCODE -ne 0){throw "live step failed in $base"}
    $live=@(Import-Csv -LiteralPath live.csv)
    foreach($series in @($batch,$live)){
        if($series.Count -lt 2 -or [double]$series[-1].time_s -ne 3e-9){throw 'incomplete transient'}
        foreach($pt in $series){
            if(!([math]::Abs([double]::Parse($pt.'i(V1)',[cultureinfo]::InvariantCulture)-1e-6) -lt 1e-15)){throw 'leakage current'}
            $checks++
        }
    }
    # A parameterized global option before model declaration must also be
    # visible inside repeated subcircuits. Current is positive into V1.
    foreach($exponent in -10,-8,-6,-4){
        $deck=@'
Parallel devices
.param floor=1eEXPONENT
.options gmin={floor}
.subckt clamp pin
D1 pin 0 dm
.ends
.model dm D(is=1e-20)
V1 d 0 -1
X1 d clamp
X2 d clamp
.op
'@
        $points=@(Invoke-Native "parallel$exponent" ($deck.Replace('EXPONENT',"$exponent")))
        $sense=@($points|Where-Object signal -eq 'i(V1)')
        if($sense.Count -ne 1 -or !([math]::Abs([double]$sense[0].value-2*[math]::Pow(10,$exponent)) -lt 1e-15)){throw "parallel $exponent"}
        $checks++
    }
    # Cross the four-device batching threshold. Each reverse-biased MOS
    # contributes two junctions and each standalone diode contributes one.
    foreach($size in 3,4,9){
        $devices=foreach($index in 1..$size){
            "M$index 0 0 0 b mm w=10u l=1u"
            "D$index b 0 dm"
        }
        $bank=@('Array','V1 b 0 -1','.model mm nmos(level=1)','.model dm D(is=1e-20)')+
              $devices+@('.options gmin=1u','.op')
        $sense=@(Invoke-Native "bank$size" ($bank -join [char]10)|Where-Object signal -eq 'i(V1)')
        if($sense.Count -ne 1 -or !([math]::Abs([double]$sense[0].value-3e-6*$size) -lt 1e-12)){throw "bank $size"}
        $checks++
    }
    Invoke-Native negative ($body+[char]10+'.option gmin=-1p'+[char]10+'.op') 3
    if($refs){ "ngspice real-current checks $refs, peak difference $worst A" }
    "Passed $checks analytical checks and 1 rejection. $base"
}finally{
    $env:SPICE_ASCIIRAWFILE=$old
    if($pushed){Pop-Location}
}
