# This deliberately accepts only the authored six-point, 25-variable ASCII fixture.
# It is not a general ngspice RAW decoder. Reject missing/nonfinite data atomically.
function Compare-Bsim1BiasFixture {
 [CmdletBinding()]
 param([Parameter(Mandatory)][string]$RawText,[Parameter(Mandatory)][object[]]$Rows)
 if($RawText.Length -gt 65536){throw 'Fixture exceeds bounded size'}
 $lines=@($RawText -split '\r?\n'|Where-Object {$_.Trim().Length})
 foreach($header in @('Flags','No\. Variables','No\. Points')){if(@($lines|Where-Object {$_ -match "^${header}:"}).Count -ne 1){throw "Missing/duplicate fixture header $header"}}
 if(@($lines|Where-Object {$_ -match '^Flags:\s+real\s*$'}).Count -ne 1 -or @($lines|Where-Object {$_ -match '^No\. Variables:\s+25\s*$'}).Count -ne 1 -or @($lines|Where-Object {$_ -match '^No\. Points:\s+6\s*$'}).Count -ne 1){throw 'Expected real/25-variable/6-point fixture'}
 $variableMarkers=@(0..($lines.Count-1)|Where-Object {$lines[$_] -eq 'Variables:'})
 $valueMarkers=@(0..($lines.Count-1)|Where-Object {$lines[$_] -eq 'Values:'})
 if($variableMarkers.Count -ne 1 -or $valueMarkers.Count -ne 1 -or $valueMarkers[0]-$variableMarkers[0] -ne 26){throw 'Invalid fixture variable section'}
 $variables=[Collections.Generic.Dictionary[string,int]]::new([StringComparer]::OrdinalIgnoreCase)
 $dimensions=[Collections.Generic.Dictionary[string,string]]::new([StringComparer]::OrdinalIgnoreCase)
 for($index=0;$index -lt 25;$index++){
  $line=$lines[$variableMarkers[0]+1+$index]
  if($line -notmatch '^\s*(\d+)\s+(\S+)\s+(\S+)\s*$' -or [int]$Matches[1] -ne $index){throw 'Missing/duplicate/out-of-order variable index'}
  $name=$Matches[2];$dimension=$Matches[3]
  if(!$variables.TryAdd($name,$index)){throw 'Duplicate fixture variable name'};$dimensions.Add($name,$dimension)
 }
 if(!$variables.ContainsKey('v(v-sweep)') -or $variables['v(v-sweep)'] -ne 0 -or $dimensions['v(v-sweep)'] -ne 'voltage'){throw 'Wrong sweep mapping/dimension'}
 for($body=0;$body -lt 5;$body++){$name='i(v'+($body+1)+')';if(!$variables.ContainsKey($name) -or $dimensions[$name] -ne 'current'){throw "Missing current mapping/dimension $name"}}
 $payloadStart=$valueMarkers[0]+1
 if($lines.Count-$payloadStart -ne 150){throw 'Incomplete or extra fixture payload'}
 $data=[double[,]]::new(6,25)
 for($point=0;$point -lt 6;$point++){for($column=0;$column -lt 25;$column++){
  $line=$lines[$payloadStart+$point*25+$column]
  if($column -eq 0){if($line -notmatch '^\s*(\d+)\s+(\S+)\s*$' -or [int]$Matches[1] -ne $point){throw 'Missing/duplicate/out-of-order point index'};$token=$Matches[2]}
  else{if($line -notmatch '^\s*(\S+)\s*$'){throw 'Invalid scalar fixture payload'};$token=$Matches[1]}
  [double]$value=0
  if(![double]::TryParse($token,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$value) -or ![double]::IsFinite($value)){throw 'Nonfinite or invalid fixture payload'}
  $data[$point,$column]=$value
 };if($data[$point,0] -ne $point){throw 'Missing/duplicate/wrong sweep coordinate'}}
 if($Rows.Count -ne 30){throw 'Expected complete 30-current native fixture'}
 $seen=[Collections.Generic.HashSet[string]]::new();$maximum=0.0
 foreach($row in $Rows){
  if(@($row.PSObject.Properties.Name|Sort-Object) -join ',' -ne 'body,current,gate'){throw 'Invalid native current columns'}
  [int]$gate=0;[int]$body=0;[double]$actual=0
  if(![int]::TryParse([string]$row.gate,[ref]$gate) -or ![int]::TryParse([string]$row.body,[ref]$body) -or $gate -lt 0 -or $gate -gt 5 -or $body -lt -4 -or $body -gt 0){throw 'Invalid native current coordinate'}
  if(!$seen.Add("${gate}:${body}")){throw 'Duplicate native current coordinate'}
  if(![double]::TryParse([string]$row.current,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$actual) -or ![double]::IsFinite($actual)){throw 'Nonfinite or invalid native current'}
  $name='i(v'+(1-$body)+')';$expected=$data[$gate,$variables[$name]]
  $difference=[Math]::Abs($expected-$actual)
  if(![double]::IsFinite($expected) -or ![double]::IsFinite($difference) -or $difference -gt 1e-9){throw "Authored bias difference $difference at gate=$gate body=$body"}
  $maximum=[Math]::Max($maximum,$difference)
 }
 [pscustomobject]@{Checks=$Rows.Count;MaximumAbsoluteErrorAmperes=$maximum}
}
