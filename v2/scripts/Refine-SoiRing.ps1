# ARCH-QUAL-041. Stage trusted ring51 fixtures away from their originals.
# Change only TMAX. Never include these diagnostic runs in corpus counts.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Corpus,
    [Parameter(Mandatory)][string]$Ngspice,
    [Parameter(Mandatory)][string]$Output,
    [ValidateSet('dd','fd')][string]$Family='dd',
    [ValidateRange(0.1,200)][double]$MaxPs=5
)
$ErrorActionPreference='Stop'
$src=Join-Path $Corpus "bsim3soi$Family"
foreach($dir in $src,(Split-Path $Output)){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
$exe=(Resolve-Path -LiteralPath $Ngspice).Path
$original=Join-Path $src 'ring51.cir'
$text=[IO.File]::ReadAllText((Resolve-Path -LiteralPath $original).Path)
$card=[regex]'(?m)^\.tran 0\.2n 50n(?=\r?$)'
if($card.Matches($text).Count -ne 1){throw 'Expected one stock transient card'}
$limit=$MaxPs.ToString('R',[cultureinfo]::InvariantCulture)
if(Test-Path -LiteralPath $Output){throw 'Use a fresh output directory'}
$dest=(New-Item -ItemType Directory -Path $Output).FullName
if(!(Test-Path -LiteralPath $dest -PathType Container)){throw $dest}
foreach($file in 'lib.h',"nmos$Family.mod","pmos$Family.mod"){
    Copy-Item -LiteralPath (Join-Path $src $file) -Destination $dest
}
[IO.File]::WriteAllText("$dest/step.cir",$card.Replace($text,".tran 0.2n 50n 0 ${limit}p"))
Get-FileHash -LiteralPath @($exe,$original,"$dest/step.cir","$dest/lib.h","$dest/nmos$Family.mod","$dest/pmos$Family.mod") |
    Export-Csv -LiteralPath "$dest/inputs.csv"
$info=[Diagnostics.ProcessStartInfo]::new($exe)
$info.WorkingDirectory=$dest
$info.UseShellExecute=$false
$info.CreateNoWindow=$true
$info.Environment['SPICE_ASCIIRAWFILE']='1'
$info.Arguments='-n -b -r step.raw -o step.log step.cir'
$process=[Diagnostics.Process]::Start($info)
try{
    if(!$process.WaitForExit(900000)){
        $process.Kill($true)
        $process.WaitForExit()
        throw "Timed out in $dest"
    }
    if($process.ExitCode -ne 0 -or !(Test-Path -LiteralPath "$dest/step.raw" -PathType Leaf)){
        throw "Reference unavailable. Inspect $dest/step.log"
    }
    # Measure-SoiRing validates the full axis before reporting metrics.
    Get-FileHash -LiteralPath "$dest/step.raw"
}finally{$process.Dispose()}
