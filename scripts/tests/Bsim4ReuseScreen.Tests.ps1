#requires -Version 7.0
Describe 'BSIM4 candidate screen provenance' -Skip:([string]::IsNullOrWhiteSpace($env:SPICE_BSIM4_TEST_ROOT)) {
 BeforeAll {
  $raw=$env:SPICE_BSIM4_TEST_ROOT;if(!$raw -or !(Test-Path -LiteralPath $raw -PathType Container)){throw 'Existing E: root required'}
  $repo=Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
  $script=Join-Path $repo 'scripts/Run-Bsim4ReuseScreen.ps1'
  $qualification=$env:SPICE_BSIM4_QUALIFICATION;if(!(Test-Path -LiteralPath $qualification -PathType Leaf)){throw 'Set SPICE_BSIM4_QUALIFICATION'};$baseline=Get-Content -LiteralPath $qualification -Raw|ConvertFrom-Json
  $originalEntry=$baseline.rows|Where-Object path -like '*/BSIM4_v4p82/test4.cir'|Select-Object -First 1
  $common=@{Corpus=$env:SPICE_BSIM4_CORPUS;QualificationAssemblyDirectory=(Join-Path $raw 'frontend/bin/Simulator.RequestedQualification/debug');Antlr=$env:SPICE_BSIM4_ANTLR;Worker=(Join-Path $raw 'managed/bin/SpiceSharp.Bsim4Reuse/debug/SpiceSharp.Bsim4Reuse.dll');Ngspice=$env:SPICE_BSIM4_ORACLE}
 }
 It 'rejects an edited expansion against the retained qualification hash' {
  $test=Join-Path $raw ('pester-expanded-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory -Path "$test/cases/0000" -Force|Out-Null
  @{rows=@($originalEntry)}|ConvertTo-Json -Depth 15|Set-Content "$test/summary.json";Set-Content "$test/cases/0000/expanded.cir" 'edited bytes'
  { & $script @common -Qualification "$test/summary.json" -Output "$test/output" }|Should -Throw '*Expanded identity differs from frozen qualification*'
  Test-Path -LiteralPath "$test/output/case-0000/candidate.json"|Should -BeFalse
 }
 It 'rejects a corpus path escape before child launch' {
  $test=Join-Path $raw ('pester-path-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory -Path $test|Out-Null
  $row=$originalEntry|ConvertTo-Json -Depth 15|ConvertFrom-Json;$row.path='../escape/BSIM4_v4p82/test4.cir';@{rows=@($row)}|ConvertTo-Json -Depth 15|Set-Content "$test/summary.json"
  { & $script @common -Qualification "$test/summary.json" -Output "$test/output" }|Should -Throw '*Original escaped corpus root*'
 }
 It 'preserves an existing output directory' {
  $test=Join-Path $raw ('pester-output-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory -Path $test|Out-Null;Set-Content "$test/sentinel" 'preserve'
  { & $script @common -Qualification $qualification -Output $test }|Should -Throw '*Fresh output required*'
  Get-Content "$test/sentinel"|Should -Be 'preserve'
 }
 It 'runs all frozen candidate grids while keeping product gain counts false' {
  $test=Join-Path $raw ('pester-success-'+[guid]::NewGuid().ToString('N'))
  & $script @common -Qualification $qualification -Output $test -ReplayNativeGrid
  $summary=Get-Content -LiteralPath (Join-Path $test summary.json) -Raw|ConvertFrom-Json
  $summary.state|Should -Be 'completed';$summary.rows.Count|Should -Be 9
  ($summary.rows.candidate_points|Measure-Object -Sum).Sum|Should -Be 3300
  @($summary.rows|Where-Object{$_.candidate_status -ne 'executed' -or $_.counts_as_our_original_gain -or $_.candidate_run.timeout -or $_.native_run.timeout}).Count|Should -Be 0
  @($summary.rows|ForEach-Object comparisons|Where-Object status -ne 'compared').Count|Should -Be 0
 }}
