Describe 'Exact BSIM4 kernel acquisition and output boundaries' -Skip:(!$env:SPICE_BSIM482_BUILD_TEST_ROOT) {
 BeforeAll {
  $script:root=$env:SPICE_BSIM482_BUILD_TEST_ROOT
  if(!(Test-Path -LiteralPath $script:root -PathType Container)){throw 'Existing E: fixture root required'}
  $script:repository=Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
  $script:builder=Join-Path $script:repository 'scripts/Build-Bsim482KernelProbe.ps1'
  $script:archive=$env:SPICE_BSIM482_ARCHIVE
  $script:headers=$env:SPICE_BSIM482_HEADERS
 }
 It 'preserves an existing output directory and sentinel' {
  $output=Join-Path $script:root ('preserve-'+[guid]::NewGuid().ToString('N'))
  New-Item -ItemType Directory -Path $output|Out-Null
  $sentinel=Join-Path $output 'sentinel.txt';Set-Content -LiteralPath $sentinel -Value 'preserve'
  { & $script:builder -Archive $script:archive -HeaderCheckout $script:headers -Output $output }|Should -Throw '*Preserve existing*'
  (Get-Content -LiteralPath $sentinel -Raw).Trim()|Should -Be 'preserve'
 }
 It 'refuses a changed official archive before extraction' {
  $bad=Join-Path $script:root ('bad-'+[guid]::NewGuid().ToString('N')+'.tar.gz');Set-Content -LiteralPath $bad -Value 'not the archive'
  $output=Join-Path $script:root ('hash-'+[guid]::NewGuid().ToString('N'))
  { & $script:builder -Archive $bad -HeaderCheckout $script:headers -Output $output }|Should -Throw '*archive hash differs*'
  Test-Path -LiteralPath $output|Should -BeFalse
 }
 It 'refuses another header revision before creating output' {
  $output=Join-Path $script:root ('pin-'+[guid]::NewGuid().ToString('N'))
  { & $script:builder -Archive $script:archive -HeaderCheckout $script:repository -Output $output }|Should -Throw '*Header checkout pin differs*'
  Test-Path -LiteralPath $output|Should -BeFalse
 }
}
