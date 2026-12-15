# Run only a reviewed, trusted checkout. ngspice executes embedded control scripts.
param([Parameter(Mandatory)][string]$Corpus,[Parameter(Mandatory)][string]$Engine,
      [Parameter(Mandatory)][string]$Output,[string]$Ngspice)
$ErrorActionPreference='Stop'
if(!(Test-Path -LiteralPath $Corpus -PathType Container)){throw $Corpus}
if(!(Test-Path -LiteralPath (Split-Path $Output) -PathType Container) -or (Test-Path -LiteralPath $Output)){throw $Output}
foreach($exe in @($Engine,$Ngspice)){if($exe -and !(Test-Path -LiteralPath $exe -PathType Leaf)){throw $exe}}
$Corpus=(Resolve-Path -LiteralPath $Corpus).Path
New-Item -ItemType Directory -Path $Output|Out-Null
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
$files=Get-ChildItem -LiteralPath $Corpus -File -Recurse -Filter '*.cir' | Sort-Object FullName
$rows=$files | ForEach-Object -ThrottleLimit 2 -Parallel {
    $ErrorActionPreference='Stop'
    $deck=$_.FullName
    $rel=[IO.Path]::GetRelativePath($using:Corpus,$deck)
    $base=Join-Path $using:Output ($rel -replace '[\\/]','__')
    $oracle=$using:Ngspice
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
            $timeout=!$p.WaitForExit(30000)
            if($timeout){$p.Kill($true);$p.WaitForExit()}
            [IO.File]::WriteAllText("$base.$tag.log",$stderr.Result+$stdout.Result)
            if($timeout){return 'timeout'}
            return $p.ExitCode
        }finally{$p.Dispose()}
    }
    $exit=Invoke-Bounded $using:Engine @('run',$deck,'--json',"$base.json",'--csv',"$base.csv") 'cli'
    if($exit -eq 3 -and (Select-String -LiteralPath "$base.cli.log" 'CSV requires one analysis|selected analysis has no CSV representation' -Quiet)){
        $exit=Invoke-Bounded $using:Engine @('run',$deck,'--json',"$base.json") 'multi'
    }
    $ref=if($oracle){Invoke-Bounded $oracle @('-n','-b','-r',"$base.raw",'-o',"$base.ng.log",$deck) 'oracle'}
    [pscustomobject]@{deck=$rel;sha256=(Get-FileHash -LiteralPath $deck).Hash;exit=$exit;oracle=$ref}
}
if($rows.Count -ne $files.Count){throw 'Incomplete run'}
$rows|Sort-Object deck|Export-Csv -LiteralPath "$Output/runs.csv"
$rows|Group-Object exit|Select-Object Count,Name
