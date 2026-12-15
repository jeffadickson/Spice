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
# Compare every point including secondary AC components by reference name.
function Compare-Plot($file,$native){
    $lines=[IO.File]::ReadAllText($file).TrimEnd() -split '(?:\r?\n)+'
    $complex=$lines[4] -eq 'Flags: complex'
    if(!$complex -and $lines[4] -ne 'Flags: real'){throw 'bad flags'}
    if($lines[5] -notmatch '^No. Variables:\s+(\d+)'){throw 'missing variables'}
    $count=[int]$Matches[1]
    if($lines[6] -notmatch '^No. Points:\s+(\d+)'){throw 'missing points'}
    $n=[int]$Matches[1]
    if(!$n -or !$count -or $lines.Count -ne 9+$count*(1+$n) -or $lines[8+$count] -ne 'Values:'){throw 'unexpected plot length'}
    $checked=0
    $errors=0
    $missing=@()
    $seen=@{}
    for($i=0;$i -lt $count;$i++){
        $key=($lines[8+$i].Trim() -split '\s+')[1].ToLowerInvariant()
        # ngspice prefixes hierarchical branch names with the device type.
        # Strip it only for a matching leaf type and a unique native column.
        if(!$native.Contains($key) -and $key -match '^i\(([bv])\.(x[^()]+\.\1[^.()]*)\)$'){
            $candidate="i($($Matches[2]))"
            if($native.Contains($candidate)){$key=$candidate}
        }
        $axis=$i -eq 0 -and ($key -eq 'frequency' -or $key -like '*-sweep*')
        if($axis -and $key -like '*temp-sweep*'){$key='temp-sweep'}
        elseif($axis -and $key -ne 'frequency'){$key='sweep'}
        $names=@($key)
        if($complex -and !$axis){$names+=($key+'_im')}
        foreach($name in $names){
            if($seen.ContainsKey($name)){throw "duplicate column $name"}
            $seen.Add($name,$true)
            if(!$native.Contains($name)){$missing+=$name}
            elseif($native[$name].Count -ne $n){throw "grid size $name"}
        }
        for($j=0;$j -lt $n;$j++){
            $value=$lines[9+$count+$count*$j+$i].Trim()
            if(!$i){
                if($value -notmatch "^$j\s+(.+)$"){throw 'unexpected RAW row'}
                $value=$Matches[1]
            }
            $samples=$value.Split(',')
            if($samples.Count -ne (1+[int]$complex)){throw 'component count'}
            for($k=0;$k -lt $names.Count;$k++){
                $name=$names[$k]
                if(!$native.Contains($name)){continue}
                $want=Read-Finite $samples[$k]
                $actual=Read-Finite $native[$name][$j]
                if($axis){
                    if([math]::Abs($actual-$want) -gt 1e-12*[math]::Max(1,[math]::Abs($want))){throw "axis $key"}
                    continue
                }
                $abs=if($key -like 'i(*)'){1e-9}else{1e-6}
                if([math]::Abs($actual-$want) -gt $abs+1e-4*[math]::Abs($want)){$errors++}
                $checked++
            }
        }
    }
    [pscustomobject]@{checked=$checked;errors=$errors;missing=$missing}
}
$report=foreach($row in Import-Csv -LiteralPath "$Run/runs.csv"){
    if($row.exit -ne '0'){continue}
    $key=$row.deck -replace '[\\/]','__'
    $native=Join-Path $Run $key
    $data=Get-Content -LiteralPath "$native.json" -Raw|ConvertFrom-Json -AsHashtable
    if(!$data.Contains('control_scalars')){continue}
    $src=Join-Path $Corpus $row.deck
    if((Get-FileHash -LiteralPath $src).Hash -ne $row.sha256){throw $src}
    $text=[IO.File]::ReadAllText($src)
    $plot=[regex]::Matches($text,'(?im)^[ \t]*(op|(?:ac|dc)[ \t]+[^\r\n]*)[ \t]*(?=\r?$)')
    if(!$plot.Count -or $plot.Count -ne $data.control_plots.Count){throw "ambiguous plot $src"}
    $base=Join-Path $Output $key
    for($i=$plot.Count-1;$i -ge 0;$i--){
        $raw=("$base.$i.raw").Replace('\','/')
        if($raw -notmatch '^[a-zA-Z0-9.:/_-]+$'){throw 'Use a simple output path for ngspice write'}
        $text=$text.Insert($plot[$i].Index+$plot[$i].Length,"`nset filetype=ascii`nwrite $raw")
    }
    [IO.File]::WriteAllText("$base.cir",$text)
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
    $checked=0
    $errors=0
    $missing=@()
    for($i=0;$i -lt $plot.Count;$i++){
        $item=Compare-Plot "$base.$i.raw" $data.control_plots[$i]
        $checked+=$item.checked
        $errors+=$item.errors
        $missing+=$item.missing
    }
    $status=if($errors){'mismatch'}elseif(!$checked -or $missing.Count){'unmapped'}else{'agree'}
    [pscustomobject]@{deck=$row.deck;plots=$plot.Count;capture="$status $errors/$checked missing=$($missing -join ',')"}
}
$report|Export-Csv -LiteralPath "$Output/capture.csv"
$report
