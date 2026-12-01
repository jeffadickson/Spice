BeforeAll {
 $runner=$env:SPICE_ARCHIVE_RUNNER;$engine=$env:SPICE_ENGINE_EXE;$root=$env:SPICE_ARCHIVE_TEST_ROOT
 foreach($file in @($runner,$engine)){if(!$file -or !(Test-Path -LiteralPath $file -PathType Leaf)){throw 'Compiled runner/engine required'}}
 if(!$root -or !(Test-Path -LiteralPath $root -PathType Container)){throw 'Isolated artifact root required'}
 $physical="V1 in 0 DC 2 AC 1`nR1 in out 2k`nR2 out 0 4k`nC1 out 0 1u"
 function Invoke-TransferCase([string]$name,[string]$body){
  $input=Join-Path $root ($name+'.cir');$output=Join-Path $root ($name+'-output')
  if(Test-Path -LiteralPath $input){throw 'Fresh input required'}
  [IO.File]::WriteAllText($input,"Transfer command`n$body`n.end`n")
  & dotnet $runner $input $engine $output *> (Join-Path $root ($name+'.log'))
  return @{Exit=$LASTEXITCODE;Summary=(Get-Content (Join-Path $output 'summary.json') -Raw|ConvertFrom-Json);Output=$output}
 }
 function Read-Transfer($case,$operation){
  $operation.kind|Should -Be 'tf';$operation.requested_points|Should -Be 0;$operation.points.Count|Should -Be 0
  $operation.analytic.status|Should -Be 'executed'
  $result=Get-Content -LiteralPath (Join-Path $case.Output $operation.analytic.result) -Raw|ConvertFrom-Json
  $result.success|Should -BeTrue;$result.transfer_function.success|Should -BeTrue
  return $result.transfer_function
 }
}
Describe 'Original requested TF command execution' {
 It 'archives all port quantities and retains mixed authored order' {
  $case=Invoke-TransferCase 'mixed' "$physical`n.op`n.tf v(out) V1`n.ac lin 1 100 100`n.tf v(in,out) V1"
  $case.Exit|Should -Be 0
  ($case.Summary.operations.kind -join ',')|Should -Be 'op,tf,ac,tf'
  $first=Read-Transfer $case $case.Summary.operations[1]
  [Math]::Abs($first.gain-2/3)|Should -BeLessThan 1e-7
  [Math]::Abs($first.input_ohms-6000)|Should -BeLessThan .001
  [Math]::Abs($first.output_ohms-4000/3)|Should -BeLessThan .001
  $second=Read-Transfer $case $case.Summary.operations[3]
  [Math]::Abs($second.gain-1/3)|Should -BeLessThan 1e-7
 }
 It 'does not omit a still-unsupported sibling sensitivity request' {
  $case=Invoke-TransferCase 'sibling' "$physical`n.tf v(out) V1`n.sens v(out)"
  $case.Exit|Should -Not -Be 0;$case.Summary.status|Should -Be 'refused';$case.Summary.operations.Count|Should -Be 0
 }
 It 'preserves an open input port as the documented null-on-success value' {
  $case=Invoke-TransferCase 'open' "V1 in 0 2`nE1 out 0 in 0 10`nR1 out 0 1k`n.tf v(out) V1"
  $case.Exit|Should -Be 0
  $result=Read-Transfer $case $case.Summary.operations[0]
  [Math]::Abs($result.gain-10)|Should -BeLessThan 1e-7
  $result.input_ohms|Should -BeNullOrEmpty
  $case.Summary.qualification|Should -Be 'not_performed'
 }
}
