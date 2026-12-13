# ARCH-QUAL-016. Both devices drive an unconstrained output. Compare the
# transfer curve, supply current and independent switching-point symmetry.
param([Parameter(Mandatory)][string]$Engine,[Parameter(Mandatory)][string]$Ngspice,
      [Parameter(Mandatory)][string]$Output,[switch]$RefinedReference)
$ErrorActionPreference='Stop'
foreach($file in $Engine,$Ngspice){if(!(Test-Path -LiteralPath $file -PathType Leaf)){throw $file}}
if(!(Test-Path -LiteralPath $Output -PathType Container) -or (Get-ChildItem -LiteralPath $Output -Force)){throw $Output}
$Engine=(Resolve-Path -LiteralPath $Engine).Path
$Ngspice=(Resolve-Path -LiteralPath $Ngspice).Path
function Read-Sample($s){
    $v=[double]::Parse($s,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture)
    if(![double]::IsFinite($v)){throw 'Nonfinite inverter sample'}
    $v
}
Push-Location -LiteralPath $Output
try{
    $rows=foreach($level in 49,54){
        $oxide=if($level -eq 49){'tox'}else{'toxe'}
        $id="inv$level"
        # Matched channel mobility and geometry make Vout=VDD/2 a known
        # solution at Vin=VDD/2 without imposing a voltage on the output node.
        $card="level=$level $oxide=4n u0=350 lint=10n wint=25n ldvt0=0.05"
        $deck=@("Complementary inverter $level",'Vdd rail 0 1.2','Vin in 0 0',
            'Mn out in 0 0 n w=2u l=0.25u','Mp out in rail rail p w=2u l=0.25u',
            ".model n nmos ($card vth0=0.4)",".model p pmos ($card vth0=-0.4)",
            '.dc Vin 0 1.2 0.01','.end')
        [IO.File]::WriteAllLines((Join-Path (Get-Location).Path "$id.cir"),[string[]]$deck)
        & $Engine run "$id.cir" --csv "$id.csv" --json "$id.json" > "$id.stdout"
        if($LASTEXITCODE){throw "Native $id failed"}
        # Preserve the stock run. A separate diagnostic tightens only the oracle
        # convergence tolerances, never the comparison limits or the V2 input.
        $reference="$id.cir"
        if($RefinedReference){
            $reference="$id-tight.cir"
            [IO.File]::WriteAllLines((Join-Path (Get-Location).Path $reference),[string[]](@($deck[0],'.options reltol=1e-8 abstol=1e-15 vntol=1e-10')+$deck[1..($deck.Count-1)]))
        }
        & $Ngspice -n -D filetype=ascii -b -r "$id.raw" -o "$id.log" $reference > "$id.ng"
        if($LASTEXITCODE -or (Select-String -LiteralPath "$id.log" -Pattern 'ignored|unrecognized parameter|Error:|failed')){throw "Check $id.log"}
        $native=@(Import-Csv -LiteralPath "$id.csv")
        $data=Get-Content -LiteralPath "$id.raw"
        $a=[array]::IndexOf($data,'Variables:')
        $b=[array]::IndexOf($data,'Values:')
        $n=$b-$a-1
        if($a -lt 0 -or $n -lt 4 -or $data.Count -ne $b+1+121*$n -or $native.Count -ne 121){throw "Incomplete $id"}
        $index=@{}
        for($j=0;$j -lt $n;$j++){$index.Add(($data[$a+1+$j].Trim() -split '\s+')[1],$j)}
        foreach($name in 'v(in)','v(out)','i(vdd)'){if(!$index.ContainsKey($name)){throw $name}}
        $last=1.2
        for($i=0;$i -le 120;$i++){
            $r=$native[$i]
            $x=@{}
            foreach($name in 'v(in)','v(out)','i(vdd)'){
                $x[$name]=Read-Sample (($data[$b+1+$i*$n+$index[$name]].Trim() -split '\s+')[-1])
            }
            $volts=Read-Sample $r.'v(out)'
            $amps=Read-Sample $r.'i(vdd)'
            foreach($axis in (Read-Sample $r.sweep),(Read-Sample $r.'v(in)'),$x['v(in)']){
                if([math]::Abs($axis-$i*0.01) -gt 1e-12){throw "Input axis $id $i"}
            }
            [pscustomobject]@{refined=[bool]$RefinedReference;level=$level;vin=$x['v(in)'];vout=$volts;refV=$x['v(out)'];current=$amps;refA=$x['i(vdd)']
                voltageOk=[math]::Abs($volts-$x['v(out)']) -le 1e-6+1e-4*[math]::Abs($x['v(out)'])
                currentOk=[math]::Abs($amps-$x['i(vdd)']) -le 1e-9+1e-4*[math]::Abs($x['i(vdd)'])
                physicsOk=$volts -ge -1e-6 -and $volts -le $last+1e-6 -and ($i -ne 60 -or [math]::Abs($volts-0.6) -lt 1e-6)}
            $last=$volts
        }
    }
    $rows|Export-Csv -LiteralPath 'inverter.csv'
    $rows|Group-Object level,voltageOk,currentOk,physicsOk|Select-Object Name,Count
    if($rows|Where-Object {!$_.voltageOk -or !$_.currentOk -or !$_.physicsOk}){throw 'Inverter disagreement. See inverter.csv'}
}finally{Pop-Location}
