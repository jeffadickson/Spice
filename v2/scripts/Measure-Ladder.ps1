# ARCH-QUAL-011. Equal observation scope, original netlist, serial alternating processes.
# Current injection gives an independent exact voltage at every node of this ladder.
param([Parameter(Mandatory)][string]$Engine,[Parameter(Mandatory)][string]$Ngspice,
      [Parameter(Mandatory)][string]$Output,[int[]]$Sizes=@(1000,3000,10000),
      [ValidateRange(1,100)][int]$Repetitions=20)
$ErrorActionPreference='Stop'
foreach($p in $Engine,$Ngspice){if(!(Test-Path -LiteralPath $p -PathType Leaf)){throw $p}}
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
$Output=(Resolve-Path -LiteralPath $Output).Path
$log=Join-Path $Output 'samples.csv'
if(Test-Path -LiteralPath $log){throw 'Use fresh output'}
foreach($n in $Sizes){
    if($n -lt 2 -or $n -gt 10000){throw 'Size outside qualification range'}
    $deck=Join-Path $Output "ladder$n.cir"
    $lines=@("Resistive ladder $n","I1 0 $n 1m")
    $lines+=@(for($k=1;$k -le $n;$k++){"R$k $k $($k-1) 1"})
    [IO.File]::WriteAllLines($deck,[string[]]($lines+@('.op','.end')))
    foreach($trial in -3..($Repetitions-1)){
        $order=if($trial%2){'ng','v2'}else{'v2','ng'}
        foreach($provider in $order){
            $prefix=Join-Path $Output "$n-$provider-$trial"
            $file="$prefix.data"
            $exe=if($provider -eq 'ng'){$Ngspice}else{$Engine}
            $arg=if($provider -eq 'ng'){'-n','-D','filetype=ascii','-b','-r',$file,'-o',"$prefix.log",$deck}else{'run',$deck,'--csv',$file,'--json',"$prefix.json"}
            $psi=[Diagnostics.ProcessStartInfo]::new((Resolve-Path -LiteralPath $exe).Path)
            $psi.WorkingDirectory=$Output
            $psi.UseShellExecute=$false
            $psi.CreateNoWindow=$true
            $psi.RedirectStandardOutput=$psi.RedirectStandardError=$true
            foreach($token in $arg){$psi.ArgumentList.Add($token)}
            $timer=[Diagnostics.Stopwatch]::StartNew()
            $p=[Diagnostics.Process]::Start($psi)
            $stdout=$p.StandardOutput.ReadToEndAsync()
            $stderr=$p.StandardError.ReadToEndAsync()
            if(!$p.WaitForExit(30000)){$p.Kill($true);$p.WaitForExit();throw "timeout $prefix"}
            $timer.Stop()
            if($p.ExitCode){throw "$prefix $($stderr.Result)"}
            $p.Dispose()
            $map=@{}
            if($provider -eq 'v2'){
                foreach($row in Import-Csv -LiteralPath $file){$map.Add($row.signal,[double]$row.value)}
            }else{
                $data=[IO.File]::ReadAllLines($file)
                $a=[array]::IndexOf($data,'Variables:')
                $b=[array]::IndexOf($data,'Values:')
                if($a -lt 0 -or $b-$a -ne $n+1 -or $data.Count -lt $b+1+$n){throw 'invalid raw plot'}
                for($k=1;$k -le $n;$k++){
                    $id=($data[$a+$k].Trim() -split '\s+')[1]
                    $map.Add($id,[double]$data[$b+$k].Split("`t")[-1])
                }
            }
            $peak=0.0
            for($k=1;$k -le $n;$k++){
                $name="v($k)"
                if(!$map.ContainsKey($name)){throw "missing $name"}
                $peak=[math]::Max($peak,[math]::Abs($map[$name]-0.001*$k))
            }
            if(![double]::IsFinite($peak) -or $peak -gt 1e-6){throw "incorrect $prefix $peak V"}
            [pscustomobject]@{size=$n;trial=$trial;provider=$provider;ms=$timer.Elapsed.TotalMilliseconds;maxV=$peak} |
                Export-Csv -LiteralPath $log -Append
        }
    }
}
