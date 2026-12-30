# ARCH-QUAL-061. Rotate execution order to balance startup and file cache effects.
# These standalone decks have no includes or control-script output side effects.
param([Parameter(Mandatory)][string]$Corpus,[Parameter(Mandatory)][string]$Engine,
      [Parameter(Mandatory)][string]$Ngspice,[Parameter(Mandatory)][string]$Rspice,
      [Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
foreach($dir in $Corpus,(Split-Path $Output)){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
if(Test-Path -LiteralPath $Output){throw "Use fresh output"}
$tools=[ordered]@{native=$Engine;ngspice=$Ngspice;rspice=$Rspice}
foreach($path in $tools.Values){if(!(Test-Path -LiteralPath $path -PathType Leaf)){throw $path}}
New-Item -ItemType Directory -Path $Output|Out-Null
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
$records=foreach($rel in 'general/rc.cir','resistance/res_simple.cir','general/mosamp.cir'){
    $deck=(Resolve-Path -LiteralPath (Join-Path $Corpus $rel)).Path
    $hash=(Get-FileHash -LiteralPath $deck).Hash
    # Warm once per tool, then measure two complete rotations.
    foreach($trial in 0..6){
        foreach($offset in 0..2){
            $tool=@($tools.Keys)[($trial+$offset)%3]
            $stem=Join-Path $Output "$([IO.Path]::GetFileName($deck)).$trial.$tool"
            $cfg=[Diagnostics.ProcessStartInfo]::new($tools[$tool])
            $cfg.WorkingDirectory=Split-Path $deck
            $cfg.UseShellExecute=$false
            $cfg.CreateNoWindow=$true
            $cfg.RedirectStandardError=$cfg.RedirectStandardOutput=$true
            $cfg.Environment['SPICE_ASCIIRAWFILE']='1'
            $arguments=switch($tool){
                native {'run',$deck,'--json',"$stem.json",'--dialect','ngspice','--amd-order'}
                ngspice {'-n','-b','-r',"$stem.raw",'-o',"$stem.log",$deck}
                rspice {'run',$deck,'-q','--format','raw','--output',"$stem.raw",'--summary',"$stem.json"}
            }
            foreach($arg in $arguments){$cfg.ArgumentList.Add($arg)}
            $p=[Diagnostics.Process]::Start($cfg)
            try{
                $err=$p.StandardError.ReadToEndAsync()
                $out=$p.StandardOutput.ReadToEndAsync()
                if(!$p.WaitForExit(120000)){$p.Kill($true);$p.WaitForExit();throw "Timeout $stem"}
                [IO.File]::WriteAllText("$stem.console",$err.Result+$out.Result)
                $wave=if($tool -eq 'native'){"$stem.arrow"}else{"$stem.raw"}
                if($p.ExitCode -or !(Test-Path -LiteralPath $wave -PathType Leaf) -or
                    !(Get-Item -LiteralPath $wave).Length){throw "Failed $stem"}
                [pscustomobject]@{deck=$rel;sha256=$hash;trial=$trial;tool=$tool
                    ms=($p.ExitTime-$p.StartTime).TotalMilliseconds;bytes=(Get-Item -LiteralPath $wave).Length}
            }finally{$p.Dispose()}
        }
    }
}
$records|Export-Csv -LiteralPath "$Output/trials.csv"
$records|Where-Object trial -gt 0|Group-Object deck,tool|ForEach-Object {
    $sorted=@($_.Group.ms|Sort-Object)
    [pscustomobject]@{pair=$_.Name;median=($sorted[2]+$sorted[3])/2;min=$sorted[0];max=$sorted[-1]}
}
