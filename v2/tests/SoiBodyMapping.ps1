# ARCH-QUAL-037. A hierarchical body label must preserve both the
# instance path and the MOS leaf. Missing data cannot count as zero.
param([Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
$dir=Join-Path $Output ("mapping-"+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $dir|Out-Null
if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
$deck=Join-Path $dir 'body.cir'
Set-Content -LiteralPath $deck -Value "Body naming fixture`n.end"
[pscustomobject]@{deck='body.cir';sha256=(Get-FileHash $deck).Hash;exit=0;oracle=0} |
    Export-Csv -LiteralPath "$dir/runs.csv"
@'
Title: body mapping
Date: fixture
Command: fixture
Plotname: Transient Analysis
Flags: real
No. Variables: 3
No. Points: 2
Variables:
0 time time
1 v(out) voltage
2 v(m.x1.x2.mn#Body) voltage
Values:
0 0
0
0
1 1
1
0.5
'@ | Set-Content -LiteralPath "$dir/body.cir.raw"
foreach($case in @(
    @{path='x1.x2.mn';value='0.5';status='agree 0/4 missing='}
    @{path='x1.x2.mn';value='0.4';status='mismatch 1/4 missing='}
    @{path='x1.x3.mn';value='0.5';status='unmapped 0/2 missing=v(m.x1.x2.mn#Body)'}
    @{path='x1.x2.mp';value='0.5';status='unmapped 0/2 missing=v(m.x1.x2.mn#Body)'}
)){
    "time_s,v(out),v($($case.path):Body)`n0,0,0`n1,1,$($case.value)" |
        Set-Content -LiteralPath "$dir/body.cir.csv"
    $row=& "$PSScriptRoot/../scripts/Compare-OriginalCorpus.ps1" -Run $dir -Reference $dir -Corpus $dir
    if($row.result -ne $case.status){throw "Unexpected comparison $($row.result)"}
}
'Four hierarchical body mapping checks passed'
# ARCH-QUAL-056. Frequencies beyond Int32 must still compare in hertz.
@"
Title: AC axis
Date: fixture
Command: fixture
Plotname: AC Analysis
Flags: complex
No. Variables: 2
No. Points: 1
Variables:
0 frequency frequency
1 v(out) voltage
Values:
0 3000000000,0
0.25,-0.5
"@ | Set-Content -LiteralPath "$dir/body.cir.raw"
foreach($hz in 3.0e9,3.1e9){
    "freq_hz,v(out)_re,v(out)_im`n$hz,0.25,-0.5"|Set-Content -LiteralPath "$dir/body.cir.csv"
    $row=& "$PSScriptRoot/../scripts/Compare-OriginalCorpus.ps1" -Run $dir -Reference $dir
    $expected=if($hz -eq 3.0e9){'agree 0/2 missing='}else{'unavailable grid axis'}
    if($row.result -ne $expected){throw "Incorrect high frequency comparison $($row.result)"}
}
