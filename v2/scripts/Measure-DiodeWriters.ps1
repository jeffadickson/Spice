# ARCH-QUAL-062. Time only the standalone solver processes. Compare after
# recording so reader CPU and disk traffic never overlap a timed run.
#requires -Version 7.4
param([Parameter(Mandatory)][string]$Engine,[Parameter(Mandatory)][string]$Apache,
      [Parameter(Mandatory)][string]$WaveformIO,[Parameter(Mandatory)][string]$WaveDiff,
      [Parameter(Mandatory)][string]$Decks,[Parameter(Mandatory)][string]$RawDirectory,
      [Parameter(Mandatory)][string]$Output,[switch]$CompareBuffers,[switch]$ProfilePool,[switch]$ProfileSolver)
if(($CompareBuffers -and $ProfilePool) -or ($ProfileSolver -and ($CompareBuffers -or $ProfilePool))){throw "Choose one benchmark mode"}
$ErrorActionPreference='Stop'
foreach($dir in $Decks,$RawDirectory,(Split-Path $Output)){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
$tags='breakdown_model','forward_model'
$files=@($Engine,$Apache,$WaveformIO,$WaveDiff)
foreach($tag in $tags){$files+="$Decks/$tag.cir","$RawDirectory/$tag.raw"}
foreach($file in $files){if(!(Test-Path -LiteralPath $file -PathType Leaf)){throw $file}}
if(Test-Path -LiteralPath $Output){throw 'Use a fresh directory'}
New-Item -ItemType Directory -Path $Output|Out-Null
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
Get-FileHash -LiteralPath $files|Export-Csv -LiteralPath "$Output/hashes.csv"
$results=foreach($tag in $tags){
    $order=@('csv','apache','native','zstd')
    if($ProfilePool){$order=@('apache','pool2','pool4','pool8','pool16','zstd')}
    if($ProfileSolver){$order=@("disabled","apache","pool2")}
    if($tag -eq 'forward_model'){[array]::Reverse($order)}
    # Counterbalance launch order within each deck and reject fallback.
    if($CompareBuffers){$order=@($order|Where-Object {$_ -in 'apache','native'})
        $order+=@($order[1],$order[0])
    }
    $index=0
    foreach($mode in $order){
        $trial=1+($index -shr 1)
        $index++
        $stem="$Output/$tag-$mode"
        if($CompareBuffers){$stem+="-$trial"}
        $cfg=[Diagnostics.ProcessStartInfo]::new($Engine)
        $cfg.WorkingDirectory=$Output
        $cfg.CreateNoWindow=$true
        $cfg.UseShellExecute=$false
        $cfg.RedirectStandardOutput=$cfg.RedirectStandardError=$true
        $cfg.Environment['SPICE_WAVEFORMIO']=if($mode -eq 'apache'){$Apache}else{$WaveformIO}
        $cfg.Environment['SPICE_WAVEFORMIO_CODEC']=if($mode -eq 'zstd'){'zstd'}else{'plain'}
        $null=$cfg.Environment.Remove('SPICE_WAVEFORMIO_BUFFERS')
        if(($ProfilePool -or $ProfileSolver) -and $mode -notin "apache","disabled"){
            $depth=if($mode -eq 'zstd'){2}else{[int]$mode.Substring(4)}
            $cfg.Environment['SPICE_WAVEFORMIO_BUFFERS']=[string]$depth
        }
        $arguments=@('run',"$Decks/$tag.cir",'--dialect','ngspice','--max-transient-steps','11000000','--json',"$stem.json")
        $wave="$stem.arrow"
        if($ProfileSolver){$arguments+="--profile-transient"}
        if($mode -eq "disabled"){$arguments+="--no-waveform"}
        if($mode -eq 'csv'){$wave="$stem.csv";$arguments+='--csv',$wave}
        foreach($arg in $arguments){$cfg.ArgumentList.Add($arg)}
        $p=[Diagnostics.Process]::Start($cfg)
        try{
            $stdout=$p.StandardOutput.ReadToEndAsync()
            $stderr=$p.StandardError.ReadToEndAsync()
            [long]$peak=0
            # Windows releases the process working-set counters at exit.
            while(!$p.WaitForExit(250)){
                $p.Refresh()
                if(!$p.HasExited){$peak=[math]::Max($peak,$p.PeakWorkingSet64)}
                if(((Get-Date)-$p.StartTime).TotalMinutes -gt 30){
                    $p.Kill($true);$p.WaitForExit();throw "timeout $stem"
                }
            }
            [IO.File]::WriteAllText("$stem.log",$stderr.Result+$stdout.Result)
            if($p.ExitCode){throw "solver failed $stem"}
            $summary=Get-Content -LiteralPath "$stem.json" -Raw|ConvertFrom-Json
            $analysis=$summary.analyses
            if($analysis.Count -ne 1 -or $analysis[0].samples -ne 10000003 -or
                $analysis[0].accepted_steps -ne 10000002){throw "unexpected sample count $stem"}
            $delivery=$analysis[0].arrow_delivery
            if($mode -eq "disabled"){
                if(!$analysis[0].recording_disabled -or $delivery -or (Test-Path -LiteralPath $wave)){
                    throw "recording unexpectedly enabled $stem"
                }
                $delivery="none"
            }elseif($CompareBuffers -or $ProfilePool -or $ProfileSolver){
                $expected=if($mode -eq 'apache'){'append'}else{'leased'}
                if($delivery -ne $expected){throw "expected $expected delivery for $stem"}
            }
            $record=[pscustomobject]@{deck=$tag;mode=$mode;delivery=$delivery;seconds=($p.ExitTime-$p.StartTime).TotalSeconds
                cpu=$p.TotalProcessorTime.TotalSeconds;peak=$peak;bytes=$(if($mode -eq "disabled"){0}else{(Get-Item -LiteralPath $wave).Length})
                path=$wave}
            if($ProfileSolver){
                $profile=$analysis[0].profile
                if($analysis[0].rejected_steps -ne 0 -or $profile.attempts -ne 10000002 -or
                   $profile.sampled -ne 10031 -or !$profile.newton_ns){throw "incomplete profile $stem"}
                foreach($field in "attempts","sampled","iterations","factorizations","factor_reuses","final_stamps","step_ns","newton_ns","device_ns","linear_ns","error_ns","record_ns"){
                    $record|Add-Member -NotePropertyName $field -NotePropertyValue $profile.$field
                }
            }
            if($ProfilePool){
                $stats=$summary.arrow_profile
                if(!$stats -or !$stats.submit_ns){throw "missing profile $stem"}
                if($mode -ne 'apache' -and ($stats.depth -ne $depth -or $stats.rows -ne 10000003 -or
                    $stats.batches -ne 306 -or $stats.high_water -lt 1 -or $stats.high_water -gt $depth -or
                    $stats.file_ns -gt $stats.ipc_ns)){throw "invalid pipeline counters $stem"}
                foreach($field in 'depth','high_water','batches','rows','waits','wait_ns','acquire_ns','submit_ns','finish_ns','drain_ns','idle_ns','validation_ns','ipc_ns','file_ns'){
                    $record|Add-Member -NotePropertyName $field -NotePropertyValue $stats.$field
                }
            }
            $record|Export-Csv -LiteralPath "$Output/times.csv" -Append
            $record
        }finally{$p.Dispose()}
    }
}
foreach($row in $results){
    if($row.mode -eq "disabled"){continue}
    $report="$($row.path).diff.json"
    & $WaveDiff --spice $row.path "$RawDirectory/$($row.deck).raw" --reference-grid --rel 1e-4 --volts 1e-6 --amps 1e-9 --threads 2 --json > $report
    if($LASTEXITCODE){throw "WaveDiff failed $report"}
    $data=Get-Content -LiteralPath $report -Raw|ConvertFrom-Json
    if($data.grid -ne 'reference' -or $data.aligned -or $data.points -ne 10000008 -or
        $data.signals.Count -ne 3 -or $data.values -ne 30000024 -or $data.mismatches -ne 0){
        throw "incomplete comparison $report"
    }
    "$($row.deck) $($row.mode) matched $($data.values)"
}
