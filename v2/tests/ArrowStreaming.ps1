# ARCH-QUAL-059. Use an existing artifact parent, never the source checkout.
param([Parameter(Mandatory)][string]$Engine,
      [Parameter(Mandatory)][string]$Provider,
      [Parameter(Mandatory)][string]$Bridge,
      [string]$LegacyProvider,
      [switch]$ExpectPipeline,
      [ValidateSet("leased","append")][string]$ExpectedDelivery,
      [Parameter(Mandatory)][string]$Output)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
foreach ($file in $Engine,$Provider,$Bridge) {
    if (!(Test-Path -LiteralPath $file -PathType Leaf)) { throw $file }
}
if (!(Test-Path -LiteralPath $Output -PathType Container)) { throw $Output }
$dir = Join-Path $Output ("stream-" + [guid]::NewGuid())
if (Test-Path -LiteralPath $dir) { throw $dir }
$null = New-Item -ItemType Directory -Path $dir
if (!(Test-Path -LiteralPath $dir -PathType Container)) { throw $dir }
$codec = $env:SPICE_WAVEFORMIO_CODEC
$originalDepth = $env:SPICE_WAVEFORMIO_BUFFERS
$old = $env:SPICE_WAVEFORMIO
$deck = "$dir/rc.cir"
$record = "$dir/rc.arrow"
function Assert-Rejected([string[]]$Options) {
    & $Engine run $deck @Options *> "$dir/rejection.log"
    if (!$LASTEXITCODE -or (Test-Path -LiteralPath "$dir/bad.arrow")) { throw "accepted $Options" }
}
try {
    $env:SPICE_WAVEFORMIO_BUFFERS = $null
    $env:SPICE_WAVEFORMIO = (Resolve-Path -LiteralPath $Provider).Path
    # Changing voltages and branch current, a full batch and a partial tail.
    @"
Driven RC
V1 in 0 SIN(0 1 1k)
R1 in out 1k
C1 out 0 1u
.tran 100n 4m
.end
"@ | Set-Content -LiteralPath $deck -Encoding ascii
    & $Engine run $deck --arrow $record --json "$dir/run.json"
    if ($LASTEXITCODE) { throw 'stream failed' }
    $result = (Get-Content -LiteralPath "$dir/run.json" -Raw | ConvertFrom-Json).analyses[0]
    if ($ExpectedDelivery -and $result.arrow_delivery -ne $ExpectedDelivery) { throw "delivery mismatch" }
    & $Bridge csv $record "$dir/read.csv"
    if ($LASTEXITCODE) { throw 'readback failed' }
    $count = [Linq.Enumerable]::Count([IO.File]::ReadLines("$dir/read.csv")) - 1
    if ($count -le 32768 -or $count -ne $result.samples -or $count -ne 1 + $result.accepted_steps) {
        throw 'sample count'
    }
    & $Engine run $deck --csv "$dir/direct.csv" --json "$dir/csv.json"
    if ($LASTEXITCODE) { throw 'CSV failed' }
    & $Engine compare "$dir/direct.csv" "$dir/read.csv" --rtol 1e-13 --atol 1e-20
    if ($LASTEXITCODE) { throw 'stream differs from CSV' }
    $hash = (Get-FileHash -LiteralPath $record).Hash
    # ARCH-QUAL-074. A preceding sweep must neither feed the RC history
    # nor add any samples to the recording. Only explicit Arrow opts in.
    $source=Get-Content -LiteralPath $deck -Raw
    $mixed=$source.Replace('.tran',".dc V1 0 2 1`n.tran")
    try {
        $mixed|Set-Content -LiteralPath $deck -Encoding ascii
        & $Engine run $deck --arrow "$dir/mixed.arrow" --profile-transient --json "$dir/mixed.json"
        if ($LASTEXITCODE) { throw 'mixed stream rejected' }
        $plots=(Get-Content -LiteralPath "$dir/mixed.json" -Raw|ConvertFrom-Json).analyses
        if ($plots.Count -ne 2 -or $plots[0].kind -ne 'dc' -or $plots[0].points -ne 3 -or
            $plots[1].kind -ne 'tran' -or $plots[1].samples -ne $count -or !$plots[1].profile.attempts -or
            (Get-FileHash -LiteralPath "$dir/mixed.arrow").Hash -ne $hash) { throw 'mixed stream changed' }
        & $Engine run $deck --json "$dir/implicit.json"
        if ($LASTEXITCODE -or (Test-Path -LiteralPath "$dir/implicit.arrow")) { throw 'implicit mixed export' }
        Assert-Rejected @('--waveform',"$dir/bad")
        Assert-Rejected @('--arrow',"$dir/bad.arrow",'--max-transient-steps','5')
        foreach ($prefix in '.op','.tran 1u 2u','.dc missing 0 2 1',".dc V1 0 1 1`n.dc V1 0 2 1") {
            $source.Replace('.tran',"$prefix`n.tran")|Set-Content -LiteralPath $deck -Encoding ascii
            Assert-Rejected @('--arrow',"$dir/bad.arrow")
        }
    } finally {
        $source|Set-Content -LiteralPath $deck -Encoding ascii
    }
    # All implicit and explicit paths must serialize the same accepted states.
    & $Engine run $deck --json "$dir/auto.json"
    if ($LASTEXITCODE -or (Get-FileHash -LiteralPath "$dir/auto.arrow").Hash -ne $hash) { throw 'default export' }
    & $Engine run $deck --waveform "$dir/choice" --json "$dir/other.json"
    if ($LASTEXITCODE -or (Get-FileHash -LiteralPath "$dir/choice.arrow").Hash -ne $hash) { throw 'format selection' }
    & $Engine run $deck --no-waveform --profile-transient --json "$dir/summary.json"
    if ($LASTEXITCODE) { throw "profile failed" }
    $silent=(Get-Content -LiteralPath "$dir/summary.json" -Raw|ConvertFrom-Json).analyses[0]
    if (!$silent.recording_disabled -or $silent.samples -ne $count -or $silent.arrow_delivery -or
        $silent.profile.attempts -ne ($result.accepted_steps + $result.rejected_steps) -or
        $silent.profile.sampled -ne [math]::Ceiling($silent.profile.attempts / 997) -or
        $silent.profile.step_ns -lt $silent.profile.record_ns -or $result.profile) { throw "profile mismatch" }
    if ($LASTEXITCODE -or (Test-Path -LiteralPath "$dir/summary.arrow") -or
        (Test-Path -LiteralPath "$dir/csv.arrow")) { throw 'ignored explicit output selection' }
    Assert-Rejected @('--waveform',"$dir/bad",'--csv',"$dir/conflict.csv")
    Assert-Rejected @('--arrow',"$dir/bad.arrow",'--no-waveform')
    Assert-Rejected @('--json',"$dir/auto.json")
    if ((Get-FileHash -LiteralPath "$dir/auto.arrow").Hash -ne $hash) { throw 'default overwritten' }
    # Multiple Newton iterations with changing bias. A profiled discard must
    # execute the same solves as recording, including the nonlinear tail.
    $diode="$dir/driven.cir"
    @"
Driven diode
V1 in 0 SIN(0 0.8 1k)
R1 in out 1k
D1 out 0 Dmod
C1 out 0 1n
.model Dmod D LEVEL=1 RS=0
.tran 1u 2m
.end
"@ | Set-Content -LiteralPath $diode -Encoding ascii
    & $Engine run $diode --dialect ngspice --profile-transient --json "$dir/on.json"
    if ($LASTEXITCODE) { throw "driven diode recording" }
    & $Engine run $diode --dialect ngspice --profile-transient --no-waveform --json "$dir/off.json"
    if ($LASTEXITCODE) { throw "driven diode discard" }
    $on=(Get-Content -LiteralPath "$dir/on.json" -Raw|ConvertFrom-Json).analyses[0]
    $off=(Get-Content -LiteralPath "$dir/off.json" -Raw|ConvertFrom-Json).analyses[0]
    if (!$on.arrow_delivery -or !$off.recording_disabled -or $on.samples -ne $off.samples -or
        $on.profile.iterations -le $on.accepted_steps -or $on.profile.iterations -ne $off.profile.iterations -or
        $on.profile.attempts -ne $off.profile.attempts -or $on.profile.newton_ns -gt $on.profile.step_ns) {
        throw "recording changed nonlinear solve"
    }

    $dc="$dir/op.cir"
    "Operating point`nV1 in 0 1`nR1 in 0 1k`n.op`n.end"|Set-Content -LiteralPath $dc -Encoding ascii
    & $Engine run $dc --profile-transient *> "$dir/profile-rejected.log"
    if (!$LASTEXITCODE) { throw "accepted profiling without a transient" }
    & $Engine run $dc --waveform "$dir/op" --json "$dir/op.json"
    if ($LASTEXITCODE -or !(Test-Path -LiteralPath "$dir/op.csv") -or
        (Test-Path -LiteralPath "$dir/op.arrow")) { throw 'non-transient selection' }
    Assert-Rejected @('--arrow',$record)
    if ((Get-FileHash -LiteralPath $record).Hash -ne $hash) { throw 'overwritten' }
    Assert-Rejected @('--arrow',"$dir/bad.arrow",'--csv',"$dir/other.csv")
    Assert-Rejected @('--arrow',"$dir/bad.arrow",'--json',"$dir/bad.arrow")
    Assert-Rejected @('--arrow',"$dir/bad.arrow",'--max-transient-steps','34000')
    if (Get-ChildItem -LiteralPath $dir -Filter '*.partial') { throw 'staging leak' }
    & $Bridge csv $deck "$dir/invalid.csv" *> "$dir/invalid.log"
    if (!$LASTEXITCODE) { throw 'accepted non-IPC data' }
    # An exact batch must finish without holding another empty lease.
    if ($ExpectedDelivery -eq 'leased') {
        $exact = "$dir/exact.cir"
        "Exact batch`nV1 in 0 1`nR1 in 0 1k`n.tran 1 32767`n.end"|Set-Content -LiteralPath $exact -Encoding ascii
        & $Engine run $exact --json "$dir/exact.json"
        if ($LASTEXITCODE) { throw 'exact batch failed' }
        $one = (Get-Content -LiteralPath "$dir/exact.json" -Raw|ConvertFrom-Json).analyses[0]
        if ($one.samples -ne 32768 -or $one.arrow_delivery -ne 'leased') { throw 'wrong exact batch' }
        & $Bridge csv "$dir/exact.arrow" "$dir/exact.csv"
        if ($LASTEXITCODE -or [Linq.Enumerable]::Count([IO.File]::ReadLines("$dir/exact.csv")) -ne 32769) {
            throw 'exact batch readback'
        }
    }
    # ARCH-QUAL-064. Validate negotiated delivery and fail closed if
    # the selected provider cannot honor the requested pool size.
    $initial = (Get-Content -LiteralPath "$dir/run.json" -Raw | ConvertFrom-Json).arrow_profile
    if ($ExpectPipeline -or $initial.depth) {
        if ($initial.depth -ne 2 -or $initial.rows -ne $count -or $initial.batches -ne 2) {
            throw 'missing default pool counters'
        }
        foreach ($depth in 2,4,8,16) {
            $env:SPICE_WAVEFORMIO_BUFFERS = [string]$depth
            & $Engine run $deck --json "$dir/pool-$depth.json"
            if ($LASTEXITCODE) { throw "pool $depth" }
            $stats = (Get-Content -LiteralPath "$dir/pool-$depth.json" -Raw|ConvertFrom-Json).arrow_profile
            if ($stats.depth -ne $depth -or $stats.high_water -lt 1 -or $stats.high_water -gt $depth -or
                $stats.batches -ne 2 -or $stats.rows -ne $count -or $stats.file_ns -gt $stats.ipc_ns -or
                (Get-FileHash -LiteralPath "$dir/pool-$depth.arrow").Hash -ne $hash) { throw 'pool changed output' }
        }
        foreach ($badDepth in '0','1','3','17','4x','-4',' 8') {
            $env:SPICE_WAVEFORMIO_BUFFERS = $badDepth
            Assert-Rejected @('--arrow',"$dir/bad.arrow")
        }
    } else {
        $env:SPICE_WAVEFORMIO_BUFFERS = '4'
        Assert-Rejected @('--arrow',"$dir/bad.arrow")
    }
    $env:SPICE_WAVEFORMIO_BUFFERS = $null
    # ARCH-QUAL-062. Never downgrade an unavailable codec to plain.
    $env:SPICE_WAVEFORMIO_CODEC = 'unsupported'
    Assert-Rejected @('--arrow',"$dir/bad.arrow")
    if (!(Select-String -LiteralPath "$dir/rejection.log" -Pattern 'SPICE_WAVEFORMIO_CODEC must be' -Quiet)) {
        throw 'missing invalid codec diagnostic'
    }
    if ($LegacyProvider) {
        $env:SPICE_WAVEFORMIO = (Resolve-Path -LiteralPath $LegacyProvider).Path
        $env:SPICE_WAVEFORMIO_CODEC = 'zstd'
        Assert-Rejected @('--arrow',"$dir/bad.arrow")
        if (!(Select-String -LiteralPath "$dir/rejection.log" -Pattern 'requested WaveformIO codec' -Quiet)) {
            throw 'missing unavailable provider diagnostic'
        }
    }
    $env:SPICE_WAVEFORMIO_CODEC = $codec
    $env:SPICE_WAVEFORMIO = 'relative.dll'
    Assert-Rejected @('--arrow',"$dir/bad.arrow")
    "Verified $count rows and failure handling in $dir"
} finally {
    $env:SPICE_WAVEFORMIO_BUFFERS = $originalDepth
    $env:SPICE_WAVEFORMIO = $old
    $env:SPICE_WAVEFORMIO_CODEC = $codec
}
