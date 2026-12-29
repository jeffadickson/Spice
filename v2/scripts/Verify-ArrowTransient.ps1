# ARCH-QUAL-060. Verify native Arrow directly, optionally timing a separate CSV baseline.
# Requires PowerShell 7.4+ for byte-preserving native stdout redirection.
#requires -Version 7.4
param([Parameter(Mandatory)][string]$Bridge,
      [Parameter(Mandatory)][string]$WaveDiff,
      [Parameter(Mandatory)][string]$Arrow,
      [string]$Csv,
      [Parameter(Mandatory)][string]$Raw,
      [Parameter(Mandatory)][string]$Signal,
      [Parameter(Mandatory)][string]$Output)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
$inputs = [ordered]@{arrow=$Arrow}
if ($Csv) { $inputs.csv = $Csv }
foreach ($path in @($Bridge,$WaveDiff,$Raw) + @($inputs.Values)) {
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) { throw $path }
}
if (!(Test-Path -LiteralPath $Output -PathType Container)) { throw $Output }
$dir = Join-Path $Output ("verify-" + [guid]::NewGuid())
if (Test-Path -LiteralPath $dir) { throw $dir }
$null = New-Item -ItemType Directory -Path $dir
if (!(Test-Path -LiteralPath $dir -PathType Container)) { throw $dir }
Write-Host "WaveDiff evidence in $dir"
$limits = @('--reference-grid','--rel','1e-4','--volts','1e-6','--amps','1e-9','--threads','2')
# Discovery pairs each candidate column with its RAW unit and name.
$channels = & $WaveDiff --spice $Arrow $Raw --channels
if ($LASTEXITCODE) { throw 'Arrow signal discovery failed' }
$names = @(($channels | ConvertFrom-Json).signals.name)
if (!$names.Count) { throw 'Empty signal map' }

# Check all channels first. A requested single-signal plot alone cannot
# establish agreement for every current and voltage in a circuit.
foreach ($mode in $inputs.Keys) {
    $candidate = $inputs[$mode]
    $timer = [Diagnostics.Stopwatch]::StartNew()
    & $WaveDiff --spice $candidate $Raw @limits --json > "$dir/$mode.json"
    if ($LASTEXITCODE) { throw "WaveDiff failure for $mode. See $dir" }
    $report = Get-Content -LiteralPath "$dir/$mode.json" -Raw | ConvertFrom-Json
    $timer.Stop()
    "$mode comparison took $($timer.Elapsed.TotalSeconds) s"
    if ($report.grid -ne 'reference' -or $report.aligned -or $report.mismatches -ne 0 -or
        $report.points -lt 2 -or !$names.Count -or $report.values -ne $report.points * $names.Count -or
        (Compare-Object $names $report.signals.name)) { throw "Incomplete or mismatching $mode report" }
    "$mode matched $($report.values) values"
}
& $WaveDiff --spice $Arrow $Raw @limits --plot-binary $Signal > "$dir/plot.wfap"
if ($LASTEXITCODE) { throw 'WaveDiff plot failed' }
& $Bridge comparison "$dir/plot.wfap" "$dir/comparison.arrow"
if ($LASTEXITCODE) { throw 'WaveformIO comparison failed' }
