# Original inputs in RSpice's vendored Xyce suite, exercised with ngspice semantics.
# Stage on a disposable drive. Preserve bytes and do not require Git metadata on exFAT.
param([Parameter(Mandatory)][string]$Source,[Parameter(Mandatory)][string]$Destination)
$ErrorActionPreference='Stop'
$root=Join-Path $Source 'tests/xyce/Netlists'
if(!(Test-Path -LiteralPath $root -PathType Container)){throw $root}
if(!(Test-Path -LiteralPath (Split-Path $Destination) -PathType Container) -or
   (Test-Path -LiteralPath $Destination)){throw $Destination}
$cases=@(
    'VCCS/vccs.cir'
    'VCCS/vccs_m.cir'
    'VCCS/vccs_m_baseline.cir'
    'VCCS/vccs_nl1_m.cir'
    'VCCS/vccs_nl2_m.cir'
    'VCCS/vccs_nl3_m.cir'
    'VCCS/vccs_nl4_m.cir'
    'VCVS/vcvs.cir'
    'ACtests/RC_simple.cir'
    'ACtests/lowpass_old.cir'
    'ACtests/reg0.cir'
    'ACtests/diffpair_spiceManOld.cir'
    'NMOS1_DC/nmos1.cir'
    'PMOS1_DC/pmos1.cir'
    'NPN_DC/npn1.cir'
    'PNP_DC/pnp1.cir'
    'NJFET_DC/njfet-2109.cir'
    'PJFET_DC/pjfet-2108.cir'
    'CCCS/ftest.cir'
    'RLC/rlc.cir'
)
New-Item -ItemType Directory -Path $Destination|Out-Null
if(!(Test-Path -LiteralPath $Destination -PathType Container)){throw $Destination}
foreach($name in $cases){
    $path=Join-Path $root $name
    if(!(Test-Path -LiteralPath $path -PathType Leaf)){throw $path}
    $copy=Join-Path $Destination ($name.Replace('/','__'))
    Copy-Item -LiteralPath $path -Destination $copy
    if((Get-FileHash -LiteralPath $path).Hash -ne (Get-FileHash -LiteralPath $copy).Hash){throw $name}
}
