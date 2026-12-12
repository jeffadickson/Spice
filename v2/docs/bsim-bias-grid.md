# Reduced NMOS profiles and time-domain checks

This record addresses ARCH-QUAL-006, ARCH-QUAL-007 and ARCH-QUAL-008.
The diagnostic deck generator is [Measure-BiasGrid.ps1](../scripts/Measure-BiasGrid.ps1).
The current and derivative results have separate interpretations. Positive
current is defined into the positive terminal of a voltage source. Accordingly,
a conducting NMOS normally gives negative drain supply current.

## Physical scope

The two reduced profiles use nominal silicon at 300.15 K. The parser supplies
family defaults before applying explicit overrides. The native device constructor
computes geometry constants once. The dual-number evaluator carries body bias
through threshold, channel current and charge, with the same local Jacobian
used for Newton and small-signal analysis.

| Mechanism | Level 49 | Level 54 |
|---|---|---|
| Nominal depletion density | NCH or NPEAK | NDEP |
| Surface potential if PHI omitted | Twice the Fermi potential | Fermi potential plus 0.4 V |
| Drain barrier and length attenuation at large normalized length u | Decays as exp(−u/2) | Decays as exp(−u) |
| Pocket length | NLX | LPE0 |
| Inversion transition | Weight of one half | MINV-dependent weight and VOFFL/L offset |
| Default series resistance, Ω µm | 0 | 200 |

The normalized length uses the effective channel length and a depletion depth
derived from oxide thickness and doping. DSUB controls drain barrier lowering.
DVT0, DVT1 and DVT2 control short-channel threshold rolloff. K3, K3B and W0
control the narrow-width correction. The default body coefficients are derived
from the depletion and substrate densities when neither K1 nor K2 is given.
An explicit K1 or K2 selects the manual coefficient path. Density values above
1e20 use the inverse cubic metre convention for NCH/NDEP. NSUB is in cm⁻³.
These defaults describe parsed netlists. A direct C++ caller supplying a
MosfetSpec owns its model parameters.

This is a bounded silicon approximation. It shares a reduced mobility,
velocity saturation, channel-length modulation and charge implementation.
The model omits full process binning, detailed bias limiting, other materials,
gate tunnelling, temperature-dependent depletion and many foundry switches.
Nominal junction depth, maximum reverse bias and source/drain density are fixed
at 155 nm, 3 V and 1e20 cm⁻³ for the default body and threshold calculations.
A passing derivative test cannot validate the entire compact model.

