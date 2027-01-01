# Integration checks use real recordings and WaveDiff. Supply paths via
# New-PesterContainer -Data, with a fresh scratch directory on the artifact drive.
param([hashtable]$Run,[string]$Scratch)
BeforeAll {
    $scriptPath=Join-Path $PSScriptRoot '../scripts/Compare-RingControllers.ps1'
    if(!(Test-Path -LiteralPath $Scratch -PathType Container)){throw $Scratch}
}
Describe 'ARCH-QUAL-092 ring comparison' {
    It 'preserves the original grids and reports missing edges in the FD replay' {
        $all=@(& $scriptPath @Run -Output "$Scratch/replay")
        $all.Count | Should -Be 4
        $all.Tool | Should -Be @('ng','peer','guarded','charge')
        $all.Rows | Should -Be @(3803,8909,23185,3965)
        $all.Rises | Should -Be @(21,22,22,21)
        $all.Expected | Should -Be @(22,22,22,22)
        $all[2].VoltageOnlyRetries | Should -Be 8092
        $all[2].ChargeRetries | Should -Be 0
        $all[3].DriftPs | Should -BeGreaterThan 70
        $all[0].Accepted | Should -BeNullOrEmpty
    }
    It 'rejects stale output' {
        { & $scriptPath @Run -Output $Scratch } | Should -Throw '*fresh*'
    }
    It 'rejects changed deck hashes before reading the waveform' {
        $bad=$Run.Clone()
        $bad.ReferenceRuns=$Scratch
        $rows=Import-Csv -LiteralPath "$($Run.ReferenceRuns)/times.csv"
        ($rows|Where-Object tool -eq ng).hash='corrupt'
        $rows|Export-Csv -LiteralPath "$Scratch/times.csv"
        { & $scriptPath @bad -Output "$Scratch/bad" } | Should -Throw '*inconsistent*'
    }
}
