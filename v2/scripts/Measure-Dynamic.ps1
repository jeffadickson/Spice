# ARCH-QUAL-067. Execute independent processes serially. Record failures as
# evidence and keep every tool's output isolated from the source decks.
param([Parameter(Mandatory)][string]$Corpus,[Parameter(Mandatory)][string]$Engine,
      [Parameter(Mandatory)][string]$Ngspice,[Parameter(Mandatory)][string]$Rspice,
      [Parameter(Mandatory)][string]$Output,
      [ValidateSet('fd','pd','dd','buck','boost')][string[]]$Cases=@('fd','pd','dd','buck','boost'),
      [ValidateSet('native','ng','peer')][string[]]$Tools=@('native','ng','peer'),
      [ValidateRange(1,7200)][int]$TimeoutSeconds=1800,
      [string[]]$Extra=@())
$ErrorActionPreference='Stop'
foreach($dir in $Corpus,(Split-Path $Output)){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
if(Test-Path -LiteralPath $Output){throw 'Use a new output directory'}
New-Item -ItemType Directory -Path $Output|Out-Null
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
$bins=@{native=$Engine;ng=$Ngspice;peer=$Rspice}
$failed=$false
foreach($case in $Cases){
    $ring=$case.Length -eq 2
    $source=if($ring){"$Corpus/bsim3soi$case"}else{"$PSScriptRoot/../tests/dynamic"}
    if(!(Test-Path -LiteralPath $source -PathType Container)){throw $source}
    $deck=if($ring){"$source/ring51.cir"}else{"$source/$case.cir"}
    $deck=(Resolve-Path -LiteralPath $deck).Path
    foreach($tool in $Tools){
        $stem="$Output/$case-$tool"
        $pi=[Diagnostics.ProcessStartInfo]::new($bins[$tool])
        $pi.WorkingDirectory=Split-Path $deck
        $pi.CreateNoWindow=$true
        $pi.UseShellExecute=$false
        $pi.RedirectStandardError=$pi.RedirectStandardOutput=$true
        $pi.Environment['SPICE_ASCIIRAWFILE']='1'
        $arguments=switch($tool){
            native {
                'run',$deck,'--dialect','ngspice','--json',"$stem.json"
                # PD requests a DC sweep and a transient. Execute both. The
                # legacy RAW exporter writes the transient without a profile.
                if($case -eq 'pd'){'--raw',"$stem.raw"}else{'--profile-transient','--arrow',"$stem.arrow"}
                if($ring){'--btf-amd-order','--reuse-soi-stamps'}
                $Extra
            }
            ng {'-n','-b','-r',"$stem.raw",'-o',"$stem.log",$deck}
            peer {'run',$deck,'-q','--format','ascii','--output',"$stem.raw",'--summary',"$stem.json"}
        }
        foreach($arg in $arguments){$pi.ArgumentList.Add($arg)}
        $p=[Diagnostics.Process]::Start($pi)
        try{
            $out=$p.StandardOutput.ReadToEndAsync()
            $err=$p.StandardError.ReadToEndAsync()
            $timeout=!$p.WaitForExit($TimeoutSeconds*1000)
            if($timeout){$p.Kill($true);$p.WaitForExit()}
            [IO.File]::WriteAllText("$stem.console",$err.Result+$out.Result)
            $row=[pscustomobject]@{deck=$case;tool=$tool;exit=$p.ExitCode;timeout=$timeout
                wall=($p.ExitTime-$p.StartTime).TotalSeconds;cpu=$p.TotalProcessorTime.TotalSeconds
                hash=(Get-FileHash -LiteralPath $deck).Hash;binary=(Get-FileHash -LiteralPath $bins[$tool]).Hash;args=($arguments -join " ")}
            if($timeout -or $p.ExitCode -ne 0){$failed=$true}
            $row|Export-Csv -LiteralPath "$Output/times.csv" -Append
            $row|Format-Table deck,tool,exit,wall,cpu
        }finally{$p.Dispose()}
    }
}
if($failed){throw 'One or more simulations failed. See times.csv.'}
