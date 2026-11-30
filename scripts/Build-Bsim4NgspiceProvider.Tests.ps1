Describe 'Pinned BSIM4 compatibility build admission' {
 BeforeAll {
  $repo=Split-Path $PSScriptRoot -Parent
  $script=Join-Path $PSScriptRoot 'Build-Bsim4NgspiceProvider.ps1'
  $raw=$env:SPICE_BSIM4_BUILD_TEST_ROOT
  $source=$env:SPICE_NGSPICE_CHECKOUT
  foreach($dir in @($repo,$raw,$source)){if(!(Test-Path -LiteralPath $dir -PathType Container)){throw 'Existing test directories required'}}
 }
 It 'Refuses a missing source before creating output' {
  $output=Join-Path $raw 'missing-source-output'
  {& $script -SourceCheckout (Join-Path $raw 'missing-source') -Output $output}|Should -Throw '*Missing directory*'
  Test-Path -LiteralPath $output|Should -BeFalse
 }
 It 'Preserves an existing output and its contents' {
  $output=Join-Path $raw 'existing-output'
  if(!(Test-Path -LiteralPath $output)){New-Item -ItemType Directory -Path $output|Out-Null}
  $marker=Join-Path $output 'marker.txt';[IO.File]::WriteAllText($marker,'preserve')
  {& $script -SourceCheckout $source -Output $output}|Should -Throw '*Preserve existing output*'
  [IO.File]::ReadAllText($marker)|Should -BeExactly 'preserve'
 }
 It 'Rejects an output outside the configured artifact root' {
  $parent=Join-Path $repo 'work'
  if(!(Test-Path -LiteralPath $parent -PathType Container)){throw 'Existing work directory required'}
  $output=Join-Path $parent ('not-bulk-'+[guid]::NewGuid().ToString('N'))
  {& $script -SourceCheckout $source -Output $output}|Should -Throw '*under artifact root*'
  Test-Path -LiteralPath $output|Should -BeFalse
 }
 It 'Rejects another checkout revision without creating output' {
  $output=Join-Path $raw 'wrong-pin-output'
  {& $script -SourceCheckout $repo -Output $output}|Should -Throw '*source pin differs*'
  Test-Path -LiteralPath $output|Should -BeFalse
 }
}