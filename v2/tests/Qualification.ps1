# ARCH-QUAL-001..008. Exercise the public CLI in an isolated output directory.
param([Parameter(Mandatory)][string]$Engine,[Parameter(Mandatory)][string]$Output)
$ErrorActionPreference='Stop'
if(!(Test-Path -LiteralPath $Engine -PathType Leaf)){throw $Engine}
$Engine=(Resolve-Path -LiteralPath $Engine).Path
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
$Output=Join-Path (Resolve-Path -LiteralPath $Output).Path ("qualification-"+[guid]::NewGuid().ToString('N'))
if(Test-Path -LiteralPath $Output){throw $Output}
New-Item -ItemType Directory -Path $Output | Out-Null
if(!(Test-Path -LiteralPath $Output -PathType Container)){throw $Output}
$script:count=0
function Assert-Condition($Condition,$Reason){
    if(!$Condition){throw $Reason}
    $script:count++
}
function Invoke-Deck([string]$Id,[string]$Body,[bool]$Reject=$false,[int]$ExpectedExit=3){
    $base=Join-Path $Output $Id
    if(Test-Path -LiteralPath "$base.cir"){throw "Use fresh output: $base"}
    [IO.File]::WriteAllText("$base.cir","Qualification $Id`n$Body`n.end`n")
    & $Engine run "$base.cir" --json "$base.json" --csv "$base.csv" > "$base.out" 2> "$base.err"
    if($Reject){
        Assert-Condition ($LASTEXITCODE -eq $ExpectedExit -and !(Test-Path -LiteralPath "$base.csv")) "$Id must reject without publishing"
        return
    }
    Assert-Condition ($LASTEXITCODE -eq 0) "$Id failed: $(Get-Content -LiteralPath "$base.err")"
    Import-Csv -LiteralPath "$base.csv"
}
# ARCH-QUAL-058. Source functions must retain SI suffixes, parameter
# substitution and time dependence, including discontinuity boundaries.
$waveBody=@'
.param high=2
B1 a 0 v={spice_pulse(0,high,0,1u,1u,1u,4u)}
B2 b 0 v={spice_sin(1,2,250k,0,0)}
B3 c 0 v={spice_exp(0,1,0,1u,2u,1u)}
B4 d 0 v={spice_sffm(0,1,250k,0.5,125k)}
.tran 0.1u 4u
.options timeint method=7
'@
$signals=@(Invoke-Deck 'time-functions' $waveBody)
Assert-Condition ($signals.Count -ge 41) 'incomplete waveform grid'
foreach($row in $signals){
    $t=[double]$row.time_s*1e6
    $pulse=2*[math]::Max(0.0,[math]::Min(1.0,[math]::Min($t,3-$t)))
    $phi=[math]::PI*$t/2
    $exp=1-[math]::Exp(-$t)
    if($t -gt 2){$exp-=1-[math]::Exp(2-$t)}
    Assert-Condition ([math]::Abs([double]$row.'v(a)'-$pulse) -lt 1e-9 -and
        [math]::Abs([double]$row.'v(b)'-(1+2*[math]::Sin($phi))) -lt 1e-9 -and
        [math]::Abs([double]$row.'v(c)'-$exp) -lt 1e-9 -and
        [math]::Abs([double]$row.'v(d)'-[math]::Sin($phi+0.5*[math]::Sin($phi/2))) -lt 1e-9) 'source identity'
}
Invoke-Deck 'bad-wave-arity' $waveBody.Replace('0,high,0','high,0') $true
Invoke-Deck 'bad-wave-freq' $waveBody.Replace('250k','-250k') $true
Invoke-Deck 'bad-method' $waveBody.Replace('method=7','method=77') $true
foreach($limit in '0','5','20000001','4x','100'){
    $base7=Join-Path $Output "limit-$limit"
    & $Engine run "$Output/time-functions.cir" --max-transient-steps $limit --csv "$base7.csv" *> "$base7.log"
    $expected=if($limit -eq '5'){4}elseif($limit -eq '100'){0}else{2}
    Assert-Condition ($LASTEXITCODE -eq $expected -and (Test-Path -LiteralPath "$base7.csv") -eq ($expected -eq 0)) 'step budget'
}
$short=@(Invoke-Deck 'exact-short' "V1 a 0 0`nR1 a b 0`nR2 b 0 1k`n.dc V1 0 5 1")
Assert-Condition ($short.Count -eq 6 -and [double]$short[-1].'v(b)' -eq 5 -and
    [math]::Abs([double]$short[-1].'i(R1)'-0.005) -lt 1e-14) 'short constraint'
Invoke-Deck 'omitted-r' "V1 a 0 1`nR1 a b 1k`nR2 b 0`n.dc V1 1 1 1" $true
foreach($mode in 'ngspice','xyce'){
    & $Engine run "$Output/omitted-r.cir" --dialect $mode --csv "$Output/$mode.csv" *> "$Output/$mode.log"
    $want=if($mode -eq 'ngspice'){1.0}else{0.5}
    Assert-Condition ($LASTEXITCODE -eq 0 -and [double](Import-Csv "$Output/$mode.csv").'v(b)' -eq $want -and
        (Select-String -LiteralPath "$Output/$mode.log" -Pattern 'warning: R2' -Quiet)) 'dialect warning'
}
# beta(T)=1m + (T/100)^2 m. Compare with an independently evaluated card.
$jf="V1 d 0 0`nJ1 d 0 0 jm TEMP=50`n.dc V1 1 2 1`n"
$cards=".model jm NJF(TEMPMODEL=QUADRATIC TNOM=0 BETA=1m)`n.model jm NJF(TEMPMODEL=QUADRATIC TNOM=100 BETA=2m)`n.model jm NJF(TEMPMODEL=QUADRATIC TNOM=200 BETA=5m)"
$curve=@(Invoke-Deck 'quadratic' ($jf+$cards))
$control=@(Invoke-Deck 'temperature-control' ($jf+'.model jm NJF(TNOM=50 BETA=1.25m)'))
Assert-Condition ($curve.Count -eq 2 -and [math]::Abs([double]$curve[0].'i(V1)'-[double]$control[0].'i(V1)') -lt 1e-12) 'quadratic interpolation'
Invoke-Deck 'duplicate-knot' ($jf+$cards.Replace('TNOM=200','TNOM=100')) $true
Invoke-Deck 'missing-temperature' ($jf.Replace(' TEMP=50','')+$cards) $true

# Exercise streaming comparison without large fixtures. Both endpoints
# must exist and the interpolated midpoint must meet the normal tolerance.
if (!('Spice.Qualification.TransientGrid' -as [type])) {
    Add-Type -Path (Join-Path $PSScriptRoot '../scripts/TransientGrid.cs')
}
$nativeGrid=Join-Path $Output 'linear.csv'
$rawGrid=Join-Path $Output 'linear.raw'
$linear="time_s,v(a),i(V1)`n0,0,0`n1,1,-0.001"
$reference=@'
Title: grid
Date: test
Command: test
Plotname: Transient Analysis
Flags: real
No. Variables: 3
No. Points: 3
Variables:
0 time time
1 i(v1) current
2 v(a) voltage
Values:
0 0
0
0
1 0.5
-0.0005
0.5
2 1
-0.001
1
'@
[IO.File]::WriteAllText($nativeGrid,$linear)
[IO.File]::WriteAllText($rawGrid,$reference)
Assert-Condition ([Spice.Qualification.TransientGrid]::Compare($nativeGrid,$rawGrid) -eq 'agree 0/6') 'stream map'
[IO.File]::WriteAllText($rawGrid,$reference.Replace('-0.0005','-0.0006'))
Assert-Condition ([Spice.Qualification.TransientGrid]::Compare($nativeGrid,$rawGrid) -eq 'mismatch 1/6') 'stream mismatch'
foreach($invalid in $reference.Replace('2 v(a)','2 v(x)'),$reference.Replace('1 0.5','1 0'),$reference.TrimEnd().Substring(0,$reference.TrimEnd().Length-1),$reference.Replace('-0.001','NaN')){
    [IO.File]::WriteAllText($rawGrid,$invalid)
    $caught=$false
    try{[void][Spice.Qualification.TransientGrid]::Compare($nativeGrid,$rawGrid)}catch{$caught=$true}
    Assert-Condition $caught 'stream must reject malformed or missing data'
}

