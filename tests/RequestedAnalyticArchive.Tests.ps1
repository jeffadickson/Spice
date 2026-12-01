# End-to-end tests of the compiled normal deck entry point. Real analytic
# results must survive the archive boundary; an empty request list is not a result.
BeforeAll {
 $runner=$env:SPICE_ARCHIVE_RUNNER
 $engine=$env:SPICE_ENGINE_EXE
 $root=$env:SPICE_ARCHIVE_TEST_ROOT
 foreach($file in @($runner,$engine)){if(!$file -or !(Test-Path -LiteralPath $file -PathType Leaf)){throw 'Existing runner and engine required'}}
 if(!$root -or !(Test-Path -LiteralPath $root -PathType Container)){throw 'Existing isolated artifact root required'}
 $section="Vin in 0 DC 5 AC 3`nR1 in out 1k ac=4k`nR2 out 0 4k`nC1 out 0 1n"
 function Invoke-ArchiveCase([string]$name,[string]$text,[string]$engineOverride=''){
  $input=Join-Path $root ($name+'.cir');$output=Join-Path $root ($name+'-output');$log=Join-Path $root ($name+'.log')
  if(Test-Path -LiteralPath $input){throw 'Fresh case required'}
  [IO.File]::WriteAllText($input,$text)
  $selectedEngine=if($engineOverride){$engineOverride}else{$engine}
  & dotnet $runner $input $selectedEngine $output *> $log
  $exit=$LASTEXITCODE
  $summary=Get-Content -LiteralPath (Join-Path $output 'summary.json') -Raw|ConvertFrom-Json
  return @{Exit=$exit;Summary=$summary;Output=$output}
 }
 function Assert-ArchivedPole($case,$operation){
  $operation.requested_points|Should -Be 0
  $operation.points.Count|Should -Be 0
  $operation.analytic.status|Should -Be 'executed'
  $operation.analytic.result|Should -Not -BeNullOrEmpty
  $result=Get-Content -LiteralPath (Join-Path $case.Output $operation.analytic.result) -Raw|ConvertFrom-Json
  $result.id|Should -Be $operation.id
  $result.success|Should -BeTrue
  $result.pole_zero.success|Should -BeTrue
  $result.pole_zero.poles.Count|Should -Be 1
  [Math]::Abs($result.pole_zero.poles[0]+500000)|Should -BeLessThan 1e-6
  $result.pole_zero.zeros.Count|Should -Be 0
 }
}
Describe 'Requested analytic result archival' {
 It 'archives a typed pole-zero result instead of succeeding through an empty point set' {
  $case=Invoke-ArchiveCase 'pole-only' "Pole only`n$section`n.control`npz in 0 out 0 vol pz`n.endc`n.end`n"
  $case.Exit|Should -Be 0
  $case.Summary.status|Should -Be 'executed'
  $case.Summary.operations.Count|Should -Be 1
  Assert-ArchivedPole $case $case.Summary.operations[0]
 }
 It 'keeps point and analytic operations in their authored order' {
  $case=Invoke-ArchiveCase 'mixed' "Mixed`n$section`n.control`nop`npz in 0 out 0 vol pz`nop`n.endc`n.end`n"
  $case.Exit|Should -Be 0
  ($case.Summary.operations.kind -join ',')|Should -Be 'op,pz,op'
  $case.Summary.operations[0].points.Count|Should -Be 1
  $case.Summary.operations[2].points.Count|Should -Be 1
  Assert-ArchivedPole $case $case.Summary.operations[1]
 }
 It 'refuses unsupported root domains without inventing a completed analytic result' {
  $case=Invoke-ArchiveCase 'unsupported' "Complex zeros`nV1 1 0 12 AC 1`nC1 1 2 1u`nC2 2 3 1u`nR3 2 0 1k`nR4 1 3 10k`n.control`npz 1 0 3 0 vol pz`n.endc`n.end`n"
  $case.Exit|Should -Not -Be 0
  $case.Summary.status|Should -Be 'refused'
  $case.Summary.operations.Count|Should -Be 0
 }
 It 'keeps a native protocol failure distinct from a later successful analytic result' -Skip:(!$IsWindows) {
  # A read-only OS search utility exits promptly but cannot speak the simulator
  # protocol. This challenges the transport boundary without another fake solver.
  $badEngine=Join-Path $env:SystemRoot 'System32/where.exe'
  if(!(Test-Path -LiteralPath $badEngine -PathType Leaf)){throw 'OS search utility unavailable'}
  $case=Invoke-ArchiveCase 'transport-failure' "Bad transport`n$section`n.control`nop`npz in 0 out 0 vol pz`n.endc`n.end`n" $badEngine
  $case.Exit|Should -Not -Be 0
  $case.Summary.status|Should -Be 'failed'
  $case.Summary.operations[0].status|Should -Be 'failed'
  Assert-ArchivedPole $case $case.Summary.operations[1]
 }
 It 'retains the analytic result from the byte-identical original AC-resistance regression' -Skip:(!$env:SPICE_RSPICE_CORPUS) {
  $original=Join-Path $env:SPICE_RSPICE_CORPUS 'tests/ngspice/regression/pz/ac-resistance.cir'
  if(!(Test-Path -LiteralPath $original -PathType Leaf)){throw 'Pinned original missing'}
  $hash=(Get-FileHash -LiteralPath $original).Hash
  $case=Invoke-ArchiveCase 'original-ac-resistance' ([IO.File]::ReadAllText($original))
  (Get-FileHash -LiteralPath (Join-Path $root 'original-ac-resistance.cir')).Hash|Should -Be $hash
  $case.Exit|Should -Be 0
  ($case.Summary.operations.kind -join ',')|Should -Be 'op,ac,pz'
  Assert-ArchivedPole $case $case.Summary.operations[2]
 }
}
