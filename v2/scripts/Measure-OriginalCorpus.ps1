# Compare only matching original inputs. Whole-process clocks include startup
# and each program's own output. A zero exit is not numerical agreement.
param([Parameter(Mandatory)][string]$Run,[Parameter(Mandatory)][string]$Reference,
      [Parameter(Mandatory)][string]$Rspice)
$ErrorActionPreference='Stop'
function Read-Index([string]$folder,[string]$file) {
    if(!(Test-Path -LiteralPath $folder -PathType Container)){throw $folder}
    $index=@{}
    foreach($row in Import-Csv -LiteralPath (Join-Path $folder $file)){
        $index.Add($row.deck,$row)
    }
    return $index
}
$native=Read-Index $Run runs.csv
$ng=Read-Index $Reference runs.csv
$peer=Read-Index $Rspice runs.csv
$comparison=Read-Index $Run comparison.csv
if(!$native.Count -or $native.Count -ne $peer.Count -or $native.Count -ne $ng.Count -or
    $native.Count -ne $comparison.Count){throw 'Unequal or empty inventories'}
$rows=foreach($deck in $native.Keys|Sort-Object){
    $n=$native[$deck]
    $o=$ng[$deck]
    $p=$peer[$deck]
    if(!$comparison.ContainsKey($deck) -or $n.sha256 -notmatch '^[0-9a-f]{64}$' -or
        $n.sha256 -ne $o.sha256 -or $n.sha256 -ne $p.sha256){throw "Inventory mismatch $deck"}
    $common=$n.exit -eq '0' -and $o.oracle -eq '0' -and $p.rspice -eq '0'
    $result=$comparison[$deck].result
    [pscustomobject]@{
        deck=$deck;sha256=$n.sha256;native=$n.exit;ngspice=$o.oracle;rspice=$p.rspice
        native_ms=$n.native_ms;ngspice_ms=$o.oracle_ms;rspice_ms=$p.rspice_ms
        common=$common;agree=$result.StartsWith('agree ');result=$result
    }
}
$rows|Export-Csv -LiteralPath "$Run/benchmark.csv"
foreach($name in 'native','ngspice','rspice') {
    $times=@($rows|Where-Object common|ForEach-Object {
        $ms=[double]::Parse($_.("${name}_ms"),[CultureInfo]::InvariantCulture)
        if(![double]::IsFinite($ms) -or $ms -le 0){throw 'Invalid process time'}
        $ms
    }|Sort-Object)
    $n=$times.Count
    [pscustomobject]@{tool=$name;zero=@($rows|Where-Object {$_.$name -eq '0'}).Count
        common=$n;median_ms=if($n){($times[($n-1) -shr 1]+$times[$n -shr 1])/2}
        total_ms=if($n){($times|Measure-Object -Sum).Sum}}
}
