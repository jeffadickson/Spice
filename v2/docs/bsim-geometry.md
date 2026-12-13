# Reduced BSIM channel geometry · ARCH-QUAL-015

The selected bin still depends on drawn dimensions. For the single-finger
profile use Leff = L − 2 LINT and Weff = W − 2 WINT in metres. The parser
stores these signed corrections in the existing LD/WD slots, so specifying
both spellings is order dependent. After conversion to micrometres for
BINUNIT 1 (metres for 0), add Lp/Leff + Wp/Weff + Pp/(Leff Weff)
to each supported coefficient on a fresh copy of the model. This also
corrects the geometry used by the original VTH0 and mobility bins.
The new table covers DVT0/1/2, K3, K3B, W0, A0, AGS, KETA, XJ, PRWG and PRWB.
Direct IR callers remain responsible for valid effective dimensions.
Separate CV dimensions, XL/XW, higher-order reductions and finger scaling
remain open. No transient, PMOS oracle or original corpus credit is claimed.

## Comparison with ngspice 47+

Release baseline 9021b91 and updated CLI used identical independent references.
Seven profiles vary nominal, signed and positive offsets, threshold, short-channel,
bulk and combined coefficients. Each has 24 biases per family. Count DC once
across the three terminal perturbations. Require 1 nA + 0.01% of reference
current at every point. The gate also reports the real 1 Hz response against
ngspice DC central differences (±10 µV, 1 pS + 0.01%) separately from the
native central differences (1 pS + 0.0001%).

| Grid and level | DC before → after /168 | Oracle slopes before → after /504 | Internal after /504 |
|---|---:|---:|---:|
| Diagnostic 49 | 50 → 168 | 61 → 397 | 420 |
| Diagnostic 54 | 64 → 168 | 65 → 420 | 504 |
| Holdout 49 | 28 → 168 | 72 → 500 | 504 |
| Holdout 54 | 32 → 168 | 73 → 485 | 504 |

All 84 internal misses are at zero body bias on level 49. Three-point
reverse derivatives agree in 84 cases, forward derivatives in zero. Direct
AC agrees in 84/84 on level 49 and 83/84 on level 54. The offset profile
at L=0.18 µm, W=2 µm, Vg=0.4 V, Vd=1 V and Vb=0 V (vd28) gave
−53.63158565 nS versus −53.62412231 nS. Keep this discrepancy and the
remaining slope differences open. A current pass does not close AC accuracy.

## Reproduce from V2

Use fresh empty artifact directories and matching executable paths. Run in
PowerShell 7.7 with TEMP and TMP on the artifact drive.

```powershell
$ErrorActionPreference = 'Stop'
foreach ($dir in './scripts', $diagnostic, $holdout) {
    if (!(Test-Path -LiteralPath $dir -PathType Container)) { throw $dir }
}
foreach ($file in $exe, $ng) {
    if (!(Test-Path -LiteralPath $file -PathType Leaf)) { throw $file }
}
./scripts/Measure-BiasGrid.ps1 -Geometry -Engine $exe -Ngspice $ng -Output $diagnostic
./scripts/Measure-BiasGrid.ps1 -Geometry -Engine $exe -Ngspice $ng -Output $holdout -Holdout
./scripts/Test-GeometryGrid.ps1 -Grid $diagnostic
./scripts/Test-GeometryGrid.ps1 -Grid $holdout -Holdout
./scripts/Measure-Origin.ps1 -Grid $diagnostic -Engine $exe -Ngspice $ng -Geometry -BodyZero
```

Use Compare-BiasGrid.ps1 -Before and -After with paired grid.csv files to
check bias identities and reference equality. The new gate rejected the
baseline. Windows x64 MSVC 14.44 Release, built-in solver. SHA256 digests:

* Before CLI `8E065EB6C8855E83C2A5DCD8C77CB065EC414811718D8BB3182B7F6AD16023D2`
* Updated CLI `D496932688637B96014EC643EA8C3E28EC6384C6384B541BB749084FA19AD248`
* ngspice `12BC57018AA5142D28065704D09BC6B06DA2A3886F7864CA042ED4824CCF910F`

CTest passed 19/19. Qualification.ps1 passed 2,014 LLVM CLI assertions,
including 128 seeded geometries (120612) and six invalid decks. Replacing
the cross coefficient with zero in an isolated build failed at level 49,
BINUNIT 0, M1. No broad mutation campaign. LLVM CLI coverage across
spice_parser.cpp and circuit.cpp was 2,889/9,921 lines and 1,306/9,052
branches. No separate managed coverage run. Raw outputs are under
Spice-gates-1797101399296 in gm-before, gm-after, gm-hold-before, gm-hold,
gm-probe, gm-coverage, gm-mutant and geometry-dec12.
