#requires -Version 7.0
<# Reproducible standalone physical/ABI probe; not a product or full-deck test. #>
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Build,[Parameter(Mandatory)][string]$Deck,[Parameter(Mandatory)][string]$Oracle)
$ErrorActionPreference='Stop'
foreach($path in @($Build,(Join-Path $Build 'code'),(Split-Path -Parent $Deck),(Split-Path -Parent $Oracle))){if(!(Test-Path -LiteralPath $path -PathType Container)){throw "Missing directory $path"}}
foreach($path in @($Deck,$Oracle)){if(!(Test-Path -LiteralPath $path -PathType Leaf)){throw "Missing input $path"}}
if(Test-Path -LiteralPath (Join-Path $Build 'proof.log')){throw 'Select a fresh build for unique proof diagnostics'}
$repo=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
. (Join-Path $repo 'scripts/HostTools.ps1');Import-SpiceMsvc
$oldTemp=$env:TEMP;$oldTmp=$env:TMP;$oldProfile=$env:LLVM_PROFILE_FILE
try {
 $env:TEMP=Join-Path $Build 'tmp';$env:TMP=$env:TEMP;$env:LLVM_PROFILE_FILE=Join-Path $Build 'proof-%p-%m.profraw'
 $manifest=Get-Content -Raw -LiteralPath (Join-Path $Build 'build-manifest.json')|ConvertFrom-Json
 $compiler=$manifest.compiler;$flags=@('/nologo','/O2','/D_CRT_SECURE_NO_WARNINGS')
 if($manifest.coverage){$flags+=@('/clang:-fprofile-instr-generate','/clang:-fcoverage-mapping')}
 Push-Location -LiteralPath (Join-Path $Build 'code')
 try {
  & $compiler @flags "/I$PSScriptRoot" (Join-Path $PSScriptRoot 'proof.c') spice_bsim1_ngspice47.lib /Fe:proof.exe *> (Join-Path $Build 'proof-compile.log');if($LASTEXITCODE){throw 'Probe compilation failed'}
  & ./proof.exe $Deck (Join-Path $Build 'proof.log') (Join-Path $Build 'currents.csv') *> (Join-Path $Build 'proof-result.log');if($LASTEXITCODE){throw 'Physical contract probe failed'}
 }finally{Pop-Location}
 # Authored six-coordinate bias diagnostic uses the original model unmodified.
 # This deliberately does not count as the unchanged 501-coordinate original.
 $raw=(Join-Path $Build 'oracle.raw').Replace('\','/')
 $text=Get-Content -Raw -LiteralPath $Deck
 $text=$text.Replace('.DC VGS 0 5 0.01','.DC VGS 0 5 1')
 $text=[regex]::Replace($text,'(?im)^\.END\s*$',".control`nset filetype=ascii`nrun`nwrite $raw all`nquit`n.endc`n.END")
 $oracleDeck=Join-Path $Build 'oracle-bias.cir';Set-Content -LiteralPath $oracleDeck -Value $text
 & $Oracle -b $oracleDeck *> (Join-Path $Build 'oracle-bias.log');if($LASTEXITCODE){throw 'Oracle failed'}
 $lines=Get-Content -LiteralPath $raw;$start=[Array]::IndexOf($lines,'Values:')+1
 $numbers=@($lines[$start..($lines.Length-1)]|Where-Object {$_.Trim()}|ForEach-Object { [double](($_.Trim() -split '\s+')[-1]) })
 $values=Import-Csv -LiteralPath (Join-Path $Build 'currents.csv');$maximum=0.0;$checks=0
 foreach($v in $values){$body=-[int]$v.body;$gate=[int]$v.gate;$expected=$numbers[$gate*25+13+$body];$actual=[double]$v.current;$error=[Math]::Abs($expected-$actual);$maximum=[Math]::Max($maximum,$error);$checks++;if($error -gt 1e-9){throw "Authored bias difference $error at gate=$gate body=$body"}}
 [ordered]@{scope='authored 6 gate x 5 body biases, original model retained; not original deck qualification';checks=$checks;absolute_bound_amperes=1e-9;maximum_absolute_error_amperes=$maximum;oracle_sha256=(Get-FileHash -LiteralPath $Oracle).Hash;provider_sha256=(Get-FileHash -LiteralPath (Join-Path $Build 'code/spice_bsim1_ngspice47.dll')).Hash;proof_sha256=(Get-FileHash -LiteralPath (Join-Path $Build 'code/proof.exe')).Hash;seed=20261202}|ConvertTo-Json|Set-Content -LiteralPath (Join-Path $Build 'comparison.json')
 Get-Content -LiteralPath (Join-Path $Build 'proof-result.log'),(Join-Path $Build 'comparison.json')
}finally{$env:TEMP=$oldTemp;$env:TMP=$oldTmp;$env:LLVM_PROFILE_FILE=$oldProfile}
