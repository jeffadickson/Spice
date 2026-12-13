# ARCH-QUAL-019. Signed Vdd charge on each mesh, split in the quiet
# interval between ramps. The trace uses seconds, volts and amps into Vdd.
function Measure-InverterEdges($trace){
    if($trace.Count -lt 3 -or $trace[0].t -ne 0 -or [math]::Abs($trace[-1].t-9e-9) -gt 1e-20){throw 'Incomplete trace'}
    $edges=@()
    $fall=$rise=0.0
    $cut=4e-9
    $a=$trace[0]
    foreach($b in $trace){
        foreach($value in $b.t,$b.v,$b.amps){
            if($null -eq $value -or ![double]::IsFinite($value)){throw 'Invalid trace point'}
        }
    }
    for($i=1;$i -lt $trace.Count;$i++){
        $b=$trace[$i]
        $dt=$b.t-$a.t
        if($dt -le 0){throw 'Unordered trace'}
        # A positive result means net charge delivered by the supply.
        $dq=-0.5*($a.amps+$b.amps)*$dt
        if($b.t -le $cut){$fall+=$dq}
        elseif($a.t -ge $cut){$rise+=$dq}
        else{
            # Split the linear segment exactly even if neither mesh samples 4 ns.
            $mid=$a.amps+($b.amps-$a.amps)*(($cut-$a.t)/$dt)
            $fall-=0.5*($a.amps+$mid)*($cut-$a.t)
            $rise-=0.5*($mid+$b.amps)*($b.t-$cut)
        }
        if(($a.v -ge 0.6) -ne ($b.v -ge 0.6)){
            $edges+=$a.t+$dt*(0.6-$a.v)/($b.v-$a.v)
        }
        $a=$b
    }
    $energy=1.2*($fall+$rise)
    if($edges.Count -ne 2 -or $trace[0].v -lt 1.19 -or $trace[-1].v -lt 1.19 -or
       $edges[0] -le 1.5e-9 -or $edges[0] -ge $cut -or $edges[1] -le 5.5e-9 -or
       ![double]::IsFinite($energy) -or $energy -le 0){throw 'Unexpected switching or energy'}
    [pscustomobject]@{fall=$edges[0]-1.5e-9;rise=$edges[1]-5.5e-9;energy=$energy;fallC=$fall;riseC=$rise}
}
