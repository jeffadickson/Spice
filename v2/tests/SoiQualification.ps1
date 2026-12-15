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
        # Do not admit an unbound field, invalid dimension or host option override.
        foreach($bad in 'w=-1u','w=1u unknown_field=1','w=1u junction_gmin=1'){
            $base=Join-Path $inputDir "$family-$($bad.Length)"
            [IO.File]::WriteAllText("$base.invalid",$deck.Replace('w=10u',$bad))
            & $Engine run "$base.invalid" --json "$base.json" *> "$base.log"
            if($LASTEXITCODE -notin 3,4 -or (Test-Path -LiteralPath "$base.json")){throw "expected rejection $base ($LASTEXITCODE)"}
        }
    }
    $run=Join-Path $Output 'ac-results'
    & "$PSScriptRoot/../scripts/Run-OriginalCorpus.ps1" -Corpus $inputDir -Engine $Engine -Output $run -Ngspice $Ngspice|Out-Null
    $results=@(& "$PSScriptRoot/../scripts/Compare-OriginalCorpus.ps1" -Run $run -Reference $run)
    if($results.Count -ne 3){throw 'Incomplete AC suite'}
    foreach($row in $results){
        $expected=if($row.deck -eq 'fd.cir'){112}else{126}
        if($row.result -ne "agree 0/$expected missing="){throw "$($row.deck) $($row.result)"}
    }
    $results
} finally {
    $env:SPICE_V2_SOI_OSDI_DIR=$saved
}
