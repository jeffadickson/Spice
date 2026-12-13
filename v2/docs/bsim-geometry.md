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
remain open. The initial geometry checkpoint covered NMOS. The follow-up adds PMOS.
Neither grid qualifies transient behavior or earns original corpus credit.

## Zero body follow-up · ARCH-QUAL-018

The reduced BSIM3 channel previously switched abruptly to terminal bias
on the forward side. The native approximation blends the limited body
and surface potential with quintic weights from 0 to 1 mV. Junctions
retain physical terminal bias. This differs from the clamp in
[ngspice b3ld.c](https://raw.githubusercontent.com/ngspice/ngspice/master/src/spicelib/devices/bsim3/b3ld.c)
inside that interval. Forward bias in general remains unqualified.

Both diagnostic grids were rerun using the commands below, with -Pmos on
the second generator and checker. All 168 previously missed centered
checks passed. Measure-Origin.ps1 -BodyZero -Geometry checked 84 points
per family and polarity. All 336 matched both three-point derivatives
and ngspice AC. All 672 DC and 2,016 external slopes on these two grids
still passed. The previous executable failed join-n-0. CTest passed
19/19 including the two-polarity endpoint tests. Raw gm-n4 and gm-p4
artifacts correspond to release CLI SHA256
`53D28A47A05F1AB600DCA70AB79CEBD56FF4AF58BCCCF756ADF9FBDCC7CF5A7B`.

## Complementary silicon verification · ARCH-QUAL-016 and ARCH-QUAL-017

The earlier results below describe d992b2d. This follow-up uses the same
nominal silicon convention during elaboration, transport and intrinsic
capacitance. The model-specific constants and carrier-density fit follow
[BSIM3 temperature setup](https://raw.githubusercontent.com/ngspice/ngspice/master/src/spicelib/devices/bsim3/b3temp.c)
and [BSIM4 temperature setup](https://raw.githubusercontent.com/ngspice/ngspice/master/src/spicelib/devices/bsim4/b4temp.c).
Other devices retain their previous constants. No change to convergence
settings, model cards or comparison tolerances was needed for the grids.

| Grid | DC /336 before and after | Direct AC before → after /1,008 | Centered ngspice slopes before → after /1,008 | Internal after /1,008 |
|---|---:|---:|---:|---:|
| NMOS diagnostic | 336 | 867 → 1,008 | 817 → 1,008 | 924 |
| NMOS holdout | 336 | 985 → 1,008 | 985 → 1,008 | 1,008 |
| PMOS diagnostic | 336 | 895 → 1,008 | 849 → 1,008 | 924 |
| PMOS holdout | 336 | 1,002 → 1,008 | 1,002 → 1,008 | 1,008 |

Reflect DC potentials and threshold sign for PMOS and keep the AC drive
positive. Compare the signed real drain-supply response at 1 Hz only.
ngspice 47+ emitted one frequency for LIN 2 here. The second V2 sample
has no direct comparison. Real AC and centered comparisons use the same
1 pS + 0.01% criterion and overlap. All 214 prior NMOS centered misses
now pass, including 50 that already matched direct AC. The stricter
internal check still misses 84 level 49 zero-body points per polarity.
Do not count these as resolved. The fixed 1 MHz NMOS partition check
separately covers imaginary drain and source currents at XPART 0.

Run the geometry commands below with fresh directories and repeat with
-Pmos on both Measure-BiasGrid.ps1 and Test-GeometryGrid.ps1. The checker
requires fresh data including polarity and directS. Use -ReportGaps to
diagnose earlier model results with the updated harness. Rerun each
version with the same measurements. Compare-BiasGrid.ps1 pairs DC data
and groups by drain magnitude. The direct AC reference values, signal
names and centered references were unchanged across the paired runs.

### CMOS inverter

A matched 1.2 V inverter uses 350 cm²/(V s) for both channels, with no
voltage clamp or resistive load on the output. Each profile had 121/121
monotone, bounded samples and crossed half supply at the midpoint. Signed
supply current matched throughout. Output voltage matched 116/121 for
level 49 and 117/121 for level 54 with the stock reference. Peak absolute
error was 249.955 µV. The stock test deliberately returns failure.
With only the reference tightened to RELTOL 1e-8, ABSTOL 1e-15 A and
VNTOL 1e-10 V, both curves matched at every sample. Peak difference
fell to 0.221 µV. This demonstrates reference sensitivity and leaves the
nine stock mismatches open. Limits are 1 µV or 1 nA plus 0.01%.

Run these separately with fresh output directories.

```powershell
if (!(Test-Path -LiteralPath ./scripts -PathType Container)) { throw 'Run from V2' }
if (!(Test-Path -LiteralPath $stock -PathType Container)) { throw $stock }
./scripts/Test-BsimInverter.ps1 -Engine $exe -Ngspice $ng -Output $stock
```

```powershell
if (!(Test-Path -LiteralPath ./scripts -PathType Container)) { throw 'Run from V2' }
if (!(Test-Path -LiteralPath $tight -PathType Container)) { throw $tight }
./scripts/Test-BsimInverter.ps1 -Engine $exe -Ngspice $ng -Output $tight -RefinedReference
```

Updated release CLI SHA256
`FA0C425B40EC06C6804A29813CBB3CB5D2BF5BC4977445CD2DB8D399E2DEA693`.
Same oracle as below. CTest passed 19/19 including fuzz stress after
correcting the historical oxide expectation and adding ngspice checks.
LLVM CLI coverage before the final two charge assertions was 2,292/9,508
lines and 1,275/8,156 branches across the parser, semiconductor devices
and silicon header (2,022 assertions). Header alone covered 7/7 lines
and 2/2 branches. No managed or PowerShell coverage measured. A targeted
mutation reverting channel thermal voltage failed the NMOS 49 weak-inversion
test. Five malformed grids were rejected and the baseline failed the new gate.
Artifacts under the same root as below use gm-{n,nh,p,ph}2 for baseline,
suffix 3 for revised results, gm-charge-reference, gm-inv-final,
gm-inv-tight, gm-cov-final, gm-bad-data and gm-channel-mutant.

## Original NMOS geometry checkpoint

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
