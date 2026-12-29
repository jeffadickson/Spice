# ARCH-QUAL-049. Generated contact fixtures, separate from original-corpus counts.
param([Parameter(Mandatory)][string]$Corpus,[Parameter(Mandatory)][string]$Engine,
      [Parameter(Mandatory)][string]$Provider,[Parameter(Mandatory)][string]$Ngspice,
      [Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
foreach($dir in $Output,$Provider,"$Corpus/bsim3soidd","$PSScriptRoot/../scripts"){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
$root=Join-Path (Resolve-Path -LiteralPath $Output).Path 'dd-contact'
if(Test-Path -LiteralPath $root){throw 'Select fresh output'}
New-Item -ItemType Directory -Path $root|Out-Null
if(!(Test-Path -LiteralPath $root -PathType Container)){throw $root}
$card=[IO.File]::ReadAllText("$Corpus/bsim3soidd/nmosdd.mod")
$fields='RBODY = 0.0      RBSH = 0.0'
if(!$card.Contains($fields)){throw 'Unexpected DD model card'}
$variants=@{both='rbody=100 rbsh=1000';sheet='rbsh=1000';bulk='rbody=100'}
$deck=@"
DD charge and contact
vd d 0 1.5
vg g 0 pulse(1.2 1.201 20p 100p 100p 50p 400p)
ve e 0 0
vs s 0 0
vp p 0 0.3
m1 d g s e p n1 w=10u l=0.25u
.include contact.mod
.option gmin=1e-20
.tran 2p 300p
.end
"@
$saved=$env:SPICE_V2_SOI_OSDI_DIR
try {
    $env:SPICE_V2_SOI_OSDI_DIR=(Resolve-Path -LiteralPath $Provider).Path
    # Recheck both sides of the nominal bias on the same model.
    $biases=@{}
    foreach($bias in '0.25','0.26','0.27','0.28','0.35','0.4'){
        $key="contact-$bias"
        $variants[$key]=$variants.both
        $biases[$key]=$bias
    }
    foreach($kind in 'stock','fine'){
        $inputDir=Join-Path $root $kind
        New-Item -ItemType Directory -Path $inputDir|Out-Null
        if(!(Test-Path -LiteralPath $inputDir -PathType Container)){throw $inputDir}
        foreach($key in $variants.Keys){
            $text=$deck.Replace('contact.mod',"$key.mod")
            if($biases.ContainsKey($key)){$text=$text.Replace('p 0 0.3',"p 0 $($biases[$key])")}
            if($kind -eq 'fine'){$text=$text.Replace('.tran 2p 300p','.tran 2p 300p 0 0.5p')}
            [IO.File]::WriteAllText("$inputDir/$key.mod",$card.Replace($fields,$variants[$key]))
            [IO.File]::WriteAllText("$inputDir/$key.cir",$text+[Environment]::NewLine)
        }
        & "$PSScriptRoot/../scripts/Run-OriginalCorpus.ps1" -Corpus $inputDir -Engine $Engine -Output "$inputDir-run" -Ngspice $Ngspice|Out-Null
    }
    # Keep the stock manifest/hash check intact. Reuse its grid comparator
    # on exactly the same native samples against a separate TMAX refinement.
    $stock="$root/stock-run"
    . "$PSScriptRoot/../scripts/Compare-OriginalCorpus.ps1" -Run $stock -Reference $stock
    $rows=@(Import-Csv -LiteralPath "$stock/comparison.csv")
    if($rows.Count -ne $variants.Count -or @($rows|Where-Object result -ne 'agree 0/1870 missing=').Count){throw 'Stock failure'}
    $fine=@(Import-Csv -LiteralPath "$root/fine-run/runs.csv")
    if($fine.Count -ne $variants.Count -or @($fine|Where-Object oracle -ne '0').Count){throw 'Incomplete refined oracle'}
    foreach($key in $variants.Keys){
        $result=Compare-Grid "$stock/$key.cir.csv" "$root/fine-run/$key.cir.raw" $null
        if($result -ne 'agree 0/6798 missing='){throw "$key refined $result"}
        [pscustomobject]@{deck="$key refined";result=$result}
    }
    # ARCH-QUAL-051. Sweep P through the low-bias region from a valid
    # operating point. Compare identical analysis requests, then report
    # coarse-versus-refined interpolation separately (not a parity pass).
    $pulse=$deck.Replace('pulse(1.2 1.201 20p 100p 100p 50p 400p)','1.2').
        Replace('p 0 0.3','p 0 pulse(0.3 0.1 20p 100p 100p 50p 400p)').Replace('contact.mod','both.mod')
    $drives=Join-Path $root 'pulse'
    New-Item -ItemType Directory -Path $drives|Out-Null
    if(!(Test-Path -LiteralPath $drives -PathType Container)){throw $drives}
    Copy-Item -LiteralPath "$root/stock/both.mod" -Destination $drives
    $counts=[ordered]@{'2'=1870;'0.5'=6820;'0.125'=26620}
    foreach($step in $counts.Keys){
        [IO.File]::WriteAllText("$drives/$step.cir",$pulse.Replace('.tran 2p',".tran $($step)p")+[Environment]::NewLine)
    }
    $runs="$drives-run"
    & "$PSScriptRoot/../scripts/Run-OriginalCorpus.ps1" -Corpus $drives -Engine $Engine -Output $runs -Ngspice $Ngspice|Out-Null
    $matched=@(& "$PSScriptRoot/../scripts/Compare-OriginalCorpus.ps1" -Run $runs -Reference $runs)
    if($matched.Count -ne $counts.Count){throw 'Missing DD contact pulse analysis'}
    foreach($step in $counts.Keys){
        # Keep projected samples diagnostic. Only native grids qualify a pulse.
        if($step -eq '2'){
            & $Engine run "$drives/2.cir" --csv "$runs/dense.csv" --csv-subdivide 8 *> "$runs/dense.log"
            if($LASTEXITCODE){throw 'Pulse CSV projection failed'}
            # ARCH-QUAL-054. Use the unchanged coarse deck, with no
            # display projection. Count actual accepted steps separately.
            & $Engine run "$drives/2.cir" --soi-contact-lte --csv "$runs/contact.csv" --json "$runs/contact.json" *> "$runs/contact.log"
            if($LASTEXITCODE){throw 'Contact refinement failed'}
            $meta=(Get-Content -LiteralPath "$runs/contact.json" -Raw|ConvertFrom-Json).analyses[0]
            if(!$meta.soi_contact_lte -or $meta.rejected_steps -lt 1 -or $meta.samples -ne @(Import-Csv -LiteralPath "$runs/contact.csv").Count){
                throw 'Missing contact refinement evidence'
            }
        }
        $row=@($matched|Where-Object deck -eq "$step.cir")
        if($row.Count -ne 1 -or $row[0].result -ne "agree 0/$($counts[$step]) missing="){throw "Pulse failure at $step ps"}
        [pscustomobject]@{deck="pulse $step ps";result=$row[0].result}
        $contact=Compare-Grid "$runs/contact.csv" "$runs/$step.cir.raw" $null
        [pscustomobject]@{deck="contact LTE vs $step ps";result=$contact}
        if($step -ne '2'){
            $cross=Compare-Grid "$runs/2.cir.csv" "$runs/$step.cir.raw" $null
            [pscustomobject]@{deck="2 ps vs $step ps";result=$cross}
            # Check for improvement on the complete refined maps without
            # turning a smaller mismatch count into an agreement verdict.
            $pattern='^(?:agree|mismatch) (\d+)/'+$counts[$step]+' missing=$'
            if($cross -notmatch $pattern){throw 'Incomplete coarse comparison'}
            $misses=[int]$Matches[1]
            if($contact -notmatch $pattern -or [int]$Matches[1] -ge $misses){
                throw "No contact improvement at $step ps"
            }
            $dense=Compare-Grid "$runs/dense.csv" "$runs/$step.cir.raw" $null
            [pscustomobject]@{deck="dense vs $step ps";result=$dense}
        }
    }
    # ARCH-QUAL-050. Saturated DD contacts can drive a gmin-only
    # equilibrium beyond binary64 thermal resolution. Refuse both OP
    # and transient startup before publishing any analysis samples.
    foreach($bias in '0.1','0.24'){
        foreach($analysis in 'op','tran'){
            $base="$root/stock/reject-$bias-$analysis"
            $inputText=$deck.Replace('contact.mod','both.mod').Replace('p 0 0.3',"p 0 $bias")
            if($analysis -eq 'op'){
                $inputText=$inputText.Replace('pulse(1.2 1.201 20p 100p 100p 50p 400p)','1.2').Replace('.tran 2p 300p','.op')
            }
            [IO.File]::WriteAllText("$base.invalid",$inputText)
            & $Engine run "$base.invalid" --csv "$base.csv" --json "$base.json" *> "$base.log"
            if($LASTEXITCODE -ne 4 -or (Test-Path -LiteralPath "$base.csv") -or (Test-Path -LiteralPath "$base.json")){
                throw "Expected numerical failure before output at $bias V ($analysis)"
            }
            $message=Get-Content -LiteralPath "$base.log" -Raw
            if($message -notmatch 'largest KCL residual at v\(m1:Body\) = ([0-9.e+-]+) A'){
                throw "Missing body-current evidence at $bias V ($analysis)"
            }
            $amps=[double]::Parse($Matches[1],[cultureinfo]::InvariantCulture)
            $expected=if($bias -eq '0.1'){7.88e-7}else{3.70e-8}
            if(![double]::IsFinite($amps) -or [math]::Abs($amps-$expected) -gt 0.01*$expected){
                throw "Unexpected physical body residual $amps A"
            }
        }
    }
    foreach($bad in 'rbsh=-1','rbody=-1','rbsh=1 RBSH=0','rbody=1 RBODY=2','debug=-1'){
        $invalid=$deck.Replace('.include contact.mod',$card.Replace($fields,$bad))
        if($bad -eq 'debug=-1'){
            $invalid=$deck.Replace('.include contact.mod',$card.Replace($fields,$variants.both)).Replace('w=10u','w=10u debug=-1')
        }
        [IO.File]::WriteAllText("$root/invalid.cir",$invalid)
        & $Engine run "$root/invalid.cir" --csv "$root/invalid.csv" *> "$root/invalid.log"
        if($LASTEXITCODE -ne 3 -or (Test-Path -LiteralPath "$root/invalid.csv")){throw "Expected rejection $bad ($LASTEXITCODE)"}
    }
} finally {
    $env:SPICE_V2_SOI_OSDI_DIR=$saved
}
