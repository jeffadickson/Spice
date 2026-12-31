# ARCH-QUAL-030. Independent circuits, shared device equations.
param([Parameter(Mandatory)][string]$Corpus,[Parameter(Mandatory)][string]$Engine,
    [Parameter(Mandatory)][string]$Provider,[Parameter(Mandatory)][string]$Ngspice,
    [Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
foreach($dir in $Corpus,$Provider,$Output){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
$Output=(Resolve-Path -LiteralPath $Output).Path
$Engine=(Resolve-Path -LiteralPath $Engine).Path
$saved=$env:SPICE_V2_SOI_OSDI_DIR
try {
    $env:SPICE_V2_SOI_OSDI_DIR=(Resolve-Path -LiteralPath $Provider).Path
    $inputDir=Join-Path $Output 'gate-ac'
    if(Test-Path -LiteralPath $inputDir){throw 'Choose fresh output'}
    New-Item -ItemType Directory -Path $inputDir|Out-Null
    if(!(Test-Path -LiteralPath $inputDir -PathType Container)){throw $inputDir}
    foreach($family in 'fd','dd','pd'){
        $source=Join-Path $Corpus "bsim3soi$family"
        if(!(Test-Path -LiteralPath $source -PathType Container)){throw $source}
        Copy-Item -LiteralPath "$source/nmos$family.mod" -Destination $inputDir
        $deck=@"
SOI gate AC
vd d 0 1.5
vg g 0 dc 1.2 ac 1
ve e 0 0
vs s 0 0
m1 d g s e n1 w=10u l=0.25u
.include nmos$family.mod
.option gmin=1e-25
.ac dec 1 1k 1g
.end
"@
        [IO.File]::WriteAllText("$inputDir/$family.cir",$deck+"`n")
        # ARCH-QUAL-076. The stock cards disable the width effect. Exercise
        # nonzero exponents and a second geometry against independent ngspice.
        $model=Get-Content -LiteralPath "$inputDir/nmos$family.mod" -Raw
        $width=$model.Replace('DVT0W = 0        DVT1W = 0 ','DVT0W = 0.15     DVT1W = 10000 ')
        if($width -eq $model){throw "Unexpected width parameters in $family"}
        [IO.File]::WriteAllText("$inputDir/width-$family.mod",$width)
        $variant=$deck.Replace("nmos$family.mod","width-$family.mod").Replace('w=10u l=0.25u','w=5u l=0.3u')
        [IO.File]::WriteAllText("$inputDir/width-$family.cir",$variant+"`n")
        # Unlike the diagnostic DEBUG=-1 ramps, these cards stamp
        # displacement currents. Include rise, plateau and falling edge.
        $active=$deck.Replace('dc 1.2 ac 1','pulse(1.2 1.201 20p 100p 100p 50p 400p)').
            Replace('gmin=1e-25','gmin=1e-20').Replace('.ac dec 1 1k 1g','.tran 2p 300p')
        [IO.File]::WriteAllText("$inputDir/charge-$family.cir",$active+"`n")
        # Do not admit an unbound field, invalid dimension or host option override.
        foreach($bad in 'w=-1u','w=1u unknown_field=1','w=1u junction_gmin=1'){
            $base=Join-Path $inputDir "$family-$($bad.Length)"
            [IO.File]::WriteAllText("$base.invalid",$deck.Replace('w=10u',$bad))
            & $Engine run "$base.invalid" --json "$base.json" *> "$base.log"
            if($LASTEXITCODE -notin 3,4 -or (Test-Path -LiteralPath "$base.json")){throw "expected rejection $base ($LASTEXITCODE)"}
        }
    }
    # Exercise all bias pairs, including the internal body and contact current.
    # The fifth node does not imply a physical P contact on the PD parser path.
    foreach($family in 'fd','dd','pd'){
        $file=Join-Path $Corpus "bsim3soi$family/t4.cir"
        Copy-Item -LiteralPath $file -Destination "$inputDir/body-$family.cir"
    }
    $run=Join-Path $Output 'ac-results'
    # This bounded suite asserts exact CSV comparison counts independently
    # of the optional Arrow provider. Full rings use the Arrow path.
    & "$PSScriptRoot/../scripts/Run-OriginalCorpus.ps1" -LegacyCsv -Corpus $inputDir -Engine $Engine -Output $run -Ngspice $Ngspice|Out-Null
    $results=@(& "$PSScriptRoot/../scripts/Compare-OriginalCorpus.ps1" -Run $run -Reference $run)
    if($results.Count -ne 12){throw 'Incomplete AC/body/charge suite'}
    foreach($row in $results){
        $expected=switch($row.deck){
            'fd.cir' {112}
            'width-fd.cir' {112}
            'charge-fd.cir' {1360}
            'charge-dd.cir' {1530}
            'charge-pd.cir' {1530}
            'body-pd.cir' {14949}
            'body-dd.cir' {13590}
            'body-fd.cir' {13590}
            default {126}
        }
        if($row.result -ne "agree 0/$expected missing="){throw "$($row.deck) $($row.result)"}
    }
    # Regression for a stalled t=0 solve. This checks completion and the
    # imposed gate pulse. Body waveform agreement is a separate corpus gate.
    $ramp=Join-Path $Corpus 'bsim3soidd/RampVg2.cir'
    $base=Join-Path $Output 'dd-ramp'
    & $Engine run $ramp --csv "$base.csv" --json "$base.json" *> "$base.log"
    if($LASTEXITCODE){throw "DD ramp failed ($LASTEXITCODE)"}
    $points=Import-Csv -LiteralPath "$base.csv"
    if($points.Count -lt 1001 -or $null -eq $points[0].'v(m1:Body)' -or
       [double]$points[0].time_s -ne 0 -or [math]::Abs([double]$points[-1].time_s-1e-9) -gt 1e-20 -or
       [math]::Abs(($points | Measure-Object -Property 'v(g)' -Maximum).Maximum-2) -gt 1e-8){
        throw 'Incomplete DD ramp'
    }
    $results
} finally {
    $env:SPICE_V2_SOI_OSDI_DIR=$saved
}
