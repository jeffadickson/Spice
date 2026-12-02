BeforeAll {
 $root=Split-Path $PSScriptRoot -Parent
 $previous=Get-Location
 $repository=Split-Path $root -Parent
 if(!(Test-Path -LiteralPath $repository -PathType Container)){throw 'Missing checkout'}
 Set-Location -LiteralPath $repository
 $comparison=Join-Path $root 'Compare-LtraHistory.cs'
 $launcher=Join-Path $root 'Test-LtraHistory.ps1'
 $reference=$env:SPICE_LTRA_TEST_REFERENCE
 if(!$reference-or!(Test-Path -LiteralPath $reference -PathType Container)){throw 'Set SPICE_LTRA_TEST_REFERENCE to a completed model-only qualification output'}
 if(!(Test-Path -LiteralPath $TestDrive -PathType Container)){throw 'Missing Pester scratch root'}
 $build=Join-Path $TestDrive 'helper-build'
 function New-ReplayCase([string]$name) {
  $path=Join-Path $TestDrive $name
  if(Test-Path -LiteralPath $path){throw 'Fresh test case required'}
  New-Item -ItemType Directory -Path $path|Out-Null
  foreach($family in @('lc','rlc')) {foreach($file in @("$family-history-native.csv","$family-ngspice.dat")){Copy-Item -LiteralPath (Join-Path $reference $file) -Destination $path}}
  return $path
 }
 function Invoke-ReplayComparison([string]$path) {
  & dotnet run --file $comparison --artifacts-path $build -- $path native *> (Join-Path $path 'comparison.log')
  return $LASTEXITCODE
 }
}
Describe 'Model-only LTRA comparison data contracts' {
 It 'checks all finite voltage and source-current maps on the complete native grid' {
  $case=New-ReplayCase 'valid'
  Invoke-ReplayComparison $case|Should -Be 0
  $result=Get-Content -LiteralPath (Join-Path $case 'native-history-native-comparison.json') -Raw|ConvertFrom-Json
  @($result).Count|Should -Be 2
  @($result.signals).Count|Should -Be 6
  ($result.signals|Measure-Object -Property failures -Sum).Sum|Should -Be 0
 }
 It 'refuses a nonfinite native voltage instead of treating NaN as agreement' {
  $case=New-ReplayCase 'nonfinite';$p=Join-Path $case 'lc-ngspice.dat';$lines=[IO.File]::ReadAllLines($p)
  $fields=$lines[1].Trim()-split '\s+';$fields[2]='NaN';$lines[1]=$fields-join ' ';[IO.File]::WriteAllLines($p,$lines)
  Invoke-ReplayComparison $case|Should -Not -Be 0
  Test-Path -LiteralPath (Join-Path $case 'native-history-native-comparison.json')|Should -BeFalse
 }
 It 'refuses a missing current column instead of substituting zero' {
  $case=New-ReplayCase 'missing-current';$p=Join-Path $case 'lc-ngspice.dat';$lines=[IO.File]::ReadAllLines($p)
  $fields=$lines[1].Trim()-split '\s+';$lines[1]=$fields[0..2]-join ' ';[IO.File]::WriteAllLines($p,$lines)
  Invoke-ReplayComparison $case|Should -Not -Be 0
 }
 It 'refuses duplicate native coordinates' {
  $case=New-ReplayCase 'duplicate';$p=Join-Path $case 'lc-ngspice.dat';$lines=[IO.File]::ReadAllLines($p)
  $lines[2]=$lines[1];[IO.File]::WriteAllLines($p,$lines)
  Invoke-ReplayComparison $case|Should -Not -Be 0
 }
 It 'refuses a reference that ends before an engine endpoint' {
  $case=New-ReplayCase 'coverage-gap';$p=Join-Path $case 'lc-ngspice.dat';$lines=[IO.File]::ReadAllLines($p)
  [IO.File]::WriteAllLines($p,$lines[0..($lines.Length-2)])
  Invoke-ReplayComparison $case|Should -Not -Be 0
 }
 It 'preserves existing evidence before any native launch' {
  $oldTemp=$env:TEMP
  {& $launcher -Provider (Join-Path $reference 'lc-ngspice.cir') -Oracle (Join-Path $reference 'rlc-ngspice.cir') -Output $reference}|Should -Throw '*Preserve existing evidence*'
  $env:TEMP|Should -Be $oldTemp
 }
 It 'refuses an absent provider without creating output' {
  $output=Join-Path $TestDrive 'not-created'
  {& $launcher -Provider (Join-Path $TestDrive 'absent.dll') -Oracle (Join-Path $reference 'lc-ngspice.cir') -Output $output}|Should -Throw '*Existing absolute trusted*'
  Test-Path -LiteralPath $output|Should -BeFalse
 }
}

AfterAll {if(Test-Path -LiteralPath $previous.Path -PathType Container){Set-Location -LiteralPath $previous.Path}}

