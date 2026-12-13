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

## Loaded inverter and nominal diffusion charge · ARCH-QUAL-019

The 1.2 V inverter drives 10 fF with 1 ns input ramps, a 2 ps requested
step and a 9 ns stop. A unit of delay is the interval from the input
midpoint to the subsequent output midpoint. Supply energy is the
trapezoidal integral of −1.2 times I(Vdd) on each simulator's own mesh.
The waveform gate linearly interpolates V2 onto all 4,520 ngspice points
per deck, using 1 µV or 1 nA plus 0.01% of the reference magnitude.

| Level | Falling / rising delay, ps | ngspice, ps | Energy, fJ | ngspice, fJ | Voltage matches | Supply current matches |
|---|---:|---:|---:|---:|---:|---:|
| 49 | 225.909 / 225.909 | 225.908 | 16.5862 | 16.5799 | 4312 | 3712 |
| 54 before | 239.698 / 239.698 | 265.601 | 16.5959 | 21.7348 | 3501 | 3383 |
| 54 after | 265.599 / 265.599 | 265.601 | 21.7388 | 21.7348 | 4315 | 3681 |

The strict trace gate **fails**. Maximum absolute voltage and current
differences are 58.24 µV and 3.565 µA (49), 59.72 µV and 3.057 µA (54).
Timing and supply energy are separate measurements. The two simulator
meshes differ. The fixed-reference experiment below separates sensitivity
to native step size from changing the ngspice grid.

### Frozen-reference refinement, 2026-12-12

V2 CLI from 762b8a6 (SHA256
`A550489D1AB95D85AA63473DAAC1B5DA0FC0F6B1DE18B49AF12082FD0BDD7EF8`).
Only V2's requested step changes. Each row tests 4,520 reference times.
Peak times are on the interpolated comparison grid.

| Level | Step ps | Voltage matches | Current matches | Peak µV | Peak µA | Current peak time ps |
|---|---:|---:|---:|---:|---:|---:|
|49|2|4312|3712|58.24|3.565|6000.2|
|49|1|4403|3732|16.23|2.120|1000.2|
|49|0.5|4388|3746|20.32|2.241|6000.2|
|49|0.25|4397|3769|21.35|1.502|1998.5|
|54|2|4315|3681|59.71|3.057|6000.2|
|54|1|4398|3711|15.49|4.547|1851|
|54|0.5|4386|3736|19.36|4.220|1851|
|54|0.25|4400|3748|20.32|3.456|1851|

All eight traces fail. At 2 ps the largest current errors occur immediately
after a ramp. At every finer step level 54 peaks inside the first ramp.
Check terminal charge currents around 1851 ps and compare independent
refinement of the reference mesh before attributing the discrepancy to
breakpoint restart or model equations. Keep the original tolerances.

Run the command below once per empty output directory. For refinements
add `-ReferenceDirectory $baseline -RefineNativeBy 2` (or 4 or 8), where
$baseline is the first output including reference.csv. A mismatch throws
after writing switching.csv. The slow duplicate ngspice run was stopped.
Replay used existing sw-junction ngspice 47+ outputs copied and hashed
at replay time in Spice-gates-1797101399296/switch-frozen2. These hashes
detect subsequent changes only. See frozen-grid-{1,2,4,8} for outputs.
Independently altering the deck, raw or log failed closed in all three
trials. PowerShell 7.7.0 recorded 99/102 nonblank, noncomment line
breakpoints (excluding brace-only starts) hit on 2x replay, see
replay-coverage/hits.csv. This is a breakpoint proxy, without branch
coverage or a new mutation or randomized campaign.

### Integration method diagnostic, 2026-12-13

With PowerShell 7.7 and the same CLI and frozen 2 ps references as above,
run the baseline command with a fresh empty output, adding
`-ReferenceDirectory $baseline -RefineNativeBy 2 -NativeMethod bdf2`.
Compare with `-NativeMethod default`. The reference deck is unchanged.
Files in scope-dec13/verify-default and verify-bdf2 contain the following
counts out of 4,520 per signal. All four comparisons still fail.

| Level | Native 1 ps | Voltage matches | Current matches | Peak µV | Peak µA |
|---|---|---:|---:|---:|---:|
|49|default|4403|3732|16.23|2.120|
|49|BDF2|4479|3737|9.50|2.350|
|54|default|4398|3711|15.49|4.547|
|54|BDF2|4482|3715|6.74|2.615|

