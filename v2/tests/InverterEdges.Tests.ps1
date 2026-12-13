# ARCH-QUAL-019. Linear currents have a known antiderivative on any grid.
BeforeAll {
    . "$PSScriptRoot/../scripts/InverterEdges.ps1"
    function New-TestTrace([double]$knot=3.0) {
        foreach($ns in 0,1.8,2.2,$knot,5.8,6.2,9){
            $v=if($ns -le 1.8 -or $ns -ge 6.2){1.2}else{0.0}
            [pscustomobject]@{t=$ns*1e-9;v=$v;amps=(1.0-0.4*$ns)*1e-6}
        }
    }
}
Describe 'Loaded inverter transition accounting' {
    It 'preserves signed charge and energy on irregular grids, seed 121319' {
        $rng=[Random]::new(121319)
        $knots=@(4.0)+(1..128|ForEach-Object {2.3+3.4*$rng.NextDouble()})
        foreach($knot in $knots){
            $r=Measure-InverterEdges (New-TestTrace $knot)
            [math]::Abs($r.fallC*1e15+0.8)|Should -BeLessThan 1e-12
            [math]::Abs($r.riseC*1e15-8.0)|Should -BeLessThan 1e-12
            [math]::Abs($r.energy*1e15-8.64)|Should -BeLessThan 1e-12
            [math]::Abs($r.fall-0.5e-9)|Should -BeLessThan 1e-22
            [math]::Abs($r.rise-0.5e-9)|Should -BeLessThan 1e-22
        }
    }
    It 'rejects missing, nonfinite, duplicate and incomplete samples' {
        foreach($value in $null,[double]::NaN,[double]::PositiveInfinity){
            $t=New-TestTrace
            $t[3].amps=$value
            { Measure-InverterEdges $t }|Should -Throw '*Invalid trace point*'
        }
        { Measure-InverterEdges (New-TestTrace 2.2) }|Should -Throw '*Unordered*'
        { Measure-InverterEdges (New-TestTrace)[0..4] }|Should -Throw '*Incomplete*'
    }
    It 'rejects an extra crossing' {
        $t=New-TestTrace
        $t[3].v=1.2
        { Measure-InverterEdges $t }|Should -Throw '*Unexpected switching*'
    }
}
