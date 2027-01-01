# ARCH-QUAL-082. Run from the same x64 developer shell as Build-SoiQualification.
# Train on device tests only. Keep complete oscillator recordings out of training.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Source,
      [Parameter(Mandatory)][string]$Output,
      [Parameter(Mandatory)][string]$Corpus,
      [Parameter(Mandatory)][string]$ChargeTest)
$ErrorActionPreference='Stop'
foreach($dir in $Source,$Output,$Corpus,"$PSScriptRoot/../cpp/osdi"){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
if(!(Test-Path -LiteralPath $ChargeTest -PathType Leaf)){throw $ChargeTest}
$Source=(Resolve-Path -LiteralPath $Source).Path
$Output=(Resolve-Path -LiteralPath $Output).Path
$Corpus=(Resolve-Path -LiteralPath $Corpus).Path
$ChargeTest=(Resolve-Path -LiteralPath $ChargeTest).Path
if(Get-ChildItem -LiteralPath $Output -Force){throw 'Profile build requires an empty output directory'}
$cc=(Get-Command clang-cl.exe -CommandType Application).Source
$merge=Join-Path (Split-Path $cc) 'llvm-profdata.exe'
if(!(Test-Path -LiteralPath $merge -PathType Leaf)){throw $merge}
$base="$Output/control"
$train="$Output/training"
$result="$Output/provider"
foreach($dir in $base,$train,$result){
    New-Item -ItemType Directory -Path $dir | Out-Null
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}

# Reuse the pin-checked builder's unchanged objects. Only the bridge and
# the isothermal load get IR counters. DD regressed with PGO on this host.
function Build-ProfilePass([string]$Directory,[string]$ProfileFlag){
    Push-Location -LiteralPath $Directory
    try {
        Copy-Item -LiteralPath "$base/b3soidd.osdi" -Destination $Directory
        foreach($family in 'fd','pd'){
            $id="b3soi$family"
            $dir="$Source/src/spicelib/devices/bsim3soi_$family"
            if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
            $objects=foreach($suffix in '','mpar','set','temp','check','acld','ld'){
                "$base/$id$suffix.clang-cl.obj"
            }
            $flags=@('/nologo','/std:c11','/O2','/MD','/D_CRT_SECURE_NO_WARNINGS','/DHAVE_CONFIG_H',
                     "/I$Source/visualc/src/include","/I$Source/src/include","/I$dir","/I$PSScriptRoot/../cpp/osdi",
                     '/clang:-O3','/clang:-ffp-contract=off','/clang:-fno-math-errno',
                     '/DSPICE_SOI_ISOTHERMAL',"/D$($family.ToUpperInvariant())_KERNEL",$ProfileFlag)
            & $cc @flags /LD "$PSScriptRoot/SoiQualification.c" "$base/$id.isothermal.generated.c" @objects /link "/OUT:$id.osdi"
            if($LASTEXITCODE){throw "Profile compile failed for $id"}
        }
    } finally {Pop-Location}
}
$oldTemp,$oldTmp,$oldProfile=$env:TEMP,$env:TMP,$env:LLVM_PROFILE_FILE
try {
    $env:TEMP=$env:TMP=$Output
    & "$PSScriptRoot/Build-SoiQualification.ps1" -Source $Source -Output $base -Compiler clang-cl
    Build-ProfilePass $train '/clang:-fprofile-generate'
    # Each DLL has its own runtime. A shared default filename loses counters.
    $env:LLVM_PROFILE_FILE="$train/%m.profraw"
    & $ChargeTest $train $Corpus *> "$Output/training.log"
    if($LASTEXITCODE){throw "Training failed ($LASTEXITCODE)"}
    $env:LLVM_PROFILE_FILE=$oldProfile
    $raw=@(Get-ChildItem -LiteralPath $train -File -Filter '*.profraw')
    if($raw.Count -ne 2 -or ($raw | Where-Object Length -eq 0)){throw 'Incomplete SOI profiles'}
    & $merge merge -o "$Output/bias.profdata" $raw.FullName
    if($LASTEXITCODE){throw 'Profile merge failed'}
    Build-ProfilePass $result "/clang:-fprofile-use=$Output/bias.profdata"
    & $ChargeTest $result $Corpus --against $base *> "$Output/comparison.log"
    if($LASTEXITCODE){throw "Profile stamp comparison failed ($LASTEXITCODE)"}
    Write-Output "Verified provider directory $result"
} finally {
    $env:TEMP,$env:TMP,$env:LLVM_PROFILE_FILE=$oldTemp,$oldTmp,$oldProfile
}
