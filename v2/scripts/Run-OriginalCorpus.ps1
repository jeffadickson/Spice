# Run only a reviewed, trusted checkout. ngspice executes embedded control scripts.
param([Parameter(Mandatory)][string]$Corpus,[Parameter(Mandatory)][string]$Engine,
      [Parameter(Mandatory)][string]$Output,[string]$Ngspice,
      [switch]$ReferenceOnly,[switch]$RspiceOnly,[switch]$LegacyCsv,[ValidateRange(1,3600)][int]$TimeoutSeconds=30,
      [string[]]$SolverOptions=@(),[string]$CommonFrom,[ValidateRange(1,8)][int]$Workers=2)
$ErrorActionPreference='Stop'
if($RspiceOnly -and ($ReferenceOnly -or $Ngspice -or $LegacyCsv -or $SolverOptions.Count)){
    throw 'Use -RspiceOnly with the standalone RSpice CLI as -Engine and a fresh output'
}
if($ReferenceOnly -and !$Ngspice){throw 'ReferenceOnly requires Ngspice'}
if(!(Test-Path -LiteralPath $Corpus -PathType Container)){throw $Corpus}
if(!(Test-Path -LiteralPath (Split-Path $Output) -PathType Container) -or (Test-Path -LiteralPath $Output)){throw $Output}
foreach($exe in @($Engine,$Ngspice)){if($exe -and !(Test-Path -LiteralPath $exe -PathType Leaf)){throw $exe}}
$Corpus=(Resolve-Path -LiteralPath $Corpus).Path
New-Item -ItemType Directory -Path $Output|Out-Null
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
$files=Get-ChildItem -LiteralPath $Corpus -File -Recurse -Filter '*.cir' | Sort-Object FullName
# Retime the identical successful subset without dropping includes or models.
if($CommonFrom){
    $selected=@{}
    foreach($row in Import-Csv -LiteralPath $CommonFrom){
        if($row.common -eq 'True'){$selected.Add($row.deck,$row.sha256)}
    }
    $files=@(foreach($f in $files){
        $name=[IO.Path]::GetRelativePath($Corpus,$f.FullName)
        if($selected.ContainsKey($name)){
            if((Get-FileHash -LiteralPath $f.FullName).Hash -ne $selected[$name]){throw "Changed input $name"}
            $f
        }
    })
    if(!$files.Count -or $files.Count -ne $selected.Count){throw 'Missing or empty matched subset'}
}
$rows=$files | ForEach-Object -ThrottleLimit $Workers -Parallel {
    $ErrorActionPreference='Stop'
    $deck=$_.FullName
    $rel=[IO.Path]::GetRelativePath($using:Corpus,$deck)
    $base=Join-Path $using:Output ($rel -replace '[\\/]','__')
    $oracle=$using:Ngspice
    $elapsed=@{}
    $hash=(Get-FileHash -LiteralPath $deck).Hash
    function Invoke-Bounded($exe,$arguments,$tag){
        $cfg=[Diagnostics.ProcessStartInfo]::new($exe)
        $cfg.WorkingDirectory=Split-Path $deck
        $cfg.UseShellExecute=$false
        $cfg.CreateNoWindow=$true
        $cfg.RedirectStandardError=$cfg.RedirectStandardOutput=$true
        $cfg.Environment['SPICE_ASCIIRAWFILE']='1'
        foreach($arg in $arguments){$cfg.ArgumentList.Add($arg)}
        $p=[Diagnostics.Process]::Start($cfg)
        try{
            $stderr=$p.StandardError.ReadToEndAsync()
            $stdout=$p.StandardOutput.ReadToEndAsync()
            $timeout=!$p.WaitForExit(1000*$using:TimeoutSeconds)
            if($timeout){$p.Kill($true);$p.WaitForExit()}
            [IO.File]::WriteAllText("$base.$tag.log",$stderr.Result+$stdout.Result)
            $elapsed[$tag]=($p.ExitTime-$p.StartTime).TotalMilliseconds
            if($timeout){return 'timeout'}
            return $p.ExitCode
        }finally{$p.Dispose()}
    }
    $exit='unused'
    $peer=$null
    if($using:RspiceOnly){
        # Standalone process wall time. No nested oracle or conformance harness.
        $peer=Invoke-Bounded $using:Engine @('run',$deck,'-q','--format','raw','--output',"$base.raw",'--summary',"$base.summary.json") 'rspice'
    }elseif(!$using:ReferenceOnly){
        $options=@('run',$deck,'--json',"$base.json") + $using:SolverOptions
        # Let the parsed analysis choose the format. Never guess from deck text.
        $export=if($using:LegacyCsv){'--csv',"$base.csv"}else{'--waveform',$base}
        $exit=Invoke-Bounded $using:Engine ($options+$export) 'cli'
        if($exit -eq 3 -and (Select-String -LiteralPath "$base.cli.log" 'CSV requires one analysis|selected analysis has no CSV representation' -Quiet)){
            $exit=Invoke-Bounded $using:Engine $options 'multi'
        }
    }
    $ref=if($oracle){Invoke-Bounded $oracle @('-n','-b','-r',"$base.raw",'-o',"$base.ng.log",$deck) 'oracle'}
    [pscustomobject]@{deck=$rel;sha256=$hash;exit=$exit;oracle=$ref
        native_ms=if(!$using:ReferenceOnly -and !$using:RspiceOnly){$elapsed.cli+$elapsed.multi}
        oracle_ms=$elapsed.oracle
        rspice=$peer
        rspice_ms=$elapsed.rspice}
}
if($rows.Count -ne $files.Count){throw 'Incomplete run'}
$rows|Sort-Object deck|Export-Csv -LiteralPath "$Output/runs.csv"
$field=if($RspiceOnly){'rspice'}elseif($ReferenceOnly){'oracle'}else{'exit'}
$rows|Group-Object $field|Select-Object Count,Name