# ARCH-QUAL-057. Independent area and perimeter, including a separate NS
# and the default shared exponent. The voltage clamp makes dI/dV observable.
foreach($edgeCase in @(@('shared','',1.2),@('distinct','NS=0.8',0.8),@('unit','NS=1',1.0))){
    $id,$card,$ns=$edgeCase
    $body="V1 p 0 0.4 AC 1`nD1 p 0 dm AREA=2 PJ=0.5 M=3`n.model dm D(IS=1e-13 N=1.2 JSW=2e-13 $card)"
    $dc=@(Invoke-Deck "edge-$id" "$body`n.dc V1 0.35 0.45 0.05")
    $ac=@(Invoke-Deck "edge-ac-$id" "$body`n.ac lin 2 1 2")
    Assert-Condition ($dc.Count -eq 3 -and $ac.Count -eq 2) 'missing edge sweep'
    $thermal=8.617333262e-5*300.15
    foreach($row in $dc){
        $v=[double]$row.sweep
        $want=6e-13*([math]::Exp($v/(1.2*$thermal))-1)+3e-13*([math]::Exp($v/($ns*$thermal))-1)
        Assert-Condition ($null -ne $row.'i(V1)' -and [math]::Abs([double]$row.'i(V1)'+$want) -lt 2e-11) 'edge DC scaling'
    }
    $g=6e-13*[math]::Exp(0.4/(1.2*$thermal))/(1.2*$thermal)+3e-13*[math]::Exp(0.4/($ns*$thermal))/($ns*$thermal)
    Assert-Condition ([math]::Abs([double]$ac[0].'i(V1)_re'+$g) -lt 2e-10) 'edge AC derivative'
}
foreach($bad in 'NS=0','JSW=-1'){
    Invoke-Deck "invalid-$bad" "V1 p 0 0`nD1 p 0 dm`n.model dm D($bad)`n.op" $true
}
Invoke-Deck 'invalid-pj' "V1 p 0 0`nD1 p 0 dm PJ=-1`n.model dm D(IS=1e-14)`n.op" $true
# At the breakdown voltage the bottom supplies two thirds of IBV.
$reverse=@(Invoke-Deck 'edge-bv' "V1 p 0 0`nD1 p 0 dm PJ=0.5`n.model dm D(IS=1e-15 JSW=1e-15 BV=15 NBV=0.3 IBV=1m)`n.dc V1 -15 -14 1")
Assert-Condition ($reverse.Count -eq 2 -and [math]::Abs([double]$reverse[0].'i(V1)'-2e-3/3) -lt 3e-11) 'edge avalanche share'
# With the emitter and base clamped, the collector admittance is If/VAF.
$early=@(Invoke-Deck 'early-slope' "Vc c 0 5 AC 1`nVb b 0 0.65`nQ1 c b 0 qm`n.model qm NPN(IS=1e-14 VAF=50 BF=100)`n.ac lin 2 1 2")
$go=1e-14*[math]::Exp(0.65/$thermal)/50
Assert-Condition ($early.Count -eq 2 -and [math]::Abs([double]$early[0].'i(Vc)_re'+$go) -lt 1e-11) 'Early derivative'

# ARCH-QUAL-056. A negative delay advances both phase and damping.
# Check a voltage source and the dual current drive independently of ngspice.
foreach($kind in 'V','I'){
    $source=if($kind -eq 'V'){'V1 out 0'}else{'I1 0 out'}
    $trace=@(Invoke-Deck "advanced-$kind" "$source SIN(0 2 100k -2.5u 1e4)`nR1 out 0 1`n.tran 1u 10u")
    Assert-Condition ($trace.Count -eq 59 -and [double]$trace[0].time_s -eq 0 -and
        [math]::Abs([double]$trace[-1].time_s-1e-5) -lt 1e-16) 'coarse sine grid'
    $prior=-1.0
    foreach($row in $trace){
        $t=[double]$row.time_s
        $want=2*[math]::Cos(2*[math]::PI*1e5*$t)*[math]::Exp(-1e4*($t+2.5e-6))
        Assert-Condition ($t -gt $prior -and $null -ne $row.'v(out)' -and
            [math]::Abs([double]$row.'v(out)'-$want) -lt 1e-11) 'signed delay, damping or time order'
        $prior=$t
    }
}
$explicit=@(Invoke-Deck 'sine-explicit' "V1 out 0 SIN(0 1 100k -1u)`nR1 out 0 1`n.tran 1u 10u 0 0.5u")
Assert-Condition ($explicit.Count -eq 21) 'explicit TMAX overridden'
Invoke-Deck 'bad-sine-frequency' "V1 out 0 SIN(0 1 -1k -1u)`nR1 out 0 1`n.tran 1u 10u" $true
Invoke-Deck 'bad-pulse-delay' "V1 out 0 PULSE(0 1 -1u 1u 1u 1u 10u)`nR1 out 0 1`n.tran 1u 10u" $true

# ARCH-QUAL-052. CSV projection must not add solver steps, change accepted
# history or smooth through the corners of the prescribed voltage ramp.
$ramp=Join-Path $Output 'projection'
$accepted=@(Invoke-Deck 'projection' "V1 in 0 pulse(0 1 1n 2n 2n 1n 10n)`nR1 in 0 1k`n.tran 0.5n 7n")
& $Engine run "$ramp.cir" --csv "$ramp-dense.csv" --csv-subdivide 4 --json "$ramp-dense.json" *> "$ramp-dense.log"
Assert-Condition ($LASTEXITCODE -eq 0) 'CSV projection failed'
$projected=@(Import-Csv -LiteralPath "$ramp-dense.csv")
$metadata=(Get-Content -LiteralPath "$ramp-dense.json" -Raw|ConvertFrom-Json).analyses[0]
Assert-Condition ($projected.Count -eq 4*($accepted.Count-1)+1 -and $metadata.samples -eq $accepted.Count -and
    $metadata.csv_subdivisions -eq 4) 'projection confused output samples and accepted steps'
