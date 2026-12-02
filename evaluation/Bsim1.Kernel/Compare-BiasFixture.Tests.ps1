# Pester contracts for the bounded fixture comparator; native compilation is not
# needed for negative tests. Positive input is the retained actual ngspice RAW.
BeforeAll {
 . (Join-Path $PSScriptRoot 'Compare-BiasFixture.ps1')
 if(!(Test-Path -LiteralPath $env:BSIM1_FIXTURE_EVIDENCE -PathType Container)){throw 'Actual fixture evidence directory required'}
 $script:raw=Get-Content -Raw -LiteralPath (Join-Path $env:BSIM1_FIXTURE_EVIDENCE 'oracle.raw')
 $script:rows=@(Import-Csv -LiteralPath (Join-Path $env:BSIM1_FIXTURE_EVIDENCE 'currents.csv'))
 function Copy-Rows { @($script:rows|ForEach-Object {[pscustomobject]@{gate=$_.gate;body=$_.body;current=$_.current}}) }
}
Describe 'Bounded BSIM1 physical current comparison' {
 It 'compares all30 actual independent finite currents' {
  $result=Compare-Bsim1BiasFixture -RawText $raw -Rows $rows
  $result.Checks|Should -Be 30
  $result.MaximumAbsoluteErrorAmperes|Should -BeGreaterThan 0
  $result.MaximumAbsoluteErrorAmperes|Should -BeLessThan 1e-9
 }
 It 'maps by current names after coherent variable/payload reordering' {
  $lines=@($raw -split '\r?\n');$at=[Array]::IndexOf($lines,'Values:')+1
  $lines=$lines|ForEach-Object {$_ -replace '(\s13\s+)i\(v1\)','$1i(v2)' -replace '(\s14\s+)i\(v2\)','$1i(v1)'}
  # RAW has one empty separator after each25scalar point; operate on nonblank payload.
  $prefix=$lines[0..($at-1)];$values=@($lines[$at..($lines.Count-1)]|Where-Object {$_.Trim()})
  for($point=0;$point -lt 6;$point++){$saved=$values[$point*25+13];$values[$point*25+13]=$values[$point*25+14];$values[$point*25+14]=$saved}
  (Compare-Bsim1BiasFixture -RawText (($prefix+$values)-join "`n") -Rows $rows).Checks|Should -Be 30
 }
 It 'rejects oversized fixture' {{Compare-Bsim1BiasFixture -RawText (' '*65537) -Rows $rows}|Should -Throw '*bounded size*'}
 It 'rejects wrong sweep dimension' {{Compare-Bsim1BiasFixture -RawText ($raw -replace '(v\(v-sweep\)\s+)voltage','${1}current') -Rows $rows}|Should -Throw '*sweep mapping*'}
 It 'rejects duplicate point index' {
  $changed=[regex]::Replace($raw,'(?m)^\s*1\s+1\.000000000000000e\+00\s*$',"0`t1.000000000000000e+00")
  {Compare-Bsim1BiasFixture -RawText $changed -Rows $rows}|Should -Throw '*point index*'
 }
 It 'rejects malformed scalar payload' {{Compare-Bsim1BiasFixture -RawText ($raw.Replace('5.000000000000000e-02','0.05 0.06')) -Rows $rows}|Should -Throw '*scalar fixture*'}
 It 'rejects incomplete native columns' {$changed=Copy-Rows;$changed[0]=[pscustomobject]@{gate=0;current=0};{Compare-Bsim1BiasFixture -RawText $raw -Rows $changed}|Should -Throw '*columns*'}
 It 'rejects out-of-range native coordinate' {$changed=Copy-Rows;$changed[0].body=-5;{Compare-Bsim1BiasFixture -RawText $raw -Rows $changed}|Should -Throw '*coordinate*'}
 It 'rejects complex flags' { {Compare-Bsim1BiasFixture -RawText ($raw.Replace('Flags: real','Flags: complex')) -Rows $rows}|Should -Throw '*real*' }
 It 'rejects incorrect variable count' { {Compare-Bsim1BiasFixture -RawText ($raw.Replace('No. Variables: 25','No. Variables: 24')) -Rows $rows}|Should -Throw '*25*' }
 It 'rejects incorrect point count' { {Compare-Bsim1BiasFixture -RawText ($raw.Replace('No. Points: 6','No. Points: 5')) -Rows $rows}|Should -Throw '*6-point*' }
 It 'rejects missing values marker' { {Compare-Bsim1BiasFixture -RawText ($raw.Replace('Values:','Missing:')) -Rows $rows}|Should -Throw '*variable section*' }
 It 'rejects duplicate header' { {Compare-Bsim1BiasFixture -RawText ("Flags: real`n"+$raw) -Rows $rows}|Should -Throw '*duplicate*' }
 It 'rejects duplicate variable index' { {Compare-Bsim1BiasFixture -RawText ($raw -replace '(\s)14(\s+i\(v2\))','${1}13${2}') -Rows $rows}|Should -Throw '*variable index*' }
 It 'rejects duplicate variable name' { {Compare-Bsim1BiasFixture -RawText ($raw.Replace('i(v2)','i(v1)')) -Rows $rows}|Should -Throw '*variable name*' }
 It 'rejects missing/wrong current name' { {Compare-Bsim1BiasFixture -RawText ($raw.Replace('i(v1)','i(wrong)')) -Rows $rows}|Should -Throw '*current mapping*' }
 It 'rejects current with voltage dimension' { {Compare-Bsim1BiasFixture -RawText ($raw -replace '(i\(v1\)\s+)current','${1}voltage') -Rows $rows}|Should -Throw '*dimension*' }
 It 'rejects wrong current mapping despite finite values' {
  $changed=$raw.Replace('i(v1)','i(temporary)').Replace('i(v2)','i(v1)').Replace('i(temporary)','i(v2)')
  {Compare-Bsim1BiasFixture -RawText $changed -Rows $rows}|Should -Throw '*difference*'
 }
 It 'rejects nonfinite oracle payload even outside selected channels' { {Compare-Bsim1BiasFixture -RawText ($raw.Replace('5.000000000000000e-02','NaN')) -Rows $rows}|Should -Throw '*Nonfinite*' }
 It 'rejects truncated oracle payload' { {Compare-Bsim1BiasFixture -RawText ($raw.TrimEnd() -replace '\s+\S+$','') -Rows $rows}|Should -Throw '*payload*' }
 It 'rejects extra oracle payload' { {Compare-Bsim1BiasFixture -RawText ($raw+"`n0.0") -Rows $rows}|Should -Throw '*payload*' }
 It 'rejects duplicate sweep coordinate' {
  $changed=[regex]::Replace($raw,'(?m)^\s*1\s+1\.000000000000000e\+00\s*$',"1`t0.000000000000000e+00")
  {Compare-Bsim1BiasFixture -RawText $changed -Rows $rows}|Should -Throw '*sweep coordinate*'
 }
 It 'rejects duplicate native coordinate' {$changed=Copy-Rows;$changed[1]=$changed[0];{Compare-Bsim1BiasFixture -RawText $raw -Rows $changed}|Should -Throw '*Duplicate native*'}
 It 'rejects native NaN' {$changed=Copy-Rows;$changed[0].current='NaN';{Compare-Bsim1BiasFixture -RawText $raw -Rows $changed}|Should -Throw '*Nonfinite*'}
 It 'rejects native infinity' {$changed=Copy-Rows;$changed[0].current='Infinity';{Compare-Bsim1BiasFixture -RawText $raw -Rows $changed}|Should -Throw '*Nonfinite*'}
 It 'rejects missing native row' {{Compare-Bsim1BiasFixture -RawText $raw -Rows $rows[0..28]}|Should -Throw '*30-current*'}
 It 'rejects wrong finite native current' {$changed=Copy-Rows;$changed[0].current='0.1';{Compare-Bsim1BiasFixture -RawText $raw -Rows $changed}|Should -Throw '*difference*'}
}
