param([Parameter(Mandatory)][string]$Root,[string]$Build='build-final-msvc',[Parameter(Mandatory)][string]$Output,[Parameter(Mandatory)][string]$HostCheckout)
$ErrorActionPreference='Stop'
$source=$PSScriptRoot;$dll=Join-Path $Root "$Build/code/spice_gp_ngspice47.dll"
foreach($p in @($Root,$source,(Split-Path -Parent $Output))){if(!(Test-Path -LiteralPath $p -PathType Container)){throw "Missing $p"}}
if(!(Test-Path -LiteralPath $dll -PathType Leaf)){throw 'Missing module'};if(Test-Path -LiteralPath $Output){throw 'Fresh output required'};New-Item -ItemType Directory -Path $Output|Out-Null
if(!(Test-Path -LiteralPath $HostCheckout -PathType Container)){throw 'Missing host checkout'}; . (Join-Path $HostCheckout 'scripts/HostTools.ps1');Import-SpiceMsvc
$env:TEMP=$env:TMP=Join-Path $Root "$Build/tmp"
Push-Location -LiteralPath $Output
try{cl /nologo /O2 /D_CRT_SECURE_NO_WARNINGS "/I$source" (Join-Path $source 'contracts.c') /Fe:gp-contracts.exe *> (Join-Path $Output 'compile.log');if($LASTEXITCODE){throw 'Contracts compile failed'}}finally{Pop-Location}
$si=[Diagnostics.ProcessStartInfo]::new((Join-Path $Output 'gp-contracts.exe'));$si.WorkingDirectory=$Output;$si.UseShellExecute=$false;$si.CreateNoWindow=$true;$si.RedirectStandardOutput=$true;$si.RedirectStandardError=$true;$si.ArgumentList.Add($dll)
$child=[Diagnostics.Process]::Start($si);$stdout=$child.StandardOutput.ReadToEndAsync();$stderr=$child.StandardError.ReadToEndAsync();$timedOut=!$child.WaitForExit(30000);if($timedOut){$child.Kill($true);$child.WaitForExit()}
$stdout.GetAwaiter().GetResult()|Set-Content -LiteralPath (Join-Path $Output 'stdout.json');$stderr.GetAwaiter().GetResult()|Set-Content -LiteralPath (Join-Path $Output 'stderr.log')
@{pid=$child.Id;exit=$child.ExitCode;timeout=$timedOut;dll=$dll;dll_sha256=(Get-FileHash -LiteralPath $dll).Hash;provider_sha256=(Get-FileHash -LiteralPath (Join-Path $source 'provider.c')).Hash;test_sha256=(Get-FileHash -LiteralPath (Join-Path $source 'contracts.c')).Hash}|ConvertTo-Json|Set-Content -LiteralPath (Join-Path $Output 'run.json')
Get-Content -LiteralPath (Join-Path $Output 'stdout.json');Get-Content -LiteralPath (Join-Path $Output 'stderr.log') -Tail 12
# Publish all child evidence before propagating failure to callers/CI. A timeout
# is a failed proof run, never a successful partial result.
if($timedOut){throw 'GP contract proof exceeded the 30-second child deadline; retained run.json and logs'}
if($child.ExitCode -ne 0){throw ("GP contract proof child failed with exit {0}; retained run.json and logs" -f $child.ExitCode)}
