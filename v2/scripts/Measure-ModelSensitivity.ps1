# ARCH-QUAL-006. Test observable sensitivity separately from parser disposition.
# Run in a fresh pwsh process to avoid reusing another build of the SDK.
param([Parameter(Mandatory)][string]$SdkDirectory,[Parameter(Mandatory)][string]$Library,
      [Parameter(Mandatory)][string]$Inventory)
$ErrorActionPreference='Stop'
foreach($dir in $SdkDirectory,$Inventory){if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}}
foreach($entry in Import-Csv -LiteralPath "$Inventory/hashes.csv"){
    if((Get-FileHash -LiteralPath $entry.Path).Hash -ne $entry.Hash){throw "Changed input $($entry.Path)"}
}
$env:SPICE_V2_CAPI_LIB=(Resolve-Path -LiteralPath $Library).Path
if(Test-Path -LiteralPath "$Inventory/sensitivity.csv"){throw 'Use a fresh catalog for each sweep'}
$inputs=Import-Csv -LiteralPath "$Inventory/hashes.csv"
foreach($file in $Library,"$SdkDirectory/Spice.Ir.dll","$SdkDirectory/Spice.Sdk.dll"){
    if((Get-FileHash -LiteralPath $file).Hash -notin $inputs.Hash){throw "Unmatched catalog input $file"}
}
foreach($name in 'Spice.Ir','Spice.Sdk'){Add-Type -LiteralPath "$SdkDirectory/$name.dll"}
$backend=[Spice.Sdk.NativeCppBackend]::new($true)
$token=[Threading.CancellationToken]::None
function Measure-Cell($Level,$Field,$Drain,$Gate){
    # All four branch currents, including bulk. The default AC grid ends at 1 MHz.
    $deck="Sensitivity`nVd d 0 $Drain`nVg g 0 $Gate ac 1`nVb b 0 -0.3 ac 0.25`nVs s 0 0`nM1 d g s b n l=0.3u w=2u ad=1p as=1p`n.model n nmos (level=$Level tox=4n vth0=0.4 capmod=0 rdsw=150 $Field)`n.end"
    $dc=$backend.RunSpiceDeckAsync('dc',$deck,[Spice.Ir.AnalysisKind]::OperatingPoint,$null,$token).GetAwaiter().GetResult()
    $ac=$backend.RunSpiceDeckAsync('ac',$deck,[Spice.Ir.AnalysisKind]::Ac,$null,$token).GetAwaiter().GetResult()
    if(!$dc.Complete -or !$ac.Complete){throw "Simulation incomplete $Field $($dc.ErrorMessage) $($ac.ErrorMessage)"}
    if([math]::Abs($ac.ComplexData.AxisValues[-1]-1e6) -gt 1e-5){throw 'frequency'}
    foreach($pin in 'd','g','b','s'){
        $name="i(V$pin)"
        if(!$dc.RealData.SignalValues.ContainsKey($name) -or !$ac.ComplexData.SignalValues.ContainsKey($name)){throw $name}
        $dc.RealData.SignalValues[$name][0]
        $ac.ComplexData.SignalValues[$name][-1].Real
        $ac.ComplexData.SignalValues[$name][-1].Imaginary
    }
}
try{
    $rows=Import-Csv -LiteralPath "$Inventory/probes.csv"
    $controls=@{cjs='0.001';cjd='0.001';cjsws='3e-10';cjswd='3e-10';cjswgs='3e-10';cjswgd='3e-10';lint='10n';wint='25n';lxj='1n';wxj='1n';pxj='1n';lw0='0.1u';ww0='0.1u';pw0='0.1u';delta='0.025';ub='3e-19';tox='5n';toxe='5n';vth0='0.43';vt0='0.43';vto='0.43';clc='0.2u';cle='0.7';vfbcv='-0.85';xpart='1'
        cgso='4e-10';cgdo='4e-10';cgbo='3e-10';cbs='2f';cbd='2f';cit='1e-4';rd='20';rs='20';xj='0.12u'
        u0='350';uo='350';vsat='95000';ld='1n';wd='1n';nlx='0.1u';lpe0='0.1u';w0='3u';is='1p';js='1';jsd='1';jss='1'
        nch='2e17';npeak='2e17';ndep='2e17';nsub='8e16';minv='0.3';voffl='1e-9';a0='0.8';k1='0.45';k2='-0.02'
        ados='0.7';bdos='1.2';prwg='0.3';prwb='0.1';rdswmin='5';drout='0.48';dsub='0.4';pdibl1='0.2';pdibl2='0.01';pdiblc1='0.2';pdiblc2='0.01'}
    $results=foreach($level in 49,54){
        foreach($pair in @(@('0.05','0.5'),@('1','0.9'))){
            $ref=@(Measure-Cell $level '' @pair)
            foreach($row in $rows){
                $k=$row.name
                if($row.profile -ne "nmos-$level" -or $row.status -ne 'parsed' -or $k -in 'level','capmod','permod','binunit','lmax','lmin','wmax','wmin','wr','mobmod','rdsmod'){continue}
                $v=if($controls.ContainsKey($k)){$controls[$k]}elseif($k -match '^[lwp]?ua$'){'2e-10'}elseif($k -match '^[lwp]?ub$'){'1e-19'}elseif($k -match '^[lwp]?uc$'){'-1e-10'}elseif($k -match '^[lwp]?vsat$'){'2000'}elseif($k -match '^[lwp]?rdsw$'){'25'}elseif($k -match '^[lwp]?u0$'){'0.002'}else{'0.01'}
                $values=@(Measure-Cell $level "$k=$v" @pair)
                if($values.Count -ne 12 -or $ref.Count -ne 12){throw $k}
                $peak=0.0
                for($i=0;$i -lt 12;$i++){
                    $delta=[math]::Abs($ref[$i]-$values[$i])
                    if(![double]::IsFinite($delta)){throw $k}
                    $peak=[math]::Max($peak,$delta/(1e-16+1e-9*[math]::Abs($ref[$i])))
                }
                [pscustomobject]@{level=$level;parameter=$k;token="$k=$v";drain=$pair[0];gate=$pair[1];peakNormalized=$peak;responds=($peak -gt 1)}
            }
        }
    }
    $results|Export-Csv -LiteralPath "$Inventory/sensitivity.csv"
    $results|Group-Object level,responds|Select-Object Name,Count
}finally{$backend.Dispose()}
