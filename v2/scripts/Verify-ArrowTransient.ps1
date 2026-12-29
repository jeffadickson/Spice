# ARCH-QUAL-059. Compare a completed pair of V2 exports to ngspice.
# Requires PowerShell 7.4+ for byte-preserving native stdout redirection.
#requires -Version 7.4
param([Parameter(Mandatory)][string]$Bridge,
      [Parameter(Mandatory)][string]$WaveDiff,
      [Parameter(Mandatory)][string]$Arrow,
      [Parameter(Mandatory)][string]$Csv,
      [Parameter(Mandatory)][string]$Raw,
      [Parameter(Mandatory)][string]$Signal,
      [Parameter(Mandatory)][string]$Output)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
foreach ($path in $Bridge,$WaveDiff,$Arrow,$Csv,$Raw) {
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) { throw $path }
}
if (!(Test-Path -LiteralPath $Output -PathType Container)) { throw $Output }
$dir = Join-Path $Output ("verify-" + [guid]::NewGuid())
if (Test-Path -LiteralPath $dir) { throw $dir }
$null = New-Item -ItemType Directory -Path $dir
if (!(Test-Path -LiteralPath $dir -PathType Container)) { throw $dir }
Write-Host "WaveDiff evidence in $dir"
$limits = @('--reference-grid','--rel','1e-4','--volts','1e-6','--amps','1e-9','--threads','2')
& $Bridge csv $Arrow "$dir/read.csv"
if ($LASTEXITCODE) { throw 'IPC readback failed' }

# Check all channels first. A requested single-signal plot alone cannot
# establish agreement for every current and voltage in a circuit.
foreach ($mode in 'arrow','csv') {
    $candidate = if ($mode -eq 'arrow') { "$dir/read.csv" } else { $Csv }
    & $WaveDiff --spice $candidate $Raw @limits --json > "$dir/$mode.json"
    if ($LASTEXITCODE) { throw "WaveDiff failure for $mode. See $dir" }
    $report = Get-Content -LiteralPath "$dir/$mode.json" -Raw | ConvertFrom-Json
    $header = [IO.File]::ReadLines((Resolve-Path -LiteralPath $candidate).Path) | Select-Object -First 1
    $names = @($header.Split(',') | Select-Object -Skip 1)
    if ($report.grid -ne 'reference' -or $report.aligned -or $report.mismatches -ne 0 -or
        $report.points -lt 2 -or !$names.Count -or $report.values -ne $report.points * $names.Count -or
        (Compare-Object $names $report.signals.name)) { throw "Incomplete or mismatching $mode report" }
    "$mode matched $($report.values) values"
}
& $WaveDiff --spice "$dir/read.csv" $Raw @limits --plot-binary $Signal > "$dir/plot.wfap"
if ($LASTEXITCODE) { throw 'WaveDiff plot failed' }
& $Bridge comparison "$dir/plot.wfap" "$dir/comparison.arrow"
if ($LASTEXITCODE) { throw 'WaveformIO comparison failed' }
