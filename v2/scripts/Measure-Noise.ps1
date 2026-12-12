# ARCH-QUAL-013. Compare spectra independently of the two integrators.
param([Parameter(Mandatory)][string]$Engine,[Parameter(Mandatory)][string]$Ngspice,
      [Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
foreach($tool in $Engine,$Ngspice){
    if(!(Test-Path -LiteralPath $tool -PathType Leaf)){throw $tool}
}
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
$dir=Join-Path (Resolve-Path -LiteralPath $Output).Path ("noise-"+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $dir|Out-Null
if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
$dir
Get-FileHash -LiteralPath $Engine,$Ngspice|Export-Csv -LiteralPath "$dir/tools.csv"
function Read-Number([string]$Line){
    $value=[double]::Parse(($Line.Trim() -split '\s+')[-1],[cultureinfo]::InvariantCulture)
    if(![double]::IsFinite($value) -or $value -le 0){throw "Invalid RC sample $Line"}
    $value
}
$summary=foreach($density in 20,200){
    foreach($id in 'V1','I1'){
        $base="$dir/$id-$density"
        $src,$unit,$kind=if($id -eq 'V1'){@("V1 in 0 dc 0 ac 1`nR1 in out 1k",'v','voltage')}else{@("I1 0 out dc 0 ac 1`nR1 out 0 1k",'a','current')}
        [IO.File]::WriteAllText("$base.cir","Noise $id`n$src`nC1 out 0 1n`n.noise v(out) $id dec $density 100 100meg`n.end`n")
        & $Engine run "$base.cir" --csv "$base.csv" --json "$base.json"
        if($LASTEXITCODE){throw "$base engine"}
        & $Ngspice -n -D filetype=ascii -b -r "$base.raw" -o "$base.log" "$base.cir" > "$base.stdout"
        if($LASTEXITCODE){throw "$base ngspice"}
        $rows=@(Import-Csv -LiteralPath "$base.csv")
        $result=(Get-Content -LiteralPath "$base.json" -Raw|ConvertFrom-Json).analyses[0]
        $raw=Get-Content -LiteralPath "$base.raw"
        $start=[array]::IndexOf($raw,'Values:')+1
        $n=6*$density+1
        if($start -lt 5 -or $raw[$start-3] -notmatch 'onoise_spectrum\s+voltage-density' -or
            $raw[$start-2] -notmatch "inoise_spectrum\s+$kind-density" -or
            $raw[$start-6].Trim() -notmatch "^No. Points:\s+$n$" -or $rows.Count -ne $n -or
            $result.points -ne $n -or $raw[-3] -ne 'Values:'){throw "$base plot mismatch"}
        $peak=0.0
        $inputColumn="inoise_${unit}_per_sqrt_hz"
        for($i=0;$i -lt $n;$i++){
            $j=$start+3*$i
            $f=Read-Number $raw[$j]
            if([math]::Abs((Read-Number $rows[$i].freq_hz)/$f-1) -gt 1e-10){throw "$base frequency $i"}
            $peak=[math]::Max($peak,[math]::Abs((Read-Number $rows[$i].onoise_v_per_sqrt_hz)/(Read-Number $raw[$j+1])-1))
            $peak=[math]::Max($peak,[math]::Abs((Read-Number $rows[$i].$inputColumn)/(Read-Number $raw[$j+2])-1))
        }
        if($peak -gt 1e-5){throw "$base spectral error $peak"}
        [pscustomobject]@{source=$id;bins=$n;maxRelative=$peak;outputRms=$result.onoise_rms;ngOutputRms=Read-Number $raw[-2]
            inputRms=$result.inoise_rms;ngInputRms=Read-Number $raw[-1];deckSHA256=(Get-FileHash -LiteralPath "$base.cir").Hash}
    }
}
$summary|Export-Csv -LiteralPath "$dir/results.csv"
$summary|ConvertTo-Csv
