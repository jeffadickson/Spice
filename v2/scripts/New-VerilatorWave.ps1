# Generate the cross-tool fixture outside the source tree. Pass a fresh
# output directory on a drive mounted by the selected WSL distribution.
param([Parameter(Mandatory)][string]$Output,[string]$Distribution='Ubuntu-24.04')
$ErrorActionPreference='Stop'
$source=Join-Path $PSScriptRoot '../examples/cosim'
if(!(Test-Path -LiteralPath $source -PathType Container)){throw $source}
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
if(Get-ChildItem -LiteralPath $Output -Force){throw 'Use an empty output directory'}
$Output=(Resolve-Path -LiteralPath $Output).Path
Copy-Item -LiteralPath "$source/VerilatorWave.sv" -Destination $Output
# Keep paths out of shell text. Use WSL only for the installed HDL tools.
$commands=@'
set -eu
test -d "$PWD"
export TMPDIR="$PWD"
verilator --version
verilator --binary -j 2 --timing --trace-fst --top-module VerilatorWave VerilatorWave.sv
./obj_dir/VVerilatorWave
test -s wave.fst
fst2vcd wave.fst > independent.vcd
test -s independent.vcd
'@
& wsl.exe -d $Distribution --cd $Output -- bash -c ($commands.Replace("`r","")) *> "$Output/verilator.log"
if($LASTEXITCODE){throw "Verilator fixture failed. See $Output/verilator.log"}
Get-FileHash -LiteralPath "$Output/wave.fst"
