# Admission tests never supply a directory containing real mutation source.
# Numerical/binding fault outcomes are verified separately in the private replay.
BeforeAll {
 $repo=Split-Path $PSScriptRoot -Parent
 $script=Join-Path $repo 'scripts/Test-AffineFunctionFaults.ps1'
 $root=$env:SPICE_FAULT_TEST_ROOT
 if(!$root -or !(Test-Path -LiteralPath $root -PathType Container)){throw 'Set an existing isolated E: artifact test root'}
 $private=Join-Path $root 'guard-private'
 if(Test-Path -LiteralPath $private){throw 'Fresh guard fixture required'}
 New-Item -ItemType Directory -Path $private|Out-Null
}
Describe 'Affine macro fault replay admission' {
 It 'rejects a missing private directory before creating output' {
  { & $script -PrivateRoot (Join-Path $root 'absent-private') -Output (Join-Path $root 'out') } | Should -Throw '*Missing directory*'
 }
 It 'rejects a missing output parent' {
  { & $script -PrivateRoot $private -Output (Join-Path $root 'absent-parent/out') } | Should -Throw '*Missing directory*'
 }
 It 'rejects an NTFS source location outside the artifact root' {
  { & $script -PrivateRoot $PSScriptRoot -Output (Join-Path $root 'out') } | Should -Throw '*must stay under artifact root*'
 }
 It 'preserves an existing output instead of reusing it' {
  { & $script -PrivateRoot $private -Output $root } | Should -Throw '*Fresh output required*'
 }
}