At 1850, 1851 and 1852 ps the native level 54 supply current in µA is
−6.202, −2.088, −5.938 with trapezoidal integration and −4.211,
−4.079, −3.948 with BDF2. That alternation is method sensitive.
Both BDF2 current peaks in the error trace occur at 6000.2 ps, just
after the falling input ramp. Level 49 has a larger peak error with
BDF2. Do not switch the default or infer charge equation correctness
from the smoother trace.

### Independent reference refinement · ARCH-QUAL-019

On 2026-12-13, ngspice 47+ ran both 1 ps decks with OMP_NUM_THREADS=1,
`-n -b -o swNN.log swNN-control.cir` and a control section containing
run, set filetype=ascii, write swNN.raw all and quit. The first slow
attempt was stopped. The successful runs used redirected streams and
a 90 s per-deck timeout. The writer inserts empty separator lines.
The reader skips whitespace-only lines and still requires every value.

Replay scope-dec13/paired via Test-BsimSwitching.ps1 with the baseline
arguments above and `-ReferenceDirectory $paired -ReferenceStepPs 1
-RefineNativeBy 4 -NativeMethod bdf2` or `-NativeMethod default`.
The 2 ps default correctly rejected the 1 ps replay. See replay1-default
and replay1-bdf2. Native CLI SHA256 after relinking at fceb9b8 was
578BD729E246A77C74813D1DB0168055AA520DBFE9D153D1739A7F4AF1986CB9.

| Level | Native 0.25 ps | Voltage / 9020 | Current / 9020 | Peak µV | Peak µA |
|---|---|---:|---:|---:|---:|
|49|default|9018|7530|4.976|2.146|
|49|BDF2|9020|7530|3.954|1.761|
|54|default|9008|7484|4.722|1.859|
|54|BDF2|9014|7517|3.757|1.961|

All four full waveform gates still fail. Both BDF2 current errors peak
at 6000.1 ps. The 1 ps reference changes both sampling and integration,
so the results do not isolate a device-model defect. These are diagnostic
runs only. No PowerShell branch or line coverage was collected for the
method and grid options.

### Current after a source corner · ARCH-EQ-004 and ARCH-QUAL-019

Windows x64 MSVC Release, 2026-12-13. Before CLI SHA256
578BD729E246A77C74813D1DB0168055AA520DBFE9D153D1739A7F4AF1986CB9,
after C1C457EA33274F35CD7DE936BE596D15E1867B1D772AB6E613120F509D0E0BCA.
The reference at 6000.1 ps previously fell inside the first 0.25 ps
step after a change of slope. Interpolating across the current jump
smeared it. Nonlinear fixed BDF2 now resolves one nominal interval
with steps of 1, 1, 2, 4 and 8 sixteenths when the minimum permits.
This added 16 accepted steps over four corners, from 36,001 to 36,017
samples. Shared breakpoint collection now distinguishes corners
0.25 ps apart. The transient loop still has a stop-relative tolerance.

Against default ngspice 47+ at 1 ps with native 0.25 ps BDF2, each
row has 9,020 comparison points. Charge is delivered by Vdd, in fC.
Negative means returned to the supply. Integrate on each native mesh,
splitting at 4 ns. The values below are V2 / ngspice.

| Level | Peak current error before → after, µA | Current matches before → after | Falling charge | Rising charge |
|---|---:|---:|---:|---:|
|49|1.7614 → 1.6101|7530 → 7534|−3.965301 / −3.965330|17.781634 / 17.781762|
|54|1.9606 → 0.2794|7517 → 7521|−1.909060 / −1.909009|20.021216 / 20.021263|

Voltage matches stayed 9,020 and 9,014. For the same native output
and timestamps, changing only ngspice to Gear with maximum order 2
gave 8,950 and 8,939 current matches and 8,786 and 8,804 voltage
matches. The two references differed beyond the stock current bound
at 1,486 and 1,500 points. All 2,985 native misses against stock
occurred there. V2 missed both references on 70 and 80 points.
This comparison cannot assign fault to either tool. No trace passes.
The original 2 ps default replay retained 3,712 and 3,681 current
matches out of 4,520. No new corpus credit.

Reproduce from v2 with PowerShell 7.7, existing engine and ngspice
paths and distinct empty directories. Each mismatch throws after
writing switching.csv and paired CSVs. Run these comparisons separately.

