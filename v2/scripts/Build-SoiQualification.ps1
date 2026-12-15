# Build optional qualification-only OSDI modules from a reviewed ngspice tree.
# Run from an x64 MSVC developer shell. No binary or third-party source is vendored.
param([Parameter(Mandatory)][string]$Source,[Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
foreach($dir in $Source,$Output,"$Source/visualc/src/include","$Source/src/include","$PSScriptRoot/../cpp/osdi"){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
if((git -C $Source rev-parse HEAD) -ne 'e8285746c73a8229cf922487c8ccfcf6bea61bce'){throw 'Unexpected ngspice revision'}
$Source=(Resolve-Path -LiteralPath $Source).Path
$Output=(Resolve-Path -LiteralPath $Output).Path
# A pin is meaningful only for unchanged kernel and header inputs.
$inputs=@("src/include","visualc/src/include","src/spicelib/devices/bsim3soi_fd","src/spicelib/devices/bsim3soi_dd","src/spicelib/devices/bsim3soi_pd")
$changes=git -C $Source status --porcelain -- @inputs
if($LASTEXITCODE -or $changes){throw "Use an unmodified kernel and headers"}
$oldTemp=$env:TEMP
$oldTmp=$env:TMP
$env:TEMP=$env:TMP=$Output
Push-Location -LiteralPath $Output
try {
    foreach($family in 'fd','dd','pd'){
        $dir="$Source/src/spicelib/devices/bsim3soi_$family"
        if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
        $id="b3soi$family"
        $flags=@('/nologo','/std:c11','/O2','/MD','/D_CRT_SECURE_NO_WARNINGS','/DHAVE_CONFIG_H',"/I$Source/visualc/src/include","/I$Source/src/include","/I$dir","/I$PSScriptRoot/../cpp/osdi")
        $objects=foreach($suffix in '','mpar','ld','set','temp','check','acld'){
            $file="$dir/$id$suffix.c"
            $obj="$id$suffix.obj"
            if(!(Test-Path -LiteralPath $obj) -or (Get-Item $file).LastWriteTimeUtc -gt (Get-Item $obj).LastWriteTimeUtc){
                & cl.exe @flags /c $file | Out-Host
                if($LASTEXITCODE){throw $file}
            }
            $obj
        }
        & cl.exe @flags "/D$($family.ToUpperInvariant())_KERNEL" /LD "$PSScriptRoot/SoiQualification.c" @objects /link "/OUT:$id.osdi"
        if($LASTEXITCODE){throw $id}
    }
}finally{
    Pop-Location
    $env:TEMP=$oldTemp
    $env:TMP=$oldTmp
}
