# ARCH-QUAL-061. Match by hash and deck, never by row order or exit count.
param([Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
$path=Join-Path $Output ("pairing-"+[guid]::NewGuid())
if(Test-Path -LiteralPath $path){throw 'exists'}
$null=New-Item -ItemType Directory -Path $path
if(!(Test-Path -LiteralPath $path -PathType Container)){throw $path}
$measure=Join-Path $PSScriptRoot '../scripts/Measure-OriginalCorpus.ps1'
$rows=foreach($i in 1..5){
    [pscustomobject]@{deck="$i.cir";sha256=('a'*64);exit='0';oracle='0';rspice='0'
        native_ms=$i;oracle_ms=2*$i;rspice_ms=3*$i;result='mismatch 1/1'}
}
$rows[0].result='agree 0/1'
$rows[4].rspice='timeout'
$rows|Export-Csv -LiteralPath "$path/runs.csv"
$rows[4..0]|Export-Csv -LiteralPath "$path/comparison.csv"
$summary=@(& $measure $path $path $path)
if($summary.Count -ne 3 -or $summary[0].common -ne 4 -or $summary[0].median_ms -ne 2.5 -or
   $summary[1].total_ms -ne 20 -or $summary[2].median_ms -ne 7.5){throw 'bad timing population'}
$report=Import-Csv -LiteralPath "$path/benchmark.csv"
if(@($report|Where-Object agree -eq 'True').Count -ne 1){throw 'false agreement'}
$bad=Join-Path $path 'changed'
if(Test-Path -LiteralPath $bad){throw 'exists'}
$null=New-Item -ItemType Directory -Path $bad
if(!(Test-Path -LiteralPath $bad -PathType Container)){throw $bad}
$rows[2].sha256='b'*64
$rows|Export-Csv -LiteralPath "$bad/runs.csv"
try{& $measure $path $path $bad;throw 'accepted wrong source'}
catch{if($_.Exception.Message -notlike 'Inventory mismatch*'){throw}}
'Verified independent agreement and timing populations, timeout exclusion and source mismatch'
