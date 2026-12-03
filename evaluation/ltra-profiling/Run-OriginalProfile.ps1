param([switch]$Run)
$ErrorActionPreference='Stop'
$root=$PSScriptRoot;$engine=Join-Path $root 'profile-engine/circuit-simulator.exe'
$module=Join-Path $root 'native-build/code/spice_ltra_history.dll';$request=Join-Path $root 'original-request.json'
foreach($pair in @(@($engine,'35664B6974338B0DB7C798EC99462F418B2F95CB36AE41A4C81DD5F4E3531507'),@($module,'51452AC9216DFAAA07382487111271285777E7BC485F25A3AA41FB3C691BF731'),@($request,'B3CA7D8F21AFD3FF9DF5987A38F23DB042B689D0B7C4CA388BA7F7D3FD0A7409'))){if(-not(Test-Path -LiteralPath $pair[0] -PathType Leaf)-or(Get-FileHash -LiteralPath $pair[0]).Hash-ne$pair[1]){throw 'Pinned experiment input mismatch'}}
if(-not$Run){Write-Output 'Validated producer/module/original hashes. No workload launched; use -Run only in the approved quiet window.';return}
$output=Join-Path $root 'original-profile';if(Test-Path -LiteralPath $output){throw 'Fresh diagnostic output required'}
if(-not(Test-Path -LiteralPath $root -PathType Container)){throw 'Missing run parent'};New-Item -ItemType Directory -Path $output|Out-Null
$common=(& git -C J:/dev/spnoise-1202 rev-parse --git-common-dir).Trim();$work=Join-Path (Split-Path -Parent $common) 'work';if(-not(Test-Path -LiteralPath $work -PathType Container)){throw 'Missing canonical work'}
$lease=$null;$child=$null
try{
 $lease=[IO.File]::Open((Join-Path $work 'endurance.lock'),'OpenOrCreate','ReadWrite','None')
 $start=[Diagnostics.ProcessStartInfo]::new($engine);$start.WorkingDirectory=Join-Path $root 'source';$start.UseShellExecute=$false;$start.CreateNoWindow=$true;$start.RedirectStandardInput=$true;$start.RedirectStandardOutput=$true;$start.RedirectStandardError=$true;$start.StandardInputEncoding=[Text.UTF8Encoding]::new($false)
 foreach($name in @('SPICE_VBIC_HOST','SPICE_BSIM1_HOST','SPICE_BSIM330_HOST','SPICE_BSIM4_HOST','SPICE_INTEL_HOST')){$start.Environment.Remove($name)|Out-Null}
 $start.Environment['SPICE_LTRA_HOST']=$module;$start.Environment['SPICE_LTRA_PROFILE_OUTPUT']=Join-Path $output 'profile.ndjson';$start.Environment['RUST_LOG']='error';$start.Environment['TEMP']=$output;$start.Environment['TMP']=$output
 $watch=[Diagnostics.Stopwatch]::StartNew();$child=[Diagnostics.Process]::Start($start);$stdout=$child.StandardOutput.ReadToEndAsync();$stderr=$child.StandardError.ReadToEndAsync()
 [ordered]@{pid=$child.Id;started_utc=$child.StartTime.ToUniversalTime().ToString('o');guardian=$PID;source_baseline='61041cebf716fe7fd17f32fc55cf54e81a102535';request_sha256=(Get-FileHash -LiteralPath $request).Hash;engine_sha256=(Get-FileHash -LiteralPath $engine).Hash;module_sha256=(Get-FileHash -LiteralPath $module).Hash;process_deadline_seconds=30;original_stop_s=47e-9;controls='exact frozen request bytes, Faer; no changed LTE/history/tolerances';profile='private source counters, optimized release; not uninstrumented performance qualification';memory='Windows managed; no cap';lease=(Join-Path $work 'endurance.lock')}|ConvertTo-Json -Depth 5|Set-Content -LiteralPath (Join-Path $output 'launch.json')
 $child.StandardInput.Write([IO.File]::ReadAllText($request));$child.StandardInput.Close()
 $remaining=[Math]::Max(0,30000-[int][Math]::Ceiling($watch.Elapsed.TotalMilliseconds));$timeout=-not$child.WaitForExit($remaining)
 $stopObserved=$watch.Elapsed.TotalSeconds;if($timeout){$child.Kill($true);$child.WaitForExit()}
 $stdout.GetAwaiter().GetResult()|Set-Content -LiteralPath (Join-Path $output 'stdout.json');$stderr.GetAwaiter().GetResult()|Set-Content -LiteralPath (Join-Path $output 'stderr.log')
 $cpu=$null;try{$cpu=$child.TotalProcessorTime.TotalSeconds}catch{}
 [ordered]@{exit=$child.ExitCode;timed_out=$timeout;stop_observed_seconds=$stopObserved;elapsed_including_collection_seconds=$watch.Elapsed.TotalSeconds;cpu_seconds=$cpu;status=if($timeout){'censored_30_second_diagnostic'}else{'exited_check_response_separately'};original_gain=0;ended_utc=[DateTime]::UtcNow.ToString('o')}|ConvertTo-Json|Set-Content -LiteralPath (Join-Path $output 'exit.json')
}finally{if($lease){$lease.Dispose()};[DateTime]::UtcNow.ToString('o')|Set-Content -LiteralPath (Join-Path $output 'lease-released.txt')}
