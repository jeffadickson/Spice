# ARCH-QUAL-006. Measure four signed source currents per isolated MOS cell.
param([Parameter(Mandatory)][string]$Engine,[Parameter(Mandatory)][string]$Ngspice,
      [Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
foreach($tool in $Engine,$Ngspice){if(!(Test-Path -LiteralPath $tool -PathType Leaf)){throw $tool}}
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
$Engine=(Resolve-Path -LiteralPath $Engine).Path
$Ngspice=(Resolve-Path -LiteralPath $Ngspice).Path
$dir=Join-Path (Resolve-Path -LiteralPath $Output).Path ("cv-"+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $dir|Out-Null
if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
$dir
Get-FileHash -LiteralPath $Engine,$Ngspice|Export-Csv -LiteralPath "$dir/tools.csv"
function Number([string]$s){
    $v=[double]::Parse($s,[cultureinfo]::InvariantCulture)
    if(![double]::IsFinite($v)){throw "Nonfinite sample $s"}
    $v
}
$results=foreach($level in 49,54){
    $ox=if($level -eq 49){'tox'}else{'toxe'}
    foreach($mode in 'ac','tran'){
        $base="$dir/$level-$mode"
        $deck=@("CAPMOD zero $level $mode")
        $cells=if($mode -eq 'ac'){'acc','dep','linear','sat','equal','pinch','rev','off'}else{'sat'}
        foreach($cell in $cells){
            $gate=switch($cell){acc{-1.5} dep{0} default{0.9}}
            $d=if($cell -eq 'linear'){0.05}elseif($cell -eq 'rev'){0}else{1}
            $s=if($cell -eq 'rev'){1}else{0}
            $part=switch($cell){equal{0.5} pinch{1} off{-1} default{0}}
            $drive=if($mode -eq 'ac'){"$gate AC 1"}else{'PWL(0 0.8 10n 1.0)'}
            $deck+=@("Vd$cell d$cell 0 $d","Vs$cell s$cell 0 $s","Vg$cell g$cell 0 $drive","Vb$cell b$cell 0 -0.2",
                "M$cell d$cell g$cell s$cell b$cell n$cell W=2u L=0.18u",
                ".model n$cell nmos (level=$level $ox=4n vth0=0.4 capmod=0 xpart=$part cgso=1e-10 cgdo=3e-10 cgbo=0 cf=0)")
        }
        $deck+=if($mode -eq 'ac'){'.ac lin 3 1meg 3meg'}else{'.tran 50p 10n'}
        [IO.File]::WriteAllLines("$base.cir",($deck+'.end'))
        # ngspice may create b3v33check.log in its working directory.
        Push-Location -LiteralPath $dir
        try { & $Ngspice -n -D filetype=ascii -b -r "$base.raw" -o "$base.log" "$base.cir" > "$base.stdout" }
        finally { Pop-Location }
        if($LASTEXITCODE){throw "ngspice $base"}
        & $Engine run "$base.cir" --csv "$base.csv" --json "$base.json"
        if($LASTEXITCODE){throw "engine $base"}
        $raw=Get-Content -LiteralPath "$base.raw"
        $names=@{}
        $start=[array]::IndexOf($raw,'Values:')+1
        if($start -lt 2){throw 'No reference data'}
        foreach($line in $raw[0..($start-2)]){
            if($line -match '^\s*(\d+)\s+(\S+)\s+\S+'){$names[$Matches[2]]=[int]$Matches[1]}
        }
        $rows=@(Import-Csv -LiteralPath "$base.csv")
        $stride=$names.Count
        if($stride -ne (1+8*@($cells).Count) -or ($raw.Count-$start)%$stride -ne 0){throw 'Reference shape'}
        $n=($raw.Count-$start)/$stride
        if($mode -eq 'ac' -and ($n -ne 3 -or $rows.Count -ne 3)){throw 'AC axis'}
        if($mode -eq 'tran' -and ($n -lt 2 -or $rows.Count -lt 2)){throw 'Transient axis'}
        $k=0
        for($j=0;$j -lt $n;$j++){
            $offset=$start+$j*$stride
            $axis=Number (($raw[$offset].Trim() -split '\s+')[-1].Split(',')[0])
            if($mode -eq 'tran'){
                if($j -eq 0){
                    if($axis -ne 0 -or (Number $rows[0].time_s) -ne 0){throw 'Missing DC startup'}
                    $k=1
                }
                if($j -eq $n-1 -and [math]::Abs($axis-1e-8) -gt 1e-18){throw 'Missing stop time'}
                while($k -lt $rows.Count-1 -and [double]$rows[$k].time_s -lt $axis){$k++}
                if(!$k -or [double]$rows[$k].time_s -lt $axis-1e-18){throw 'Transient span'}
                $fraction=($axis-[double]$rows[$k-1].time_s)/([double]$rows[$k].time_s-[double]$rows[$k-1].time_s)
            }elseif([math]::Abs((Number $rows[$j].freq_hz)-$axis) -gt 1e-5){throw 'AC frequency'}
            foreach($cell in $cells){
                foreach($pin in 'd','g','s','b'){
                    $name="i(V$pin$cell)"
                    if(!$names.ContainsKey($name)){throw $name}
                    $sample=$raw[$offset+$names[$name]].Trim()
                    if($mode -eq 'ac'){
                        $expected=Number $sample.Split(',')[1]
                        $actual=Number $rows[$j]."${name}_im"
                    }else{
                        $expected=Number $sample
                        $left=Number $rows[$k-1].$name
                        $actual=$left+$fraction*((Number $rows[$k].$name)-$left)
                    }
                    $err=[math]::Abs($expected-$actual)
                    [pscustomobject]@{level=$level;mode=$mode;cell=$cell;pin=$pin;axis=$axis;expected=$expected;actual=$actual
                        error=$err;pass=($err -le 1e-12+1e-4*[math]::Abs($expected))}
                }
            }
        }
    }
}
$results|Export-Csv -LiteralPath "$dir/samples.csv"
$results|Group-Object level,mode|ForEach-Object {"$($_.Name) $($_.Count) comparisons, $(@($_.Group|Where-Object { !$_.pass }).Count) misses"}
if($results|Where-Object { !$_.pass }){throw 'Current comparison misses, inspect samples.csv'}
