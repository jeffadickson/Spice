# ARCH-QUAL-006. Source triage only. A dispatch branch cannot establish physical fidelity.
param([Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
$csv=Join-Path $Output 'mos-parameters.csv'
if(Test-Path -LiteralPath $csv){throw "Use a fresh inventory directory"}
$source=Join-Path $PSScriptRoot '../cpp/parser/spice_parser.cpp'
$text=Get-Content -LiteralPath $source -Raw
$start=$text.IndexOf('const bool is_bsim_foundry')
$stop=$text.IndexOf('kL123Params =')
if($start -lt 0 -or $stop -le $start){throw 'Review parser boundaries'}
$branches=[regex]::Matches($text.Substring($start,$stop-$start),'\bk == "([^"]+)"') |
    ForEach-Object {$_.Groups[1].Value}
if('igcmod' -notin $branches -or 'tox' -notin $branches){throw 'Review dispatch syntax'}
foreach($family in 'L123','Bsim'){
    $block=[regex]::Match($text,"k${family}Params\s*=\s*\{([^}]+)\}")
    if(!$block.Success){throw "Missing allowlist $family"}
    $keys=[regex]::Matches($block.Groups[1].Value,'"([^"]+)"') |
        ForEach-Object {$_.Groups[1].Value} | Sort-Object -Unique
    $rows=foreach($key in $keys){
        $status=if($family -eq 'Bsim' -and $key -in 'igcmod','igbmod'){'nonzero rejected'}
            elseif($key -in $branches){'explicit check found, trace equation'}
            else{'allowlist only in scan, investigate'}
        [pscustomobject]@{family=$family;parameter=$key;disposition=$status}
    }
    $rows | Export-Csv -LiteralPath $csv -Append
    $rows | Group-Object disposition | Select-Object @{n='Family';e={$family}},Name,Count
}