for($j=0;$j -lt $projected.Count;$j++){
    $t=1e9*[double]$projected[$j].time_s
    $v=[double]$projected[$j].'v(in)'
    $expected=[math]::Clamp(($t-1)/2,0.0,1.0)-[math]::Clamp(($t-4)/2,0.0,1.0)
    Assert-Condition ([math]::Abs($expected-$v) -lt 1e-10) 'projection crossed a ramp corner'
    if($j%4 -eq 0){
        Assert-Condition ([math]::Abs($t-1e9*[double]$accepted[$j/4].time_s) -lt 1e-11) 'lost original knot'
    }
}
foreach($bad in '0','1','33','2.5','-2','4x','4294967296'){
    & $Engine run "$ramp.cir" --csv "$ramp-bad.csv" --csv-subdivide $bad *> "$ramp-bad.log"
    Assert-Condition ($LASTEXITCODE -eq 2 -and !(Test-Path -LiteralPath "$ramp-bad.csv")) 'invalid subdivision accepted'
}
# ARCH-QUAL-026. Two instances use a local model and definition. A subsequent
# top-level instance must still see the original 3k and 4k resistances.
$scoped=@'
.model local r r=4k
.subckt cell p
R1 p 0 3k
.ends
.subckt parent a b
.model local r r=1k
.subckt cell p
R1 p 0 2k
.ends
X1 a cell
R1 b 0 local
.ends
I1 0 a 1m
I2 0 b 1m
I3 0 c 1m
I4 0 d 1m
X1 a b parent
X2 c cell
R1 d 0 local
.op
'@
$observed=@{}
foreach($p in Invoke-Deck 'scope-restore' $scoped){$observed.Add($p.signal,[double]$p.value)}
foreach($pair in @{a=2;b=1;c=3;d=4}.GetEnumerator()){
    $label="v($($pair.Key))"
    Assert-Condition ($observed.ContainsKey($label) -and [math]::Abs($observed[$label]-$pair.Value) -lt 1e-10) "shadowing $label"
}
[IO.File]::WriteAllText("$Output/nested.lib",@'
.lib outer
.subckt outercell p
.lib 'nested.lib' inner
Xload p load
.ends
.endl outer
.lib inner
.subckt load p
R1 p 0 2k
.ends
.endl inner
'@)
$nested=@(Invoke-Deck 'nested-library' "I1 0 p 1m`n.lib 'nested.lib' outer`nX1 p outercell`n.op")
Assert-Condition ($nested.Count -eq 1 -and [math]::Abs([double]$nested[0].value-2) -lt 1e-10) 'nested library inclusion'
Invoke-Deck 'missing-section' "I1 0 p 1m`n.lib 'nested.lib' absent`nX1 p outercell`n.op" $true
# ARCH-QUAL-025. The CLI consumes checks only after the requested plot.
$fixture="V1 n10 0 2`nV2 n11 0 3`nR1 n10 0 1k"
$program=@'
.control
define mismatch(a,b,t) abs(a-b)>t
op
let total = 0
let indices = 10 + vector(2)
foreach n $&indices
  set node = "n{$n}"
  if mismatch(v($node), total + 2, 1e-10)
    quit 1
  else
    let total = total + 1
  end
end
if total = 2
  echo "checked $&total"
  quit 0
end
quit 1
.endc
'@
$points=@(Invoke-Deck 'control-loop' "$fixture`n$program")
$report=Get-Content -LiteralPath "$Output/control-loop.json" -Raw|ConvertFrom-Json
Assert-Condition ($points.Count -eq 4 -and $report.control_scalars.total -eq 2) 'control loop and branch'
$zero=@(Invoke-Deck 'control-zero' "V1 a 0 dc 0 ac 1`nR1 a b 1k`nR2 b 0 1k`n.control`nac lin 1 0 0`nlet err=abs(v(b)-0.5)`nif err > 1e-12`nquit 1`nend`n.endc")
Assert-Condition ($zero.Count -eq 1 -and [double]$zero[0].'v(b)_re' -eq 0.5) 'real zero-frequency plot'
Invoke-Deck 'control-nesting' "$fixture`n.control`nop`nif 0`nquit 1`n.endc" $true
Invoke-Deck 'control-multi' "$fixture`n.control`nop`nlet x=1`nop`n.endc" $true
Invoke-Deck 'control-log-zero' "$fixture`n.ac dec 1 0 1" $true
$badChecks=@('let bad = v(absent)','let bad = vector(4097)','let bad = 1/0','quit 1','let bad = missing(1)',"define fn(a,b) a+b`nlet bad=fn(1)")
foreach($i in 0..($badChecks.Count-1)){
    $target=Join-Path $Output "invalid-check-$i"
    [IO.File]::WriteAllText("$target.cir","Bad control`n$fixture`n.control`nop`n$($badChecks[$i])`n.endc`n.end")
    & $Engine run "$target.cir" --json "$target.json" --csv "$target.csv" *> "$target.log"
    Assert-Condition ($LASTEXITCODE -eq 1 -and !(Test-Path -LiteralPath "$target.json") -and !(Test-Path -LiteralPath "$target.csv")) "failed control published result $i"
}
# ARCH-QUAL-027. Validate plot lifetime and failure atomicity through JSON.
$multi="Control boundaries`nV1 a 0 dc 2 ac 3`nR1 a 0 1k`n.control`nop`nlet bias=v(a)`nac lin 2 1 2`ncompose expected values 3 3`nlet delta=vecmax(abs(v(a)-expected))`nlet r=@R1[resistance]`n.endc`n.end"
foreach($test in 'valid','early','shape','unknown','ambiguous','stale'){
    $case=switch($test){
        early {$multi.Replace('let bias=v(a)','quit 0')}
        shape {$multi.Replace('values 3 3','values 3 3 3')}
        unknown {$multi.Replace('resistance','missing')}
        ambiguous {$multi.Replace('let delta=vecmax(abs(v(a)-expected))',"if v(a)`nquit 0`nend")}
        stale {$multi.Replace('ac lin 2 1 2','dc temp 10 20 10')}
        default {$multi}
    }
    $base="$Output/plots-$test"
    [IO.File]::WriteAllText("$base.cir",$case)
    & $Engine run "$base.cir" --json "$base.json" *> "$base.log"
    if($test -ne 'valid'){
        Assert-Condition ($LASTEXITCODE -ne 0 -and !(Test-Path -LiteralPath "$base.json")) "published $test"
        continue
    }
    Assert-Condition ($LASTEXITCODE -eq 0) "multi plot failed $base"
    $doc=Get-Content -LiteralPath "$base.json" -Raw|ConvertFrom-Json
    Assert-Condition ($doc.control_plots.Count -eq 2 -and $doc.control_scalars.bias -eq 2 -and $doc.control_scalars.delta -eq 0 -and $doc.control_scalars.r -eq 1000 -and ($doc.control_plots[1].frequency -join ',') -eq '1,2') 'plot binding'
}
# Branch vectors must retain passive sign convention and redirection stays in memory.
$branch="V1 a 0 2`nR1 a 0 1k`n.control`nop`nlet z=-2/v1#branch`nprint z > report.txt`nif abs(z-1000)>1e-8`nquit 1`nend`n.endc"
$null=Invoke-Deck 'branch-current' $branch
Invoke-Deck 'branch-unknown' ($branch.Replace('v1#','v2#')) $true 1
Invoke-Deck 'branch-path' ($branch.Replace('report.txt','../report.txt')) $true 1
Invoke-Deck 'broken-equality' "V1 a 0 2`n.if (1 === 1)`nR1 a 0 1k`n.endif`n.op" $true
$reduce="compose vals values 1 4 -5`necho `$&vals`nif vecmax(abs(vals)) > 4 and vecmin(vals) eq -5`nquit 0`nend`nquit 1"
$check=@(Invoke-Deck 'reduce-in-if' "$fixture`n.control`nop`n$reduce`n.endc")
Assert-Condition ($check.Count -eq 4) 'vector reduction in predicate'
# Both evaluator paths must select the even neighbour, independently of sign.
$ties="V1 a 0 2.5`nV2 b 0 'nint(-2.5)'`nB1 c 0 V=nint(v(a))`nB2 d 0 V=nint(-v(a))`n.control`nop`nif v(c) ne 2 or v(d) ne -2 or v(b) ne -2 or nint(1.5) ne 2 or nint(-0.5) ne 0 or round(2.5) ne 3`nquit 1`nend`n.endc"
$tieRows=@(Invoke-Deck 'nearest-even' $ties)
Assert-Condition ($tieRows.Count -ge 4) 'nint ties and distinct round'
$attributes="V1 a 0 2`nC1 a 0 3p`nL1 b 0 2m`nR1 a b 1k`n.model dm D(is=7f)`nD1 0 a dm`n.control`nop`nlet cap=@c1[capacitance]`nlet ind=@l1[inductance]`nlet saturation=@dm[is]`n.endc"
$null=Invoke-Deck 'read-attributes' $attributes
$attrs=(Get-Content -LiteralPath "$Output/read-attributes.json" -Raw|ConvertFrom-Json).control_scalars
Assert-Condition ([math]::Abs($attrs.cap/3e-12-1) -lt 1e-12 -and [math]::Abs($attrs.ind/2e-3-1) -lt 1e-12 -and [math]::Abs($attrs.saturation/7e-15-1) -lt 1e-12) 'SI parameter values'
# ARCH-QUAL-028. Unit overdrive gives a 1 V knee and 2 mA saturation.
$mos="Vd d 0 0`nVg g 0 2`nM1 d g 0 0 nch L=1u W=2u`n.model nch NMOS(level=6 VTO=1 PHI=0.6 GAMMA=0 KC=1m KV=1 NC=1.5 NV=1.25 LAMBDA0=0.1)`n.dc Vd 0 2 0.5"
$curve=@(Invoke-Deck 'level6' $mos)
Assert-Condition ($curve.Count -eq 5) 'MOS6 sweep size'
$expected=0,0.001575,0.0022,0.0023,0.0024
foreach($i in 0..4){
    Assert-Condition ($null -ne $curve[$i].'i(Vd)' -and [math]::Abs([double]$curve[$i].'i(Vd)' + $expected[$i]) -lt 1e-10) "MOS6 current $i"
}
Invoke-Deck 'level6-bad' ($mos.Replace('KV=1','KV=0')) $true
# ARCH-QUAL-031. A gate swing wholly in saturation sees 2/3 of oxide
# capacitance. Remove overlap explicitly to isolate the intrinsic term.
$gate="Vg g 0 DC 2 AC 1 PWL(0 2 1n 2.1)`nVd d 0 3`nM1 d g 0 0 nch w=10u l=1u`n.model nch nmos(level=6 vto=1 gamma=0 phi=0.6 tox=10n kc=1m kv=1 nc=1.5 nv=1.25 cgso=0 cgdo=0 cgbo=0)"
$cg=2.0/3*3.9*8.8541878128e-12*10e-6*1e-6/10e-9
$acPoint=@(Invoke-Deck 'meyer-ac' "$gate`n.ac lin 1 1meg 1meg")
Assert-Condition ($acPoint.Count -eq 1 -and [math]::Abs([double]$acPoint[0].'i(Vg)_im'/(-2*[math]::PI*1e6*$cg)-1) -lt 1e-8) 'Meyer susceptance'
$gateTime=@(Invoke-Deck 'meyer-ramp' "$gate`n.tran 100p 1n")
Assert-Condition ($gateTime.Count -ge 11) 'Meyer ramp length'
foreach($point in $gateTime|Select-Object -Skip 1){
    Assert-Condition ([math]::Abs([double]$point.'i(Vg)'/(-1e8*$cg)-1) -lt 1e-7) 'Meyer ramp displacement current'
}
# A coarse ramp must be subdivided before committing path-dependent charge.
$fast=@(Invoke-Deck 'meyer-fast' "$($gate.Replace('1n 2.1','1n 3'))`n.tran 500p 1n")
for($i=1;$i -lt $fast.Count;$i++){
    $swing=[double]$fast[$i].'v(g)' - [double]$fast[$i-1].'v(g)'
    Assert-Condition ($swing -gt 0 -and $swing -le 0.10000001) 'Meyer voltage resolution'
    Assert-Condition ([math]::Abs([double]$fast[$i].'i(Vg)'/(-1e9*$cg)-1) -lt 1e-6) 'Meyer retry current'
}
Assert-Condition ([math]::Abs([double]$fast[-1].'v(g)'-3) -lt 1e-9) 'Meyer ramp completed'
# ARCH-QUAL-030. The deck cannot choose a trusted host directory.
$savedSoi=$env:SPICE_V2_SOI_OSDI_DIR
try {
    $env:SPICE_V2_SOI_OSDI_DIR=$null
    Invoke-Deck 'no-soi-provider' ($mos.Replace('level=6','level=55')) $true
    $env:SPICE_V2_SOI_OSDI_DIR='relative'
    Invoke-Deck 'relative-soi-provider' ($mos.Replace('level=6','level=57')) $true
}finally{$env:SPICE_V2_SOI_OSDI_DIR=$savedSoi}
# ARCH-QUAL-023. Multiplicity applies once, including the constant term.
foreach($form in 'a 0 2m',"cur='v(a)*2m+1m'"){
    $behavior=$form.StartsWith('cur')
    $name=if($behavior){'expression'}else{'linear'}
    $body="V1 a 0 0`nR1 b 0 1k`nG1 b 0 $form M=3`n.dc V1 -2 2 1"
    $points=@(Invoke-Deck "gain-$name" $body)
    Assert-Condition ($points.Count -eq 5) 'gain sweep length'
    foreach($row in $points){
        Assert-Condition ([math]::Abs([double]$row.'v(b)'+6*[double]$row.sweep+3*[int]$behavior) -lt 1e-9) 'gain with offset'
    }
    Invoke-Deck "invalid-$name" ($body.Replace('M=3','M=-1')) $true
}
# Independent ngspice-47+ reference, including DELTA feedback and reverse gate leakage.
$jbody="V1 d 0 0`nJ1 d 0 0 jm TEMP=27`n.model jm PJF(level=2 beta=0.003130 vto=-1.9966 pb=1.046 lambda=0.00401 delta=0.578 is=1.393e-10)`n.dc V1 -15 -14 1"
$jp=@(Invoke-Deck 'pjf-level2' $jbody)
Assert-Condition ($jp.Count -eq 2 -and [math]::Abs([double]$jp[0].'i(V1)'-0.01186672599828182) -lt 1e-9) 'level 2 PJFET current'
Invoke-Deck 'jfet-level' ($jbody.Replace('level=2','level=3')) $true
Invoke-Deck 'jfet-delta' ($jbody.Replace('level=2','level=1')) $true
# ARCH-QUAL-024. A current port requires no independent bias source.
$port=Join-Path $Output 'port'
$network="High pass`nR1 a 0 1k`nR2 b 0 1k`nC1 a b 1p`n.pz a 0 b 0 cur pz`n.end`n"
[IO.File]::WriteAllText("$port.cir",$network)
& $Engine run "$port.cir" --json "$port.json" *> "$port.log"
Assert-Condition ($LASTEXITCODE -eq 0) 'current port'
$roots=(Get-Content -LiteralPath "$port.json" -Raw|ConvertFrom-Json).analyses[0]
Assert-Condition ($roots.poles -eq 1 -and $roots.zeros -eq 1 -and $roots.poles_rad_per_s[0].Count -eq 2 -and $roots.zeros_rad_per_s[0].Count -eq 2) 'root counts'
Assert-Condition ([math]::Abs($roots.poles_rad_per_s[0][0]+5e8) -lt 1 -and $roots.poles_rad_per_s[0][1] -eq 0 -and $roots.zeros_rad_per_s[0][0] -eq 0 -and $roots.zeros_rad_per_s[0][1] -eq 0) 'RC high pass roots'
Invoke-Deck 'pz-selector' "R1 a 0 1k`n.pz a 0 a 0 cur bad" $true
# Feed-forward gain stages have a triangular state matrix. All three
# time constants must survive reduction, independent of the gain.
$cascade="Cascade`nV1 a 0 0`nR1 a b 1k`nC1 b 0 10p`nE1 c 0 b 0 -3`nR2 c d 2k`nC2 d 0 1p`nE2 e 0 d 0 7`nR3 e f 1k`nC3 f 0 0.02p`n.pz a 0 f 0 vol pol`n.end"
[IO.File]::WriteAllText("$port-cascade.cir",$cascade)
& $Engine run "$port-cascade.cir" --json "$port-cascade.json" *> "$port-cascade.log"
Assert-Condition ($LASTEXITCODE -eq 0) 'cascade failed'
$pz=(Get-Content -LiteralPath "$port-cascade.json" -Raw|ConvertFrom-Json).analyses[0]
Assert-Condition ($pz.poles -eq 3 -and $pz.zeros -eq 0) 'cascade pole count'
foreach($k in 0..2){
    $expected=@(-5e10,-5e8,-1e8)[$k]
    Assert-Condition ([math]::Abs($pz.poles_rad_per_s[$k][0]/$expected-1) -lt 1e-9 -and $pz.poles_rad_per_s[$k][1] -eq 0) 'cascade pole'
}
# ARCH-QUAL-020/021. The same resistive diode network at 1 V has a
# unique solution. Check both the ngspice-47+ endpoint and Shockley KCL.
$diode="R1 in out 1k`nD1 out 0 dm`n.model dm D(Is=1e-14)"
$ramp=@(Invoke-Deck 'diode-ramp' "V1 in 0 PWL(0 0 1u 1)`n$diode`n.tran 100n 1u uic`n.options itl1=1 itl4=100")
$bias=@(Invoke-Deck 'diode-bias' "V1 in 0 1`n$diode`n.op`n.options itl1=100 itl4=1")
Assert-Condition ($ramp.Count -gt 1 -and [double]$ramp[-1].time_s -eq 1e-6 -and $bias.Count -eq 3) 'complete diode results'
# OP is long-form signal/value CSV while transient uses one column per signal.
$opValues=@{}
foreach($point in $bias){$opValues.Add($point.signal,$point.value)}
foreach($row in $ramp[-1],$opValues){
    $volts=[double]::Parse($row.'v(out)',[cultureinfo]::InvariantCulture)
    $amps=[double]::Parse($row.'i(V1)',[cultureinfo]::InvariantCulture)
    $vt=1.380649e-23*300.15/1.602176634e-19
    Assert-Condition ([math]::Abs($volts-0.6294407356252059) -lt 2e-6) 'nominal diode ngspice voltage'
    Assert-Condition ([math]::Abs($amps+1e-14*([math]::Exp($volts/$vt)-1)) -lt 1e-10) 'nominal diode KCL'
}
# Without UIC, a nonzero initial bias must honor ITL1 even with ample ITL4.
$startup=Join-Path $Output 'diode-startup'
[IO.File]::WriteAllText("$startup.cir","Startup`nV1 in 0 1`n$diode`n.tran 100n 1u`n.options itl1=1 itl4=100`n.end`n")
& $Engine run "$startup.cir" --json "$startup.json" --csv "$startup.csv" *> "$startup.log"
Assert-Condition ($LASTEXITCODE -eq 4 -and !(Test-Path -LiteralPath "$startup.csv") -and !(Test-Path -LiteralPath "$startup.json")) 'ITL1 startup failure'
# ARCH-QUAL-018. Differentiate each side independently at the ends of
# the forward-body join. A centered difference alone can hide a kink.
foreach($pol in 'n','p'){
    $s=if($pol -eq 'n'){1}else{-1}
    foreach($mv in 0,1){
        $center=$s*$mv*1e-3
        $stem="join-$pol-$mv"
        $body="Vd d 0 $s`nVg g 0 $(0.8*$s)`nVb b 0 $center ac 1`nM1 d g 0 b q w=2u l=0.18u`n.model q ${pol}mos (level=49 tox=4n vth0=$(0.4*$s))`n"
        $samples=@(Invoke-Deck "$stem-dc" "$body.dc Vb $($center-1e-5) $($center+1e-5) 5u")
        $ac=@(Invoke-Deck "$stem-ac" "$body.ac lin 2 1 2")
        Assert-Condition ($samples.Count -eq 5 -and $ac.Count -eq 2) "$stem shape"
        $y=@($samples|ForEach-Object {[double]::Parse($_.'i(Vd)',[cultureinfo]::InvariantCulture)})
        $left=(3*$y[2]-4*$y[1]+$y[0])/1e-5
        $right=(-3*$y[2]+4*$y[3]-$y[4])/1e-5
        $gm=[double]::Parse($ac[0].'i(Vd)_re',[cultureinfo]::InvariantCulture)
        foreach($slope in $left,$right){
            Assert-Condition ([math]::Abs($gm) -gt 1e-6 -and [math]::Abs($gm-$slope) -le 1e-12+1e-6*[math]::Abs($slope)) "$stem body slope"
        }
    }
}
# ARCH-QUAL-019. A unit AC voltage on one diffusion with all other pins
# grounded isolates zero-bias junction capacitance in the imaginary current.
$card54='.model q nmos (level=54 toxe=4n capmod=0 xpart=-1 cgdo=0 cgso=0 cgbo=0 cf=0'
foreach($case in @(
    @('default','','',2.0,2.0),
    @('zero','','pd=0 ps=0',1.0,1.0),
    @('inherit','cjsws=2e-10','',0.8,0.8),
    @('split','cjswd=3e-10 cjswgd=4e-10 cjsws=1e-10 cjswgs=2e-10 cjd=0.001 cjs=0.002','pd=5u ps=4u ad=1p as=2p',2.7,4.6),
    @('exclude','permod=0','pd=5u ps=4u',3.5,3.0),
    @('scaled','','m=2',4.0,4.0))){
    $name,$model,$geometry,$drain,$source=$case
    foreach($pin in 'd','s'){
        $acD=[int]($pin -eq 'd')
        $acS=1-$acD
        $body="Vd d 0 0 AC $acD`nVs s 0 0 AC $acS`nM1 d 0 s 0 q w=2u l=0.25u $geometry`n$card54 $model)`n.ac lin 3 1meg 3meg"
        $samples=@(Invoke-Deck "jct-$name-$pin" $body)
        $observed=[double]::Parse($samples[0]."i(V$pin)_im",[cultureinfo]::InvariantCulture)
        $cap=if($acD){$drain}else{$source}
        Assert-Condition ([math]::Abs($observed+2*[math]::PI*1e6*$cap*1e-15) -lt 1e-18) "junction $name $pin"
    }
}
foreach($bad in 'cjs=-1','cjswd=-1','cjswgs=-1','permod=2'){
    Invoke-Deck "jct-bad-$($bad.Split('=')[0])" "V1 d 0 1`nM1 d 0 0 0 q w=2u l=0.25u`n$card54 $bad)`n.op" $true
}
Invoke-Deck 'jct-negative-perimeter' "V1 d 0 1`nM1 d 0 0 0 q w=2u l=0.25u pd=-1u`n$card54)`n.op" $true
# ARCH-QUAL-016. Frozen 1 Hz ngspice 47+ drain supply conductances in
# weak inversion. PMOS reverses the operating point, not the AC drive.
foreach($case in @(@(49,'n',-3.702175396443182e-7),@(54,'n',-1.294249372653704e-8),
                   @(49,'p',-1.415186462626308e-7),@(54,'p',-4.965101140688047e-9))){
    $level,$polarity,$expected=$case
    $sign=if($polarity -eq 'p'){-1}else{1}
    $oxide=if($level -eq 49){'tox'}else{'toxe'}
    $body="Vd d 0 $(0.05*$sign)`nVg g 0 $(0.4*$sign) ac 1`nVb b 0 $(-0.4*$sign)`nM1 d g 0 b q w=2u l=0.18u`n"
    $body+=".model q ${polarity}mos (level=$level $oxide=4n vth0=$(0.4*$sign) eta0=0.08 etab=-0.07)`n.ac lin 2 1 2"
    $points=@(Invoke-Deck "weak-$polarity-$level" $body)
    Assert-Condition ($points.Count -eq 2 -and $points[0].freq_hz -eq 1 -and
        ![string]::IsNullOrWhiteSpace($points[0].'i(Vd)_re') -and
        [math]::Abs([double]$points[0].'i(Vd)_re'-$expected) -le 1e-12+1e-4*[math]::Abs($expected)) "weak inversion $polarity $level"
}
# ARCH-QUAL-015. Vary signed offsets and bin units across devices sharing a
# card. Use integer nanometres for the independent expected geometry.
$random=[Random]::new(120612)
foreach($level in 49,54){
    foreach($unit in 0,1){
        $coef=if($unit){'ldvt0=0.02 wdvt0=-0.03 pdvt0=0.005'}else{'ldvt0=2e-8 wdvt0=-3e-8 pdvt0=5e-15'}
        $body="Geometry`nVd d 0 1`n.model n nmos (level=$level binunit=$unit lint=10n wint=-5n dvt0=2 $coef)`n"
        $expected=@{}
        foreach($i in 1..32){
            $l=$random.Next(140,900)
            $width=$random.Next(300,4000)
            $body+="M$i d d 0 0 n l=${l}n w=${width}n`n"
            $expected["M$i"]=2+20/($l-20)-30/($width+10)+5000/(($l-20)*($width+10))
        }
        $path=Join-Path $Output "geom-$level-$unit"
        [IO.File]::WriteAllText("$path.cir",$body+".op`n.end`n")
        & $Engine inventory "$path.cir" --json "$path.json"
        Assert-Condition ($LASTEXITCODE -eq 0) 'geometry inventory failed'
        $devices=@((Get-Content -LiteralPath "$path.json" -Raw|ConvertFrom-Json).scenarios[0].elements|Where-Object id -like 'M*')
        Assert-Condition ($devices.Count -eq 32) 'missing geometry bindings'
        foreach($device in $devices){
            Assert-Condition ($expected.ContainsKey($device.id) -and $null -ne $device.effective.dvt0 -and
                [math]::Abs($device.effective.dvt0-$expected[$device.id]) -lt 1e-12) "geometry mismatch $level $unit $($device.id)"
            $expected.Remove($device.id)
        }
    }
    foreach($invalid in 'lint=100n','wint=1u','binunit=0.5'){
        Invoke-Deck "invalid-$level-$($invalid.Split('=')[0])" "Vd d 0 1`n.model n nmos (level=$level $invalid)`nM1 d d 0 0 n l=200n w=2u`n.op" $true
    }
}
# ARCH-QUAL-006. Probe the public report before any numerical comparison.
$inventory=Join-Path $Output 'inventory'
$deck="Inventory`nV1 d 0 1`nV2 g 0 0.8`n.model n.0 nmos (level=54 version=4.8.2 lmax=0.4u vth0=0.45 lvth0=0.01 toxe=4n capmod=0 rbodymod=1)`n.model n.1 nmos (level=54 lmin=0.4u vth0=0.6)`nM1 d g 0 0 n l=0.2u w=2u sa=1u`nM2 d g 0 0 n l=1u w=2u`n.op`n.end"
[IO.File]::WriteAllText("$inventory.cir",$deck)
& $Engine inventory "$inventory.cir" --json "$inventory.json"
Assert-Condition ($LASTEXITCODE -eq 0) 'model inventory'
$report=Get-Content -LiteralPath "$inventory.json" -Raw|ConvertFrom-Json
$sc=$report.scenarios[0]
Assert-Condition ($report.elaborated -and $report.cards.Count -eq 2 -and $sc.bindings.Count -eq 2 -and
    $sc.bindings[0].card -eq 0 -and $sc.bindings[1].card -eq 1 -and $sc.bindings[0].ignored_instance_fields[0] -eq 'sa=1u') 'model bindings'
Assert-Condition ($report.cards[0].parameters[-1].disposition -eq 'ignored' -and
    $report.cards[0].parameters[3].disposition -eq 'parsed' -and
    $sc.elements[2].effective.vth0_volts -eq 0.5 -and $sc.elements[3].effective.vth0_volts -eq 0.6) 'BSIM fallback shadowing or bin error'
[IO.File]::WriteAllText("$inventory-reject.cir",$deck.Replace('rbodymod=1','igcmod=1'))
& $Engine inventory "$inventory-reject.cir" --json "$inventory-reject.json"
Assert-Condition ($LASTEXITCODE -eq 3) 'invalid model must fail inspection'
$rejected=Get-Content -LiteralPath "$inventory-reject.json" -Raw|ConvertFrom-Json
Assert-Condition (!$rejected.elaborated -and $rejected.scenarios.Count -eq 0 -and $rejected.diagnostic -match 'gate leakage') 'failed inventory leaked a circuit'
$ref=Join-Path $Output 'ref.csv'
$test=Join-Path $Output 'candidate.csv'
[IO.File]::WriteAllText($ref,"time,v(out)`n0,1`n1,2`n2,1")
foreach($case in @(
    @("time,v(out)`n0,1`n1,2`n2,1",0),
    @("time,i(V1)`n0,1`n1,2`n2,1",1),
    @("time,v(out)`n0,1`n1,9`n2,1",1),
    @("time,v(out)`n0,1junk",3),
    @("time,v(out)`n0,1`n1",3),
    @("time,time`n0,1",3),
    @("time,v(out)",3))){
    [IO.File]::WriteAllText($test,$case[0])
    & $Engine compare $ref $test > $null 2>&1
    Assert-Condition ($LASTEXITCODE -eq $case[1]) "CSV $case"
}
foreach($bad in 'nan','inf','-1','0.1junk','1e999'){
    & $Engine compare $ref $ref --atol $bad > $null 2>&1
    Assert-Condition ($LASTEXITCODE -eq 2) "tolerance $bad"
}
$baseDeck="V1 in 0 1 AC 1`nR1 in 0 1"
$ac=@(Invoke-Deck intent "$baseDeck`n.control`nac lin 3 1 3`n.endc")
Assert-Condition ($ac.Count -eq 3 -and $ac[2].freq_hz -eq '3') 'missing AC grid'
Invoke-Deck skipped "$baseDeck`n.control`nalter v1=4`nop`n.endc" $true
Invoke-Deck missingEnd "$baseDeck`n.control`nop" $true
Invoke-Deck lossy "$baseDeck`n.op`n.ac lin 3 1 3" $true
$dc=@(Invoke-Deck nested "V1 in 0 1`nV2 out 0 1`nR1 in out 1`n.dc V1 0 2 1 V2 0 1 1")
Assert-Condition ($dc.Count -eq 6) 'DC grid length'
for($i=0;$i -lt 6;$i++){
    $row=$dc[$i]
    Assert-Condition ([double]$row.sweep -eq ($i%3) -and [double]$row.outer -eq [math]::Floor($i/3) -and
        [double]$row.'i(V1)' -eq ([double]$row.outer-[double]$row.sweep)) "nested current $i"
}
# Exact response of a unity RC driven by a linear ramp followed by a constant.
foreach($source in 'V','I'){
    $last=1.0
    foreach($step in '0.1','0.05','0.025'){
        foreach($short in $true,$false){
            $timing=if($short){''}else{' 0 0.1 0.1 7 8'}
            $driver=if($source -eq 'V'){'V1 in 0'}else{'I1 0 out'}
            $node=if($source -eq 'V'){'in'}else{'0'}
            $rows=@(Invoke-Deck "rc-$source-$step-$short" "$driver PULSE(0 1$timing)`nR1 $node out 1`nC1 out 0 1`n.tran $step 7")
            $ramp=if($short){[double]$step}else{0.1}
            $peak=0.0
            foreach($pt in $rows){
                $t=[double]$pt.time_s
                $want=if($t -lt $ramp){($t-1+[math]::Exp(-$t))/$ramp}else{1-([math]::Exp($ramp)-1)*[math]::Exp(-$t)/$ramp}
                $peak=[math]::Max($peak,[math]::Abs([double]$pt.'v(out)'-$want))
            }
            Assert-Condition ($rows.Count -gt 1 -and [double]$rows[-1].time_s -eq 7 -and $peak -lt 0.001) "RC $source $step $short peak $peak"
            if(!$short){
                Assert-Condition ($peak -lt $last/3) 'RC refinement'
                $last=$peak
            }
        }
    }
}
foreach($m in 1,2,5,10){
    $rows=Invoke-Deck "parallel-$m" "V1 in 0 1`nR1 in out 1`nX1 out 0 leg M=$m`n.subckt leg a b`nR2 a b 1`n.ends`n.op"
    $probe=@($rows|Where-Object signal -eq 'v(out)')
    Assert-Condition ($probe.Count -eq 1 -and [math]::Abs([double]$probe[0].value-1/(1+$m)) -lt 1e-12) "parallel $m"
}
# Frequency response checks both quadratures across two hierarchy levels.
foreach($m in 1,3){
    $h=@(Invoke-Deck "filter$m" "V1 in 0 AC 1`nR1 in out 1k`nX1 out 0 stage M=$m`n.subckt stage a b`nX2 a b leg M=2`n.ends`n.subckt leg a b`nC1 a b 1u`n.ends`n.ac lin 5 10 1000")
    Assert-Condition ($h.Count -eq 5) 'AC length'
    for($i=0;$i -lt 5;$i++){
        $f=10+247.5*$i
        $x=2*[math]::PI*$f*0.002*$m
        Assert-Condition ([double]$h[$i].freq_hz -eq $f -and
            [math]::Abs([double]$h[$i].'v(out)_re'-1/(1+$x*$x)) -lt 1e-10 -and
            [math]::Abs([double]$h[$i].'v(out)_im'+$x/(1+$x*$x)) -lt 1e-10) "AC response $m $f"
    }
}
Invoke-Deck zeroCopies "V1 in 0 1`nX1 in 0 leg M=0`n.subckt leg a b`nR1 a b 1`n.ends`n.op" $true
$shortRun=@(Invoke-Deck shortTime "$baseDeck`n.tran 100f 500f")
Assert-Condition ($shortRun.Count -eq 6 -and [math]::Abs([double]$shortRun[-1].time_s-5e-13) -lt 1e-27) 'short grid truncated'
foreach($key in 'igcmod','igbmod'){
    Invoke-Deck $key "Vg g 0 1`nVd d 0 1`nM1 d g 0 0 n1 w=10u l=1u`n.model n1 nmos (level=54 $key=1)`n.op" $true
    Assert-Condition ((Get-Content -LiteralPath "$Output/$key.err" -Raw) -match 'gate leakage') 'wrong model rejection'
}
# ETAB vanishes at zero body bias. Both BSIM channels use a smooth
# effective body potential, so a raw terminal voltage shift is only approximate.
foreach($level in 49,54){
    $mos="Vd d 0 1`nVg g 0 0.8`nVb b 0 -0.2 AC 1`nM1 d g 0 b n1 W=2u L=0.18u`n"
    $oxide=if($level -eq 54){'toxe'}else{'tox'}
    $model=".model n1 nmos (level=$level binunit=1 $oxide=4n vth0=0.4"
    $sweep=".dc Vb -0.4 0 0.2"
    $off=@(Invoke-Deck "off$level" "$mos$model eta0=0.08 etab=0)`n$sweep")
    $on=@(Invoke-Deck "on$level" "$mos$model eta0=0.08 etab=-0.07)`n$sweep")
    $bin=@(Invoke-Deck "bin$level" "$mos$model eta0=0.08 etab=-0.01 letab=-0.0036 wetab=-0.04 petab=-0.0072)`n$sweep")
    Assert-Condition ($on.Count -eq 3 -and $off.Count -eq 3 -and $bin.Count -eq 3) 'DC body grid'
    for($i=0;$i -lt 3;$i++){
        $current=[double]$on[$i].'i(Vd)'
        Assert-Condition ($current -lt 0 -and [math]::Abs($current-[double]$bin[$i].'i(Vd)') -lt 1e-12) 'binned ETAB'
        $change=[double]$off[$i].'i(Vd)'-$current
        Assert-Condition (($i -lt 2 -and $change -gt 1e-10) -or ($i -eq 2 -and [math]::Abs($change) -lt 1e-12)) 'body response'
    }
    $equiv=Invoke-Deck "shift$level" "$mos$model eta0=0.094 etab=0)`n.op"
    $drain=@($equiv|Where-Object signal -eq 'i(Vd)')
    # ngspice 47+ paired OPs at Vbs=-0.2 V include the family-specific
    # difference between ETAB and a shift computed from the raw bias.
    $expectedDelta=if($level -eq 54){-4.9134261903e-10}else{-4.743543206e-10}
    Assert-Condition ($drain.Count -eq 1 -and [math]::Abs([double]$drain[0].value-[double]$on[1].'i(Vd)'- $expectedDelta) -lt 1e-12) 'threshold equivalence'
    # The AC derivative must include body dependence even at a single DC bias.
    $biased="$mos$model eta0=0.08 etab=-0.07)"
    $dcBody=@(Invoke-Deck "deriv$level" "$biased`n.dc Vb -0.20001 -0.19999 0.00001")
    $acBody=@(Invoke-Deck "acBody$level" "$biased`n.ac lin 2 1 2")
    $slope=([double]$dcBody[2].'i(Vd)'-[double]$dcBody[0].'i(Vd)')/2e-5
    Assert-Condition ($dcBody.Count -eq 3 -and $acBody.Count -eq 2 -and [math]::Abs($slope) -gt 1e-9 -and
        [math]::Abs($slope-[double]$acBody[0].'i(Vd)_re') -lt 1e-6*[math]::Abs($slope)) 'AC body transconductance'
}
# Independent level 54 drain currents and centered body derivatives from
# ngspice 47+. Each card changes one physical capacitance at fixed geometry.
$coupling="Vg g 0 0.65`nVb b 0 -0.2 AC 1`n"
$cases=@(
    @('cit=0',-5.704024672206187e-6,-5.703836111477741e-6,-5.704213246217006e-6),
    @('cit=1e-4',-5.644571538936964e-6,-5.644385520263043e-6,-5.644757570721362e-6),
    @('cdsc=0',-5.710070271378930e-6,-5.709881510728428e-6,-5.710259045319060e-6),
    @('cdscb=-0.005',-5.678834844541701e-6,-5.678645855847798e-6,-5.679023846654089e-6),
    @('cdscd=0.001',-5.685114313051164e-6,-5.684926377546047e-6,-5.685302261815888e-6))
$i=0
foreach($case in $cases){
    $i++
    $coupling+="Vd$i d$i 0 0.75`nM$i d$i g 0 b n$i W=2u L=0.2u`n.model n$i nmos (level=54 toxe=4n vth0=0.4 $($case[0]))`n"
}
$dcCoupled=@(Invoke-Deck coupledDC "$coupling.dc Vb -0.20001 -0.19999 0.00001")
$acCoupled=@(Invoke-Deck coupledAC "$coupling.ac lin 2 1 2")
Assert-Condition ($dcCoupled.Count -eq 3 -and $acCoupled.Count -eq 2) 'body response shape'
$i=0
foreach($case in $cases){
    $i++
    $name="i(Vd$i)"
    $slope=($case[3]-$case[2])/2e-5
    $fd=([double]$dcCoupled[2].$name-[double]$dcCoupled[0].$name)/2e-5
    $acValue=[double]$acCoupled[0]."${name}_re"
    Assert-Condition ([math]::Abs([double]$dcCoupled[1].$name-$case[1]) -le 1e-9+1e-4*[math]::Abs($case[1])) "body DC $name"
    Assert-Condition ([math]::Abs($acValue-$slope) -lt 1e-4*[math]::Abs($slope)) "body oracle slope $name"
    Assert-Condition ([math]::Abs($acValue-$fd) -lt 1e-12+1e-6*[math]::Abs($fd)) "body AC slope $name"
}
Invoke-Deck invalidTrap "V1 g 0 1`nM1 g g 0 0 n W=2u L=0.2u`n.model n nmos (level=54 cit=-1e-4)`n.op" $true
# Isolate the length dependence of drain barrier lowering with all other
# profile inputs equal. Shortening DSUB must increase conduction at positive Vds.
$cell="Vd d 0 1`nVg g 0 0.5`nM1 d g 0 0 n1 W=2u L=0.18u`n"
function Get-DrainMagnitude([string]$id,[string]$card,[string]$fixture=$cell){
    $data=@(Invoke-Deck $id "$fixture.model n1 nmos ($card)`n.op")
    $drain=@($data|Where-Object signal -eq 'i(Vd)')
    Assert-Condition ($drain.Count -eq 1 -and [double]$drain[0].value -lt 0) "missing drain $id"
    -[double]$drain[0].value
}
foreach($level in 49,54){
    $doping=if($level -eq 49){'nch'}else{'ndep'}
    $oxide=if($level -eq 54){'toxe'}else{'tox'}
    $card="level=$level vth0=0.4 $oxide=4n eta0=0.08"
    $base=Get-DrainMagnitude "density$level" "$card $doping=1.7e17 dsub=0.56"
    $si=Get-DrainMagnitude "densitySI$level" "$doping=1.7e23 $card dsub=0.56"
    $short=Get-DrainMagnitude "short$level" "$card dsub=0.42"
    Assert-Condition ([math]::Abs($base-$si) -lt 1e-14 -and $short -gt $base) "DIBL and units $level"
    # DVT1 controls both threshold rolloff and the coupling capacitance.
    $isolatedCard="$card dvt0=0"
    $coupled=Get-DrainMagnitude "rollCoupled$level" $isolatedCard
    $coupledAlt=Get-DrainMagnitude "rollCoupledAlt$level" "$isolatedCard dvt1=0.2"
    $delta=if($level -eq 54){3.9631029707278e-9}else{3.6713664131e-9}
    Assert-Condition ([math]::Abs(($coupledAlt-$coupled)-$delta) -lt 1e-12) "DVT1 coupling $level"
    $isolatedCard+=' cdsc=0'
    $noRoll=Get-DrainMagnitude "rollOff$level" $isolatedCard
    $noRollAlt=Get-DrainMagnitude "rollOffAlt$level" "$isolatedCard dvt1=0.2"
    $noNarrow=Get-DrainMagnitude "wide$level" "$card k3=0"
    $pocket=if($level -eq 49){'nlx'}else{'lpe0'}
    $noPocket=Get-DrainMagnitude "uniform$level" "$card $pocket=0"
    Assert-Condition ($noRoll -lt $base -and [math]::Abs($noRoll-$noRollAlt) -lt 1e-14) "rolloff $level"
    Assert-Condition ($noNarrow -gt $base -and $noPocket -gt $base) "geometry $level"
    Invoke-Deck "negativeDensity$level" "$cell.model n1 nmos ($card $doping=-1)`n.op" $true
}
# Compare the relative barrier response. The families now have distinct
# output conductances even at zero ETA0. DSUB alone must then have no effect.
$matched='vth0=0.4 phi=0.8 k1=0.53 k2=0 dvt0=0 ua=1n ub=1e-19 rdsw=200 etab=0'
$third="level=49 tox=4n $matched"
$fourth="level=54 toxe=4n $matched"
$a3=Get-DrainMagnitude neutral3 "$third eta0=0"
$a4=Get-DrainMagnitude neutral4 "$fourth eta0=0"
$b3=Get-DrainMagnitude active3 "$third eta0=0.08"
$b4=Get-DrainMagnitude active4 "$fourth eta0=0.08"
$zero3=Get-DrainMagnitude shortNeutral3 "$third eta0=0 dsub=0.42"
$zero4=Get-DrainMagnitude shortNeutral4 "$fourth eta0=0 dsub=0.42"
Assert-Condition ([math]::Abs($a3-$zero3) -lt 1e-14 -and [math]::Abs($a4-$zero4) -lt 1e-14) 'DSUB leaked into output'
Assert-Condition ($b3/$a3 -gt $b4/$a4 -and $b4 -gt $a4) 'family length laws'
Invoke-Deck wrongFamily "$cell.model n1 nmos (minv=0.1 level=49)`n.op" $true
# Independent BSIM3 grid cells 9 and 11 span the linear and saturated regions.
foreach($point in @(@('0.05',-3.120552719257579e-5,-5.233086245750012e-4),@('1',-1.272040706223444e-4,-6.15727411101114e-5))){
    $bias=$point[0]
    $model="Vd d 0 $bias AC 1`nVg g 0 0.8`nVb b 0 -0.4`nM1 d g 0 b n1 W=2u L=0.18u`n.model n1 nmos (level=49 tox=4n vth0=0.4 eta0=0.08 etab=-0.07)"
    $op=@(Invoke-Deck "b3-output-$bias" "$model`n.op"|Where-Object signal -eq 'i(Vd)')
    $ac=@(Invoke-Deck "b3-slope-$bias" "$model`n.ac lin 2 1 2")
    Assert-Condition ($op.Count -eq 1 -and [math]::Abs([double]$op[0].value-$point[1]) -le (1e-9+1e-4*[math]::Abs($point[1]))) "BSIM3 current $bias"
    Assert-Condition ($ac.Count -eq 2 -and [math]::Abs([double]$ac[0].'i(Vd)_re'-$point[2]) -le 1e-4*[math]::Abs($point[2])) "BSIM3 slope $bias"
}
# ARCH-QUAL-006. Saturation partitions have independently calculable dQd/dVg.
foreach($level in 49,54){
    $oxide=if($level -eq 49){'tox'}else{'toxe'}
    $mos="Vd d 0 1`nVg g 0 0.9 AC 1`nVs s 0 0`nVb b 0 -0.2`nM1 d g s b n W=2u L=0.18u"
    $card=".model n nmos (level=$level $oxide=4n vth0=0.4 cgso=0 cgdo=0 cgbo=0 cf=0"
    $omega=2*[math]::PI*1e6
    # Saturation charge uses each model's published oxide convention.
    $epsOx=if($level -eq 49){3.453133e-11}else{3.9*8.85418e-12}
    $channel=2/3*$epsOx/4e-9*2e-6*0.18e-6
    foreach($case in @(@(0,0.4),@(0.5,0.5),@(1,0),@(-1,0))){
        $part=$case[0]
        $r=@(Invoke-Deck "cv-$level-$part" "$mos`n$card capmod=0 xpart=$part)`n.ac lin 3 1meg 3meg")[0]
        $d=[double]$r.'i(Vd)_im'
        $s=[double]$r.'i(Vs)_im'
        if($part -eq 0){
            # Independent 1 MHz ngspice 47+ channel partition, zero overlap.
            $refDrain=if($level -eq 49){5.207201887040871e-9}else{5.207197664740344e-9}
            $refSource=if($level -eq 49){7.810802830561306e-9}else{7.810796497110513e-9}
            Assert-Condition ([math]::Abs($d-$refDrain) -lt 1e-16 -and [math]::Abs($s-$refSource) -lt 1e-16) "ngspice charge $level"
        }
        $total=if($part -lt 0){0}else{$omega*$channel}
        Assert-Condition ([math]::Abs($d-$total*$case[1]) -lt 1e-16 -and [math]::Abs($d+$s-$total) -lt 1e-16) "partition $level $part"
        Assert-Condition ([math]::Abs($d+$s+[double]$r.'i(Vg)_im'+[double]$r.'i(Vb)_im') -lt 1e-20) "charge balance $level $part"
    }
    # A saturated gate ramp has constant displacement current. Confirm
    # DC initialization, the first requested grid point and slope reversal.
    $ramp=$mos.Replace('0.9 AC 1','PWL(0 0.8 10n 1 20n 0.8)')
    $trace=@(Invoke-Deck "cv-tran-$level" "$ramp`n$card capmod=0)`n.tran 50p 20n")
    Assert-Condition ($trace[0].time_s -eq '0' -and [double]$trace[0].'i(Vg)' -eq 0 -and
        [double]$trace[1].time_s -lt 5e-11 -and [double]$trace[2].time_s -eq 5e-11 -and
        [double]$trace[-1].time_s -eq 2e-8) "ramp endpoints $level"
    foreach($pt in $trace[1..($trace.Count-1)]){
        $sign=if([double]$pt.time_s -le 1e-8){1}else{-1}
        Assert-Condition ([math]::Abs([double]$pt.'i(Vd)'+[double]$pt.'i(Vs)'+[double]$pt.'i(Vb)'+[double]$pt.'i(Vg)') -lt 1e-12 -and
            [math]::Abs($sign*([double]$pt.'i(Vd)'+[double]$pt.'i(Vs)')-2e7*$channel) -lt 3e-12) "channel current $level $($pt.time_s)"
    }
    $rev=$mos.Replace('Vd d 0 1','Vd d 0 -1').Replace('Vb b 0 -0.2','Vb b 0 -1.2')
    $asym=$card.Replace('cgdo=0','cgdo=3e-10').Replace('cgso=0','cgso=1e-10')
    $r=@(Invoke-Deck "cv-reverse-$level" "$rev`n$asym capmod=0 xpart=-1)`n.ac lin 3 1meg 3meg")[0]
    Assert-Condition ([math]::Abs([double]$r.'i(Vd)_im'-$omega*6e-16) -lt 1e-20) "physical drain overlap $level"
    Invoke-Deck "cv-bad-$level" "$mos`n$card capmod=0.5)`n.op" $true
    $bad=Join-Path $Output "cv-mode-$level"
    [IO.File]::WriteAllText("$bad.cir","Unsupported CV`n$mos`n$card capmod=2)`n.ac lin 3 1meg 3meg`n.end`n")
    & $Engine run "$bad.cir" --csv "$bad.csv" *> "$bad.log"
    Assert-Condition ($LASTEXITCODE -ne 0 -and !(Test-Path -LiteralPath "$bad.csv")) "unsupported CAPMOD $level"
}
$profile="level=54 vth0=0.4 toxe=4n"
# Level 54, long channel, zero body bias. Independent ngspice drain
# currents and centered ±10 uV slopes from the diagnostic grid (cells 22,24).
foreach($point in @(@('0.05',-1.778214947946501e-5,-3.1051149021406365e-4),@('1',-6.133137596826893e-5,-8.504894289778622e-6))){
    $bias=$point[0]
    $model="Vd d 0 $bias AC 1`nVg g 0 0.8`nM1 d g 0 0 n1 W=2u L=0.5u`n.model n1 nmos ($profile eta0=0.08 etab=-0.07)"
    $op=@(Invoke-Deck "output-$bias" "$model`n.op"|Where-Object signal -eq 'i(Vd)')
    $ac=@(Invoke-Deck "slope-$bias" "$model`n.ac lin 2 1 2")
    Assert-Condition ($op.Count -eq 1 -and [math]::Abs([double]$op[0].value-$point[1]) -le (1e-9+1e-4*[math]::Abs($point[1]))) "output current $bias"
    Assert-Condition ($ac.Count -eq 2 -and [math]::Abs([double]$ac[0].'i(Vd)_re'-$point[2]) -le 1e-4*[math]::Abs($point[2])) "output slope $bias"
}
$implicit=Get-DrainMagnitude inherited "$profile drout=0.48"
$explicit=Get-DrainMagnitude explicit "$profile dsub=0.48 drout=0.48"
$isolated=Get-DrainMagnitude isolated "$profile dsub=0.56 drout=0.48"
$disabled=Get-DrainMagnitude disabled "$profile drout=0.48 dsub=0.56 pdiblc1=0 pdiblc2=0"
Assert-Condition ([math]::Abs($implicit-$explicit) -lt 1e-14 -and $implicit -gt $isolated -and $isolated -gt $disabled) 'DROUT inheritance and output DIBL'
foreach($bad in 'ados=-1','bdos=-1','drout=-1','pclm=0','lpclm=-1'){
    Invoke-Deck ("output-"+$bad.Split('=')[0]) "$cell.model n1 nmos ($profile binunit=1 $bad)`n.op" $true
}
$weighted=Get-DrainMagnitude weighting "$profile minv=0.3"
$plain=Get-DrainMagnitude plain $profile
$offset=Get-DrainMagnitude lengthOffset "$profile voff=-0.08 voffl=3.6e-9"
$direct=Get-DrainMagnitude directOffset "$profile voff=-0.06"
Assert-Condition ([math]::Abs($weighted-$plain) -gt 1e-10) 'MINV ignored'
Assert-Condition ($offset -lt $plain -and [math]::Abs($offset-$direct) -lt 1e-14) 'VOFFL dimension'
# ARCH-QUAL-006. At zero Vds, a finite RDSW still loads the differential
# conductance. A tiny symmetric DC sweep crosses the source/drain reversal.
foreach($level in 49,54){
    $oxide=if($level -eq 49){'tox'}else{'toxe'}
    $measured=@{}
    foreach($polarity in 'n','p'){
        $sign=if($polarity -eq 'n'){1}else{-1}
        $device="Vd d 0 0 AC 1`nVg g 0 $($sign*0.8)`nM1 d g 0 0 n1 W=2u L=0.18u`n"
        $card="$device.model n1 ${polarity}mos (level=$level $oxide=4n vth0=$($sign*0.4) u0=0.067 prwg=0"
        foreach($r in 0,200){
            $id="origin-$level-$polarity-$r"
            $deck="$card rdsw=$r)"
            $ac=@(Invoke-Deck "$id-ac" "$deck`n.ac lin 2 1 2")
            $dc=@(Invoke-Deck "$id-dc" "$deck`n.dc Vd -10n 10n 10n")
            Assert-Condition ($ac.Count -eq 2 -and $dc.Count -eq 3 -and [math]::Abs([double]$dc[1].'i(Vd)') -lt 1e-17) 'origin current'
            $g=-[double]$ac[0].'i(Vd)_re'
            $fd=([double]$dc[0].'i(Vd)'-[double]$dc[2].'i(Vd)')/2e-8
            Assert-Condition ($g -gt 0 -and [math]::Abs($g-$fd) -lt 1e-6*$g) "origin derivative $id"
            $measured["$polarity$r"]=$g
        }
        Assert-Condition ($measured["${polarity}200"] -lt $measured["${polarity}0"]) "RDSW ignored at zero $level"
    }
    Assert-Condition ([math]::Abs($measured.n200-$measured.p200) -lt 1e-12) "polarity symmetry $level"
    $bare="level=$level $oxide=4n vth0=0.4 rdsw=200"
    # At 0.8 V the two families respond oppositely. Near threshold
    # the output conductance terms can reverse this current sensitivity.
    $strong=$cell.Replace('Vg g 0 0.5','Vg g 0 0.8')
    $flat=Get-DrainMagnitude "flat$level" "$bare prwg=0" $strong
    $modulated=Get-DrainMagnitude "gateResistance$level" "$bare prwg=1" $strong
    Assert-Condition (($level -eq 49 -and $modulated -lt $flat) -or ($level -eq 54 -and $modulated -gt $flat)) "PRWG direction $level"
    if($level -eq 54){
        $nearFlat=Get-DrainMagnitude nearFlat "$bare prwg=0"
        $nearGate=Get-DrainMagnitude nearGate "$bare prwg=1"
        # Compare signed changes to paired ngspice OPs, including the 4 pA effect.
        Assert-Condition ([math]::Abs(($nearGate-$nearFlat)+4.3490083865e-12) -lt 5e-14) 'weak PRWG sensitivity'
        Assert-Condition ([math]::Abs(($modulated-$flat)-3.8533950112e-7) -lt 1e-9) 'strong PRWG sensitivity'
    }
}
foreach($bad in 'rdsmod=1','mobmod=2','wr=0.5','rdsw=-1','xj=0'){
    Invoke-Deck ("transport-"+$bad.Split('=')[0]) "$cell.model n1 nmos (level=54 $bad)`n.op" $true
}
# Challenge adaptive startup and restart with two consecutive linear ramps.
$path=Join-Path $Output 'adaptive'
[IO.File]::WriteAllText("$path.cir","Ramp pair`nV1 in 0 PWL(0 0 0.1 1 0.2 0)`nR1 in out 1`nC1 out 0 1`n.tran 0.1 0.2`n.end`n")
& $Engine run "$path.cir" --adaptive --csv "$path.csv" --json "$path.json"
Assert-Condition ($LASTEXITCODE -eq 0) 'adaptive ramp execution'
$points=@(Import-Csv -LiteralPath "$path.csv")
Assert-Condition ($points.Count -gt 4 -and [double]$points[-1].time_s -eq 0.2) 'missing adaptive window'
$peak=0.0
for($i=1;$i -lt $points.Count;$i++){
    $lo=$points[$i-1];$hi=$points[$i]
    $t=([double]$lo.time_s+[double]$hi.time_s)/2
    $v=([double]$lo.'v(out)'+[double]$hi.'v(out)')/2
    $exact=10*($t-1+[math]::Exp(-$t))
    if($t -gt 0.1){$exact-=20*($t-1.1+[math]::Exp(0.1-$t))}
    $peak=[math]::Max($peak,[math]::Abs($exact-$v))
}
Assert-Condition ($peak -lt 1e-4) "ramp interpolation $peak"
# ARCH-QUAL-013. Both sources see the same 1k thermal noise, with different input units.
foreach($id in 'V1','I1'){
    $src,$unit,$scale=if($id -eq 'V1'){@("V1 in 0 0 AC 1`nR1 in out 1k",'V',1)}else{@("I1 0 out 0 AC 1`nR1 out 0 1k",'A',1000)}
    $column='inoise_'+$unit.ToLowerInvariant()+'_per_sqrt_hz'
    $rows=@(Invoke-Deck "noise$id" "$src`nC1 out 0 1n`n.noise v(out) $id dec 20 100 100meg")
    $result=(Get-Content -LiteralPath "$Output/noise$id.json" -Raw|ConvertFrom-Json).analyses[0]
    Assert-Condition ($rows.Count -eq 121 -and $result.spectrum.Count -eq 121 -and $result.input_unit -ceq $unit) 'noise spectrum shape'
    $flat=[math]::Sqrt(4*1.380649e-23*300.15*1000)
    for($i=0;$i -lt $rows.Count;$i++){
        $pt=$result.spectrum[$i]
        $f=100*[math]::Pow(10,$i/20)
        $h=1/[math]::Sqrt(1+[math]::Pow(2*[math]::PI*$f*1e-6,2))
        foreach($sample in $pt,$rows[$i]){
            Assert-Condition ([math]::Abs([double]$sample.freq_hz/$f-1) -lt 1e-10 -and
                [math]::Abs([double]$sample.transfer_gain_mag/($scale*$h)-1) -lt 1e-10 -and
                [math]::Abs([double]$sample.onoise_v_per_sqrt_hz/($flat*$h)-1) -lt 1e-10 -and
                [math]::Abs([double]$sample.$column*$scale/$flat-1) -lt 1e-10) "noise $id bin $i"
        }
        $term=$pt.contributions[0]
        Assert-Condition ($pt.contributions.Count -eq 1 -and $term.element -eq 'R1' -and $term.mechanism -eq 'thermal' -and
            [math]::Abs($term.output_psd_v2_per_hz/[math]::Pow($flat*$h,2)-1) -lt 1e-10) 'thermal PSD'
    }
    $fc=1/(2*[math]::PI*1e-6)
    $rms=$flat*[math]::Sqrt($fc*([math]::Atan(1e8/$fc)-[math]::Atan(100/$fc)))
    Assert-Condition ([math]::Abs($result.onoise_rms/$rms-1) -lt 0.002 -and
        [math]::Abs($result.inoise_rms*$scale/($flat*[math]::Sqrt(1e8-100))-1) -lt 1e-10) 'integrated noise'
}
$isolated=Join-Path $Output 'noise-isolated'
[IO.File]::WriteAllText("$isolated.cir","Isolated`nV1 in 0 0`nR1 out 0 1k`n.noise v(out) V1 lin 2 1 2`n.end`n")
& $Engine run "$isolated.cir" --csv "$isolated.csv" --json "$isolated.json" *> "$isolated.log"
Assert-Condition ($LASTEXITCODE -eq 4 -and !(Test-Path -LiteralPath "$isolated.csv") -and !(Test-Path -LiteralPath "$isolated.json")) 'undefined input noise'
& (Join-Path $PSScriptRoot 'JunctionGmin.ps1') -Engine $Engine -Output $Output
"Passed $script:count assertions"