~~~powershell
./scripts/Test-BsimSwitching.ps1 -Engine $exe -Ngspice $ng -Output $stock -ReferenceStepPs 1 -RefineNativeBy 4 -NativeMethod bdf2
./scripts/Test-BsimSwitching.ps1 -Engine $exe -Ngspice $ng -Output $gear -ReferenceStepPs 1 -RefineNativeBy 4 -NativeMethod bdf2 -ReferenceMethod gear2
./scripts/Compare-BsimMethods.ps1 -Stock $stock -Gear $gear
Invoke-Pester ./tests/InverterEdges.Tests.ps1
~~~

Actual runs replayed stock from scope-dec13/paired and Gear from
charge-dec13-1/gear via -ReferenceDirectory. Gear used OMP_NUM_THREADS=1
and reported missing spinit and zero-perimeter warnings. E: artifacts
under Spice-gates-1797101399296/charge-dec13-1 include stock1, gear1,
finalstock, finalgear and default2ps. Wrong method, mixed native traces
and mismatched reference deck were rejected.

CTest passed 19/19 after building with CMake --parallel 3 and running
ctest -j 3 --output-on-failure. The focused M2b parser/LTE/CLI binary
passed five cases including ramp current, grid, budget and closely
spaced events. The event test failed on the previous merge tolerance.
Clang 23.1.6 coverage for this suite with two instrumented translation
units was 489/676 lines and 279/478 branches in analyses.cpp, 655/2410
lines and 310/1566 branches in linear_devices.cpp. Pester 5.7.1 passed
3/3, covering 25/25 lines of InverterEdges.ps1, including 129 grids
(seed 121319). Changing the split, dropping interpolation or accepting
duplicate times each failed a test. No PowerShell branch data, full
runner coverage, native mutation or new general fuzz campaign.

In an ngspice-only diagnostic, setting CJSWS and CJSWD to zero also
removed inherited gate-edge capacitances. Delay dropped to 239.698 ps.
Removing only the gate edges gave 253.192 ps. Removing only bottom
density had no effect on this zero-area example. The before and after
comparisons use the unchanged original cards.

The native level 54 model now binds CJS, CJD, CJSWS, CJSWD, CJSWGS,
CJSWGD and PERMOD. It uses the nominal 1 V potential, 0.5 bottom and
0.33 edge grading, a single isolated finger and zero diffusion extensions.
Omitted PS/PD contribute one non-gate width. Explicit zero suppresses
the non-gate edge. PERMOD 1 removes the gate width from explicit positive
perimeters. Weff is used as WeffCJ. Nondefault potentials, grading,
separate width corrections, layout modes and temperature effects remain
outside this evidence. See ngspice [defaults](https://raw.githubusercontent.com/ngspice/ngspice/master/src/spicelib/devices/bsim4/b4set.c),
[geometry](https://raw.githubusercontent.com/ngspice/ngspice/master/src/spicelib/devices/bsim4/b4geo.c)
and [charge evaluation](https://raw.githubusercontent.com/ngspice/ngspice/master/src/spicelib/devices/bsim4/b4ld.c).

Run from V2 with a fresh empty artifact directory. A nonzero exit
preserves the summary and both sets of traces.

```powershell
if (!(Test-Path -LiteralPath ./scripts -PathType Container)) { throw 'Run from V2' }
if (!(Test-Path -LiteralPath $output -PathType Container)) { throw $output }
./scripts/Test-BsimSwitching.ps1 -Engine $exe -Ngspice $ng -Output $output
```

Release CLI SHA256 `A550489D1AB95D85AA63473DAAC1B5DA0FC0F6B1DE18B49AF12082FD0BDD7EF8`.
Same ngspice 47+ as below. CTest 19/19, including fuzz stress. All
12 zero-bias terminal capacitances agreed with independent ngspice 1 MHz
measurements. The isolated missing-M sidewall mutant failed scaled drain.
The 4,032 real AC values and associated three-point DC samples were
unchanged from gm-n4, gm-p4, gm-nh3 and gm-ph3 on replay. LLVM CLI
qualification passed 2,073 assertions and covered 3,460/11,385 lines
and 1,575/9,726 branches across circuit.cpp, spice_parser.cpp and
semiconductor_devices.cpp. No managed or PowerShell coverage collected.
Local evidence under the root below includes sw-traces, isol-sw,
sw-junction, junction-oracles, sw-grid-final, gm-jct-probe,
gm-junction-llvm and gm-junction-mutant.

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
