# Supplemental signal capture only. ngspice exits from these trusted control
# programs before batch RAW output. Never count the instrumented copy as an
# unmodified deck. Keep the original directory for relative .lib resolution.
param([Parameter(Mandatory)][string]$Corpus,[Parameter(Mandatory)][string]$Run,
      [Parameter(Mandatory)][string]$Output,[Parameter(Mandatory)][string]$Ngspice)
$ErrorActionPreference='Stop'
foreach($dir in $Corpus,$Run,(Split-Path $Output)){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
if((Test-Path -LiteralPath $Output) -or !(Test-Path -LiteralPath $Ngspice -PathType Leaf)){throw 'Expected fresh output and ngspice executable'}
New-Item -ItemType Directory -Path $Output|Out-Null
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
$Output=(Resolve-Path -LiteralPath $Output).Path
function Read-Finite([string]$s){
    $n=[double]::Parse($s,[cultureinfo]::InvariantCulture)
    if(![double]::IsFinite($n)){throw 'nonfinite value'}
    $n
}
function Compare-Point($base,$native){
    $lines=[IO.File]::ReadAllText("$base.raw").TrimEnd() -split '\r?\n'
    $complex=$lines[4] -eq 'Flags: complex'
    if($lines[5] -notmatch '^No. Variables:\s+(\d+)' -or $lines[6].Trim() -ne 'No. Points: 1'){throw 'expected one point'}
    $count=[int]$Matches[1]
    if($lines.Count -ne 9+2*$count -or $lines[8+$count] -ne 'Values:'){throw 'unexpected plot length'}
    $values=@{}
    $rows=@(Import-Csv -LiteralPath "$native.csv")
    if($complex){
        if($rows.Count -ne 1){throw 'expected one AC point'}
        foreach($p in $rows[0].PSObject.Properties){$values.Add($p.Name,(Read-Finite $p.Value))}
    }else{
        foreach($row in $rows){$values.Add($row.signal,(Read-Finite $row.value))}
    }
    $missing=@()
    $checked=0
    $errors=0
    for($i=0;$i -lt $count;$i++){
        $key=($lines[8+$i].Trim() -split '\s+')[1]
        $samples=($lines[9+$count+$i].Trim() -replace '^0\s+','').Split(',')
        $names=if($complex){@("${key}_re","${key}_im")}else{$key}
        if($complex -and $key -eq 'frequency'){
            if((Read-Finite $samples[0]) -ne $values.freq_hz){throw 'frequency mismatch'}
            continue
        }
        if($samples.Count -ne @($names).Count){throw 'component count'}
        for($k=0;$k -lt $samples.Count;$k++){
            $name=@($names)[$k]
            if(!$values.ContainsKey($name)){$missing+=$name;continue}
            $want=Read-Finite $samples[$k]
            $abs=if($key -like 'i(*)'){1e-9}else{1e-6}
            if([math]::Abs($values[$name]-$want) -gt $abs+1e-4*[math]::Abs($want)){$errors++}
            $checked++
        }
    }
    $status=if($errors){'mismatch'}elseif(!$checked -or $missing.Count){'unmapped'}else{'agree'}
    "$status $errors/$checked missing=$($missing -join ',')"
}
$report=foreach($row in Import-Csv -LiteralPath "$Run/runs.csv"){
    if($row.exit -ne '0'){continue}
    $key=$row.deck -replace '[\\/]','__'
    $native=Join-Path $Run $key
    if(!(Get-Content -LiteralPath "$native.json" -Raw|ConvertFrom-Json).control_scalars){continue}
    $src=Join-Path $Corpus $row.deck
    if((Get-FileHash -LiteralPath $src).Hash -ne $row.sha256){throw $src}
    $text=[IO.File]::ReadAllText($src)
    $plot=[regex]::Matches($text,'(?im)^[ \t]*(op|ac[ \t]+[^\r\n]*)[ \t]*(?=\r?$)')
    if($plot.Count -ne 1){throw "ambiguous plot $src"}
    $base=Join-Path $Output $key
    $raw=("$base.raw").Replace('\','/')
    if($raw -notmatch '^[a-zA-Z0-9.:/_-]+$'){throw 'Use a simple output path for ngspice write'}
    [IO.File]::WriteAllText("$base.cir",$text.Insert($plot[0].Index+$plot[0].Length,"`nset filetype=ascii`nwrite $raw all"))
    $cfg=[Diagnostics.ProcessStartInfo]::new($Ngspice)
    $cfg.WorkingDirectory=Split-Path $src
    $cfg.UseShellExecute=$false
    $cfg.CreateNoWindow=$true
    foreach($arg in '-n','-b','-o',"$base.log","$base.cir"){$cfg.ArgumentList.Add($arg)}
    $proc=[Diagnostics.Process]::Start($cfg)
    try{
        if(!$proc.WaitForExit(30000)){$proc.Kill($true);throw "timeout $src"}
        if($proc.ExitCode){throw "reference failed $src"}
    }finally{$proc.Dispose()}
    [pscustomobject]@{deck=$row.deck;capture=(Compare-Point $base $native)}
}
$report|Export-Csv -LiteralPath "$Output/capture.csv"
$report