The family differences were checked against the ngspice
[BSIM3 setup](https://github.com/ngspice/ngspice/blob/master/src/spicelib/devices/bsim3/b3set.c),
[BSIM3 geometry](https://github.com/ngspice/ngspice/blob/master/src/spicelib/devices/bsim3/b3temp.c),
[BSIM3 evaluation](https://github.com/ngspice/ngspice/blob/master/src/spicelib/devices/bsim3/b3ld.c),
[BSIM4 setup](https://github.com/ngspice/ngspice/blob/master/src/spicelib/devices/bsim4/b4set.c),
[BSIM4 geometry](https://github.com/ngspice/ngspice/blob/master/src/spicelib/devices/bsim4/b4temp.c)
and [BSIM4 evaluation](https://github.com/ngspice/ngspice/blob/master/src/spicelib/devices/bsim4/b4ld.c).
The source snapshots guide the equations. The independent binary below
establishes the comparison values.

## Measurement procedure

Use VTH0=0.4 V, ETA0=0.08, ETAB=−0.07/V, oxide 4 nm and W=2 µm.
Each deck contains 24 isolated cells sharing only a perturbation source and
ground. The generator perturbs a single terminal at a time. The two remaining
terminals keep their specified DC bias. Run both sets separately.

| Set | L in µm | Vgs in V | Vds in V | Vbs in V |
|---|---|---|---|---|
| Diagnostic | 0.18, 0.50 | 0.4, 0.6, 0.8 | 0.05, 1 | −0.4, 0 |
| Holdout | 0.22, 0.35 | 0.5, 0.7, 0.9 | 0.1, 0.9 | −0.3, −0.1 |

Count each center current once, using the gate sweep. Agreement requires
absolute difference ≤ 1 nA + 0.0001 × |reference|. Form each DC derivative
by centered ±10 µV perturbations. Compare the real 1 Hz V2 current response
per volt against the V2 difference using 1 pS + 1e-6 × |slope| and report
absolute error against the ngspice difference independently. These are
low-frequency conductances. No capacitive phase accuracy is inferred.

Run in PowerShell with V2_ROOT, SPICE_CLI, NGSPICE_EXE and CODEX_ARTIFACT_ROOT
set to validated local paths. Use a separate output directory for every run.

~~~powershell
foreach($path in $env:V2_ROOT,$env:CODEX_ARTIFACT_ROOT){
    if(!(Test-Path -LiteralPath $path -PathType Container)){throw $path}
}
foreach($hold in $false,$true){
    $dir=Join-Path $env:CODEX_ARTIFACT_ROOT ("bias-"+[guid]::NewGuid().ToString('N'))
    if(Test-Path -LiteralPath $dir){throw $dir}
    New-Item -ItemType Directory -Path $dir | Out-Null
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
    & "$env:V2_ROOT/scripts/Measure-BiasGrid.ps1" -Engine $env:SPICE_CLI -Ngspice $env:NGSPICE_EXE -Output $dir -Holdout:$hold
}
~~~

## Results through af080d9

The baseline is 296131a. Both executables used the same input generator,
reference binary and tolerances. All 288 corresponding reference currents,
slopes and bias identities were checked for equality across runs. Current
statistics count the 96 distinct cell biases. Each group has 24 currents
and 72 derivatives. The first implementation with only profile defaults,
DIBL and inversion changes increased diagnostic mean absolute error to
20.53 and 31.18 µA. The final threshold implementation includes the
geometry and doping contributions described above.

| Set and level | Mean absolute error µA, before → after | Current passes, before → after | Mean absolute slope error µS, before → after |
|---|---:|---:|---:|
| Diagnostic 49 | 11.836 → 1.044 | 0 → 5 | 38.07 → 5.51 |
| Diagnostic 54 | 18.391 → 1.237 | 0 → 6 | 57.14 → 4.20 |
| Holdout 49 | 18.629 → 1.730 | 0 → 0 | 47.19 → 6.69 |
| Holdout 54 | 21.983 → 1.922 | 0 → 1 | 59.82 → 5.74 |

The 12 agreements all occurred at the lowest gate voltage of their grid.
All 288 AC slopes met the internal DC consistency check before and after.
Against ngspice, 274 slope errors fell and 14 grew. Of 96 absolute current
errors, 92 fell. The following four increased. All are at the lowest drain
voltage of their respective grids. Next evaluate low-field mobility and
series resistance independently with a drain sweep near zero. Preserve
the high-bias measurements as controls.

| Set | Level | L µm | Gate / drain / body V | Absolute error µA, before → after |
|---|---:|---:|---|---:|
| Diagnostic | 49 | 0.18 | 0.8 / 0.05 / −0.4 | 3.157 → 3.165 |
| Diagnostic | 54 | 0.50 | 0.8 / 0.05 / −0.4 | 0.599 → 1.225 |
| Diagnostic | 54 | 0.50 | 0.8 / 0.05 / 0 | 1.129 → 1.339 |
| Holdout | 54 | 0.35 | 0.9 / 0.10 / −0.3 | 2.919 → 3.435 |

### Verification scope

Windows x64, MSVC Release, built-in sparse solver. CTest passed 19/19,
including 173 public checks and the seeded malformed-input suites
(0x5EED2026). The targeted mutation removing the pocket voltage failed
the level 49 geometry check. No general mutation campaign. The managed
suite passed 137/137 with zero skips. Coverlet recorded 17,611/19,990 lines
and 5,864/8,580 branches across the four assemblies in the earlier report.
StrictDoc 0.30.4 read six files with 85 unique IDs and 106 resolved links.
LLVM 23.1.6 CLI-only instrumentation of circuit.cpp, semiconductor_devices.cpp
and spice_parser.cpp measured 2,871/10,964 lines (26.19%) and 1,123/9,276
branches (12.11%). The coverage run used the 173 public assertions. It excludes
the C++ RC test and the separate ngspice grids. No Linux, KLU or full
semiconductor qualification follows.

Use the build and coverage procedure in [qualification-progress.md](qualification-progress.md),
substituting core/circuit.cpp for analysis/analyses.cpp in the instrumented
source set. Raw evidence is under E:/Artifacts/Spice-gates-1797101399296
in bias-before, bias-final, bias-hold-before, bias-hold-final, bias-grid-01,
native-clang-threshold, results-grid and mutant-pocket. The source snapshots
are local in bias-grid-01. ngspice chose its default model versions and
warned about missing spinit. No ignored parameter warnings were admitted.
The generated grid files are diagnostics, with no original corpus credit.

| Executable | SHA-256 |
|---|---|
| Baseline | 7A22CE115F06C2258F3E2004D8CFE89364F7EF44153F53B09C026DB1B36DF26A |
| Revised | E399BA3F387731695F776FFEFE8F489E45DEEEC8695405D3851FB6114C1FFE81 |
| ngspice 47+ | 12BC57018AA5142D28065704D09BC6B06DA2A3886F7864CA042ED4824CCF910F |

## Low-field transport after abd6868

The old resistance correction divided current by effective drain voltage
plus 100 µV. That suppressed series loading at zero voltage, even though
the differential conductance there is finite. The revised device applies
series resistance to channel conductance before multiplying by voltage.
The mobility field uses the biased threshold. Body depletion, bulk charge
and the smaller velocity saturation root retain terminal derivatives.
XJ affects bulk sharing, separate from the fixed body coefficient depth.
The reduced profiles support WR=1, RDSMOD=0 and MOBMOD 1 (49) or 0 (54).
PRWG enters the resistance directly for 49 and reciprocally for 54.

Repeat the measurement procedure above with a fresh directory for each
engine, adding `-LowField` in place of `-Holdout:$hold`. Use
`./scripts/Compare-BiasGrid.ps1 -Before $baselineCsv -After $candidateCsv`
with the respective grid.csv files. The comparison pairs physical biases
and rejects duplicates, missing terminals, nonfinite data and changed
references. Reversing the row order passed and all four corruptions failed.

The added grid uses the diagnostic lengths and body voltages, gate 0.8
or 0.9 V and drain 0, 0.1, 1, 10, 50 or 100 mV. Cross default versus
disabled UA/UB/UC with RDSW 0 or 200 Ω µm, plus both nominal profiles.
Nominal repeats one control per family. The following counts exclude
those controls and separate zero voltage from current agreement.

| Set | Current passes | Mean absolute error µA | Errors increased |
|---|---:|---:|---:|
| Diagnostic | 11 → 10 of 48 | 1.140 → 0.683 | 15 |
| Holdout | 1 → 3 of 48 | 1.826 → 0.793 | 16 |
| Low field 49, nonzero | 0 → 18 of 40 | 1.428 → 0.041 | 0 |
| Low field 54, nonzero | 0 → 0 of 40 | 1.010 → 0.639 | 2 |

The four previous regressions now measure 0.109, 0.585, 0.894 and
2.121 µA in table order. All four remain outside tolerance. All 288
original AC derivatives remain internally consistent. At zero drain the
eight nominal drain slopes per family improved in every case. Mean
absolute error fell from 75.81 to 0.47 µS (49) and 121.27 to 28.10 µS
(54). Including all five profiles, 1,365 of 1,440 AC checks met the
unchanged ±10 µV difference criterion, up from 1,320. All 75 remaining
misses were at zero drain where the perturbation reverses orientation.
The separate ±10 nV reversal checks in tests/Qualification.ps1 passed
for both polarities and resistance settings at their selected bias.

A scratch BSIM4 trial used the inversion centroid from b4ld.c with
ADOS=BDOS=1 and derived flat-band voltage, applying the resulting series
oxide capacitance to transport only. Nonzero low-field error fell from
0.639 to 0.105 µA. All 24 high-drain errors increased, with mean error
rising from 1.200 to 2.261 µA on the diagnostic set and 1.139 to 3.153 µA
on the holdout. This trial remains excluded. Evaluate the centroid
together with saturation output conductance and channel-length modulation
before adopting it. These are generated observations and add no corpus decks.

### Transport verification

Baseline and oracle are the revised and ngspice executables above.
Release CLI SHA-256 is
`1FC1F015913ECFCF759F5138FDA4A0ABD6305B616ED971F5FEFFA5693AF07ABD`.
Under the evidence root above see bias-final, bias-hold-final, low-before,
transport-final, transport-hold-final, transport-low and low-field.
The separate trial uses centroid-trial, centroid-final, centroid-hold-final
and centroid-low. Use the preceding build and instrumentation procedure.

* MSVC Release CTest passed 19/19 including 226 CLI assertions and
  3,000 deck plus 1,500 SPEF/expression/ABI fuzz cases at seed 0x5eed2026.
* The baseline and one deliberate mutation restoring the voltage-dependent
  resistance suppression both failed origin-49-n-200 (mutant-transport).
* LLVM CLI qualification only across the three instrumented translation
  units covered 2,927/11,021 lines and 1,197/9,362 branches
  (native-clang-transport). PowerShell coverage was unmeasured.
* Existing .NET 11 binaries passed 137/137 with zero skips. Coverlet
  recorded 17,611/19,990 lines and 5,864/8,580 branches for the managed
  scope (results-transport). No broad mutation or endurance run was started.

## Adaptive RC

The 1 kΩ circuit in tests/m2b_parser_lte_cli_tests.cpp uses a linear 0–1 V
ramp of 0.1 time constant followed by a hold through seven time constants.
Scale C to give 1 ns, 1 µs, 1 ms or 1 s. Check every accepted point and
each chord midpoint against the closed form. Express current error in volts
by multiplying its magnitude by 1 kΩ. This is a convergence study of the
linear adaptive path. No nonlinear event or default-deck claim follows.

| Relative tolerance | Absolute V / A | Samples per case | Maximum equivalent voltage error at each scale |
|---|---|---:|---:|
| 1e-3 | 1e-6 / 1e-9 | 155 | 242.901 µV |
| 1e-4 | 1e-7 / 1e-10 | 462 | 27.504 µV |
| 1e-5 | 1e-8 / 1e-11 | 1,424 | 2.85353 µV |
