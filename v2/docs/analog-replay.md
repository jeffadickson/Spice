# Original analog and pole-zero replay

ARCH-QUAL-023 and ARCH-QUAL-024, compared to 4f078cb. The inputs are from
RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074. RSpice supplies the
fixtures, not the reference results. No upstream decks are redistributed.

| Suite | Baseline exits | New exits | Fully compared and within bounds | Disagree | Insufficient |
| --- | ---: | ---: | ---: | ---: | ---: |
| Selected Xyce analog inputs, 20 | 16 | 20 | 6 → 8 | 8 | 4 |
| ngspice inputs, 113 | 30 | 31 | 2 → 7 | 11 | 13 |

Exit counts use the same runner on both binaries. The previous 26/113
included four CSV export failures now retried with JSON. The old JSON
contained root counts only. Five newly verified PZ comparisons do not
mean five newly executing simulations.

* A trailing linear G multiplier fixes vccs_m (previously 12/48 wrong).
  Two previously rejected expression forms run. All four nonlinear G cases
  match 48/48 shared samples each, but ngspice adds internal G nodes and
  B currents. None count as fully mapped.
* Both level 2 JFET nested sweeps run. SA2108 matches 640/640. SA2109
  misses 33/640, including a drain current of 1.912889 versus 1.912651 mA
  at 1 V drain and zero gate bias. Investigate the source resistance and
  convergence before expanding the DC model. THETA is ignored by ngspice
  47+ and by this profile. No general JFET2 dynamic qualification.
* Other mismatches are the AC differential pair, NMOS1, PMOS1, NPN, PNP,
  RLC and CCCS ftest. The last starts at 1 A here versus 1e-18 A in the
  oracle for the literal 1A. Do not change suffix semantics globally
  without a dialect decision.
* simplepz previously required a nonexistent independent source. Its
  current port now yields a pole at -5e8 rad/s and an origin zero.
  Exact isolated-column deflation before QR recovers three missing
  multistage and four missing pz2 poles. filt_rc and pzt also match.
  The five plots contain 13 roots including repeats. The bridge-T
  multi-plot case is unverified. Ten cases lack a comparable single
  grid and three lack a usable oracle. There are 79 exit-3 cases and
  three solver failures (mosmem and two fourbitadder paths).

## Reproduction

Use PowerShell 7 from the checked repository root with an existing fresh
writable E: run directory $o, the pinned checkout $src and ngspice console
$ng. Use a VS developer shell. Review inputs before invoking ngspice,
which can execute control commands. Use separate output names on reruns.

```powershell
foreach($dir in $src,$o,'v2','v2/scripts',(Join-Path $src 'tests/ngspice')){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
$env:TEMP=$env:TMP=$o
cmake -S v2 -B "$o/b" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$o/b" -j 4
if(!(Test-Path -LiteralPath "$o/b" -PathType Container)){throw 'build'}
ctest --test-dir "$o/b" -j 2 --timeout 600 --output-on-failure
& ./v2/scripts/Select-AnalogCorpus.ps1 -Source $src -Destination "$o/replay"
foreach($set in @(@("$o/replay",'check20'),@("$src/tests/ngspice",'check113'))){
    $out=Join-Path $o $set[1]
    & ./v2/scripts/Run-OriginalCorpus.ps1 -Corpus $set[0] -Engine "$o/b/spice_v2_cli.exe" -Output $out -Ngspice $ng
    & ./v2/scripts/Compare-OriginalCorpus.ps1 -Run $out -Reference $out
}
```

Actual replay used previously generated ASCII RAW via separate -Reference
directories after checking SHA-256 of each input. Compare both AC components,
indexed nested DC rows in order (outer bias checked through mapped signals,
no independent RAW outer axis), and transient interpolation at oracle times.
Absolute bounds 1 µV or 1 nA plus 1e-4 times reference magnitude.
Root matching uses nearest unused root of the same type within 1e-6 rad/s
plus 1e-4 times magnitude. This greedy check can reject ambiguous clusters.

MSVC 19.44.35229 Release, built-in SparseLu (KLU absent). SHA-256:

* Baseline CLI 2313B7D548223F76094B0898D62B32A97FBF3DFDF5D52B8905F92BE63F2F64BC
* Tested CLI C66F4D7A0C0D06748C797DB2114A0FF554987E4984A1FC85D30A2F9DA21BC937
* ngspice 47+ 12BC57018AA5142D28065704D09BC6B06DA2A3886F7864CA042ED4824CCF910F

19/19 CTest targets passed, including 2110 public assertions plus 67 GMIN
checks and a rejection. Seed 0x5EED2026 for 3000 mutated decks, XOR
0xA5A5A5A5 for 1500 SPEF/expression/C ABI cases. One targeted DELTA
knockout was killed by the PJFET current assertion. No broad mutation run.
StrictDoc 0.30.4 SDReader parsed six requirement documents and generated
inventory check passed. LLVM 23 clang-cl /Od with profile generation and
coverage mapping on circuit, semiconductor_devices, spice_parser,
m2c_analyses and CLI main only, linked with release libraries (LNK4098
runtime warning). llvm-profdata merge and llvm-cov report for the 20
decks and six PZ inputs measured 4197/14620 lines (28.71%) and
1931/11548 branches (16.72%). This excludes scripts and other units.

## Control checks and hierarchy follow-up

ARCH-QUAL-025 and ARCH-QUAL-026, baseline e1e6007. Replayed the same
113 SHA-256 checked inputs from the pinned RSpice ngspice suite above.
The V2 run CLI completed 46, up from 31. All prior 31 had unchanged
comparison outcomes. There were 62 exit-3 rejections, three Newton
failures and two exit-1 control evaluation failures (xpressn-3 uses a
hierarchical identifier and temper-1 reads a device parameter).

The original ngspice batch runs supply seven numerical matches,
eleven disagreements and thirteen older insufficient comparisons.
The additional fifteen control programs quit without producing batch
RAW. They passed in their original form in both engines. For independent
signal evidence, Compare-ControlPoints.ps1 inserted only ASCII output
selection and a write of all signals immediately after the analysis
in separate ngspice copies. V2 always read the originals. All 261
reference components matched at the bounds above, with no missing
reference signals. These captures are separate from untouched RAW evidence.

| Additional examples | Components |
| --- | ---: |
| func-1 | 68 |
| ex1a, ex1b, ex2a, ex3a | 18 |
| scope-1, scope-2, scope-3 | 24 |
| ac-zero | 10 |
| bugs-1, binning-1 | 38 |
| minus-minus, xpressn-2 | 72 |
| global-1, model-scope-5 | 31 |

The CLI explicitly opts into control postprocessing. It reuses the native
parameter evaluator for a bounded scalar dialect rather than adding a
second arithmetic parser or linking an external shell. Only one unconditional
OP or one entirely real AC point is supported for these checks. A ramp
accepts vector(n) or a scalar offset plus vector(n), zero-based, up to
4096 entries. Quoted set names are local substitutions only. Limits
include 16 nested blocks, 2048 source lines and 20000 instructions
including loop iterations. Multi-plot controls, general vector algebra,
device attributes, arbitrary Nutmeg scripts and complex checks remain open.
Parser-only consumers without this adapter reject these programs.
The scope fix restores touched names on instance return. It does not
establish complete lexical scoping across dialects.

Reproduce using the setup and checked paths above, a fresh output
directory and the same trusted inputs and relative library files.

```powershell
$corpus=Join-Path $src 'tests/ngspice'
if(!(Test-Path -LiteralPath $corpus -PathType Container)){throw $corpus}
& ./v2/scripts/Run-OriginalCorpus.ps1 -Corpus $corpus -Engine "$o/b/spice_v2_cli.exe" -Output "$o/final" -Ngspice $ng
& ./v2/scripts/Compare-OriginalCorpus.ps1 -Run "$o/final" -Reference "$o/final"
& ./v2/scripts/Compare-ControlPoints.ps1 -Corpus $corpus -Run "$o/final" -Output "$o/capture" -Ngspice $ng
```

The measured release replay used the preceding same-hash ngspice batch
directory for -Reference and fresh captures for the 15 new cases. MSVC
Release CLI SHA-256 91A3DAB4254BD87F946E89B3E8B4E397FD55DFF1B3A9E3F5C9C79D68F21A0C11.
19/19 CTest targets passed, with 2131 public assertions, 67 junction
checks, one junction rejection and the same seeded fuzz suites above.
A targeted zero-based to one-based vector mutation failed the loop test
with exit 1 and no JSON. No broad mutation campaign. StrictDoc 0.30.4
parsed all six documents. Inventory check passed.

LLVM 23 clang-cl /Od instrumentation as above on main.cpp, control_checks.hpp
and spice_parser.cpp only. Qualification.ps1 and two nested-library replays
covered 34.34% lines and 26.38% branches combined, including 94.79% lines
and 73.11% branches in control_checks.hpp. The mixed LLVM profiling link
emitted LNK4098. No PowerShell or full-engine coverage implied.

## Ordered analysis controls and MOS level 6

ARCH-QUAL-027 through ARCH-QUAL-029 extend the dc6c3c4 baseline.
The run command now consumes successive unconditional OP, real AC and
single-axis DC plots in order. Use JSON for multi-analysis results.
The control_plots array is ordered like the analyses. Names bind to the
current plot, with separate _im AC columns. Complex control arithmetic,
nested control sweeps and conditional analyses are rejected. Named values
survive transitions. compose values, pointwise expressions, scalar
broadcast, vecmin and vecmax support sweep checks. Non-scalar conditions
require reduction. nint selects the even neighbour at ties across parameter,
behavioral and control evaluation. round retains half-away semantics.

Read-only attributes on fixed elaborations are @model[is] in amperes for
diodes, @r1[resistance] in ohms, @c1[capacitance] in farads and
@l1[inductance] in henries. TEMP and PARAM sweeps reject attribute reads
because elaboration can change at each point. The resistor TCE factor is
1.01 raised to TCE times the temperature difference in degrees Celsius,
taking precedence over the polynomial temperature coefficients.

### Breakdown of the 22 unsupported MOS decks

| Family | Original analyses | Outcome and next dependency |
|---|---|---|
| MOS6 | Two transient inverters | Both now execute. simpleinv misses 264 of 1,570 values, mos6inv misses 5,845 of 13,860. |
| BSIM1 and BSIM2 | One 501-point DC gate sweep per family | Levels 4 and 5 still need dedicated models. |
| BSIM3 SOI FD, DD and PD | Four DC decks per family | Levels 55, 56 and 57 need floating and tied body terminals, back gate coupling, internal state and derivatives. |
| Same SOI families | RampVg2 and ring51 per family | Six transient cases also need charge history. Two ring51 reference runs timed out. |

The MOS6 channel evaluates the KC/NC saturation law and KV/NV knee in
effective geometry with body bias, channel modulation and analytic
derivatives. The five-point analytical DC test includes the linear and
saturation regions. A local mutant dropping the quadratic factor failed
at 0.5 V. Shared junction and overlap terms do not establish intrinsic
charge parity. No SOI or earlier BSIM deck was mapped onto a bulk model.

Reproduce with the PowerShell replay above and the same pinned inputs.
The reference run used full113 with -Ngspice, followed by round113
with the final engine against the same SHA-256 checked references and
roundcapture for the supplementary writes. The original ngspice-47+
batch returned zero on 106 decks, errors on three XSPICE digital decks
and 30-second timeouts on DD/PD ring51 and both MESA cases. Supplemental
plots are separate evidence from instrumented copies. Compare at relative
1e-4 plus 1e-6 V or 1e-9 A. At 40 C temper-2 gave 0.4052204576 V on
node 2 versus 0.4053120304 V, despite the deck's own ratio check passing.
temper-1 reads 1027 A for model IS and passes its check, but the additional
ngspice v(all) column remains unmapped.

The final Release run completed 57/113 versus 46/113. All 46 prior
successes retained their original batch comparison outcomes. There
were 53 rejections and three solver failures. Original batch RAW supplied
seven matches and 13 mismatches, including both new MOS6 executions.
Of the other 37, 24 were control captures across 26 plots and 767
compared values. 22 matched every reference vector, one mismatched
and one lacked a mapping. Thirteen remain without numerical evidence.
Hierarchical current mapping removes a redundant type prefix only when
the device leaf agrees and the native column exists. Reject duplicate
mappings. New fully matching supplemental cases were asrc-tc-1 (18),
asrc-tc-2 (24), log-functions-1 (14), special-names-1 (9), xpressn-3
(290), temper-3 (20) and temper-res-1 (60).

Local artifacts under E:/Artifacts/Spice-V2-plots-dc6c3c4-1797301153501.
SHA-256 digests for reproducibility

- Release CLI 5A4CC07FE6026838A5721AA14938D3F131BA424D9C5C62A405E003881D268159
- ngspice 12BC57018AA5142D28065704D09BC6B06DA2A3886F7864CA042ED4824CCF910F
- round113/comparison.csv DA88D86BF4DA8F14FCEC53A2758420677A6B8BD6D082E990AE017A5ADAF75D23
- roundcapture/capture.csv 26AE9EFDB688FB0DC2D44884712536A8CCA8DC32168DFE1F063B8AEB2C344711

CMake Release -j 3 and CTest -j 2 --timeout 600 --output-on-failure
passed 19/19 targets, including 2152 public assertions, 67 junction
checks and a rejection, plus the seeded fuzz suites described above.
StrictDoc 0.30.4 parsed six documents. One targeted mutation as above,
no broad mutation run. LLVM 23 profiling as above on circuit.cpp,
semiconductor_devices.cpp, expr_vm.cpp, spice_parser.cpp, main.cpp
and control_checks.hpp using Qualification.ps1 and the eleven new decks
covered 45.31% lines and 31.77% branches combined, 94.81% and 76.42%
respectively in control_checks.hpp. The profiling build emitted LNK4098.
PowerShell and other engine units were outside this measurement.

## SOI qualification and incremental MOS6 charge

ARCH-QUAL-030 and ARCH-QUAL-031, baseline 7cbe43a. All 113 original
inputs matched the previous SHA-256 inventory. With the optional modules
71 completed (+14), 35 were rejected, six failed numerically and one
timed out. No previous completion was lost. Batch RAW gave 14 matches
(+7) and 20 mismatches. Of the 37 other completions, 22 agreed in
separate control captures, one mismatched, one lacked a mapping and 13
lacked sufficient evidence. The ngspice-47+ batch returned 107 zero exits,
three digital failures and three timeouts (DD ring51 and two MESA decks).

### Device reuse boundary

The previous standalone model trials tested single layouts. Wrapping a
complete ngspice process would not exercise V2 assembly, Newton, charge
history or numerical integration. The optional Windows x64 modules build
only the selected Berkeley device sources from the official ngspice tree
https://git.code.sf.net/p/ngspice/ngspice at
e8285746c73a8229cf922487c8ccfcf6bea61bce. The kernel and include paths
were clean. No upstream binary or source is redistributed. Keep the
upstream notices and consult its COPYING and individual file terms before
distributing any compiled modules. Only load trusted native libraries.

The checked host directory selects b3soifd.osdi, b3soidd.osdi and
b3soipd.osdi for levels 55, 56 and 57. Default builds without that setting
still reject these cards. The adapter converts the device Newton stamp to
F = Gx - rhs and exports Q and the imaginary admittance at one radian
per second as dQ/dV. The negative debug mode has its own upstream
static diagnostic path. V2 owns the circuit and integration. Agreement
checks integration of shared device equations, not their independent
physical correctness. The modules are limited to the tested topology
(floating FD or DD/PD body, ideal FD/DD ties, resistive PD ties).
Extra series and thermal nodes, arbitrary debug options, noise and
other platforms are unqualified. Keep this a qualification adapter.

| Original SOI analysis | FD | DD | PD |
|---|---|---|---|
| t3 | agree | 28/16254 misses | agree |
| t4 | agree | agree | 3846/14949 misses |
| t5 | agree | agree | agree |
| inv2 | 5/2259 misses | 20/2761 misses | 13/2761 misses |
| RampVg2 | 569/54537 misses | Newton failure | 69/2058 misses |
| ring51 | Newton failure | Newton failure | 30 s timeout on combined DC/transient |

Seven complete DC sweeps agreed across 93,216 values. For PD t4, at
1.5 V gate and 0.5 V external bias the internal body was 0.49999998 V
in V2 and 0.02304620 V in the reference. The reference showed zero
contact current and the same body potential across multiple contact
biases. Investigate fifth-terminal binding before changing the body law.
For PD RampVg2 the saved VBS is computed from internal body minus source,
not the limited diagnostic node. No tolerance changes.

The separate SOI gate AC test compared 364 components across three
seven-point sweeps (1 kHz to 1 GHz), all within bounds, plus nine
negative cases. This is additional evidence outside the 113 originals.
The native MOS6 Meyer implementation averages the endpoint capacitances
against the last accepted state. Mismatch counts fell from 5845 to
4182 of 13860 for mos6inv and 264 to 245 of 1570 for simpleinv.
Both still fail. A separate 1 MHz MOS6 check with default overlaps
also missed 3/8 components (reference branch currents were zero).
Analytical tests isolate the saturation capacitance with zero overlap.
History restart, reverse operation and rollback need dedicated checks.

### Reproduction and evidence

Use the same reviewed corpus and a fresh existing E: output folder,
a configured MSVC x64 developer PowerShell and the absolute paths
defined above. Build the CLI with CMake Ninja Release, -j 4. Only use
a dedicated output directory because intermediate objects are reused.

~~~powershell
foreach($dir in $corpus,$run,$ngSource,'v2/scripts','v2/tests'){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
$env:TEMP=$env:TMP=$run
& ./v2/scripts/Build-SoiQualification.ps1 -Source $ngSource -Output $run
$env:SPICE_V2_SOI_OSDI_DIR=$run
& ./v2/tests/SoiQualification.ps1 -Corpus $corpus -Engine $cli -Provider $run -Ngspice $ng -Output $run
& ./v2/scripts/Run-OriginalCorpus.ps1 -Corpus $corpus -Engine $cli -Output "$run/full" -Ngspice $ng
& ./v2/scripts/Compare-OriginalCorpus.ps1 -Run "$run/full" -Reference "$run/full" -Corpus $corpus
& ./v2/scripts/Compare-ControlPoints.ps1 -Corpus $corpus -Run "$run/full" -Output "$run/control" -Ngspice $ng
~~~

Local E:/Artifacts/Spice-V2-SOI-7cbe43a uses full for fresh reference
runs and verified for the final native rerun following the diagnostic
charge fix. SHA-256 digests

- CLI 040D470CEB0C10D422D74B542C80D7D076ADEB1BF7B96580410D49658CD3A050
- verified/comparison.csv E9825959FF8E23AD8EB1F324D1FC6BF0C25858B52A139869B770D5A4C03F3DE9
- control/capture.csv 26AE9EFDB688FB0DC2D44884712536A8CCA8DC32168DFE1F063B8AEB2C344711

CTest -j 2 --timeout 600 --output-on-failure passed all 19 targets,
including seeded fuzz suites, 2169 CLI assertions, 67 junction checks
and one junction rejection. A targeted mutation halving the saturation
capacitance failed the susceptance test. No broad mutation run.
StrictDoc 0.30.4 parsed six files. LLVM 23 profiling as above on
semiconductor_devices.cpp, spice_parser.cpp and main.cpp covered
40.91% lines and 30.20% branches (Qualification.ps1 plus FD t3, DD t4,
PD RampVg2 and the two MOS6 originals). Separate instrumentation of
SoiQualification.c during the AC suite covered 84.28% lines and 69.32%
branches. Profiling links warned LNK4098. No upstream kernel, script or
whole-engine coverage claimed.

### SOI body and transient recovery, Meyer resolution and conditional checks

ARCH-QUAL-032 through ARCH-QUAL-034 build on 08f7697. The same 113
deck hashes produced 73 native completions (previously 71), 34 rejections,
five numerical failures and one 30 s timeout. Both additions are executions.
Results below distinguish full RAW comparisons from supplemental captures.

- The PD kernel consumes D G S E B T P in positional order. When P is
  absent its setup creates an internal floating body. At Vg = 1.5 V,
  Vb = 0.5 V, the t4 internal voltage is 0.0230461963 V and I(Vb) is zero.
  Substituting the previous adapter that bound node five to P reproduces
  3,846 errors in 14,949 values. All three t4 sweeps now agree on 42,129
  values and the three gate AC fixtures agree on 364 components. No
  seven-terminal contact or independent device-equation claim.
- DD RampVg2 previously stalled at t = 0. A diagnostic row was one Newton
  iteration behind the physical solution. After a failed solve the retry
  rolls back trial state, seeds prescribed voltages and allows finite
  voltage-limited OSDI steps across a temporary residual increase. The final
  full step and residual and update gates still apply. The original DD ramp
  finishes 1,001 steps to 1 ns with 2,304 misses in 55,566 comparisons.
- Fixed trap with incremental Meyer charge limits growth after a source
  corner and retries large node swings before history commit. The 0.1 V
  subdivision threshold is a heuristic with a minimum-step floor. It adds
  work and does not establish an error bound. Simpleinv misses fell from
  245 to 230 of 1,570 and mos6inv from 4,182 to 4,063 of 13,860. Both
  remain mismatches. An exploratory adaptive run reached the LTE floor.
- The original nested if-elseif program uses both equality spellings, an
  inline dollar comment, branch current and redirected print. Both engines
  pass the 300 ohm assertion. V2 captures print in stderr without writing a
  deck-selected path. The branch vector follows positive-terminal current.
- DD and FD ring51, both fourbitadder paths and mosmem fail Newton recovery.
  PD ring51 exceeded the native time budget. The ngspice reference had four
  30 s timeouts. Only PD ring51 finished on a 180 s retry. DD ring51 and
  both mesa12 variants remain timeouts. Three XSPICE commands exited 1.

Raw evidence stays in E:/Artifacts/Spice-V2-soifix-08f7697. Use the
preceding provider build and replay procedure with reference for fresh
ngspice output and full for the final V2 rerun. Retry timed-out oracle
commands with unchanged arguments and a 180 s cap, preserving partial
outputs. The comparator uses 1e-4 relative plus 1e-6 V or 1e-9 A.
The CLI used for the replay was preserved as verified-cli.exe before
relinking test dependencies. SHA-256 digests

- CLI 8FE45FF37B0DA5C20A291E1AC21D4A4BDCD03D1B0765E68C7AAB7BE4D9754A3A
- ngspice 12BC57018AA5142D28065704D09BC6B06DA2A3886F7864CA042ED4824CCF910F
- full/runs.csv 025609FF84304CE4FAD19902B92181AE9EE925CD72EA13570006A790A5A5FE01
- reference/runs.csv 8AD211DC928C720D6786B433E73010D0A70251BB19F4FCF10EE725935617BFEB
- full/comparison.csv 3B026606193CEB5194FD7D7702E896268E8FF728DA20472CFF0A9BA9DFE922FA
- control/capture.csv 8031D83B38B6588DD882EDE5846FD108ABCEB2470C8CAE6C069D139EC669885B

Original RAW results were 15 agreements (previously 14), 20 mismatches
and 38 completed decks without usable original RAW. Of those 38, separate
instrumented control captures yielded 23 agreements (previously 22),
one mismatch (temper-2), one unmapped (temper-1) and 13 without capture.
The newly captured conditional matched both OP values. No prior RAW
agreement was lost. On simpleinv and mos6inv the cost rose from 301
accepted steps each to 425 and 903 with 108 and 733 rejections respectively.
This calls for better step prediction and device-local error estimates.

StrictDoc 0.30.4 SDReader parsed all six requirements files. The focused
Qualification.ps1 branch and MOS6 blocks passed 72 assertions in Release.
SoiQualification.ps1 passed the six comparisons, nine invalid inputs and
the DD ramp completion check. Restoring the old PD binding was the targeted
mutation. No broad mutation run. LLVM 23 profiling of the focused checks and
deck probes across analyses.cpp, newton.cpp, spice_parser.cpp and
control_checks.hpp measured 28.82% lines and 19.13% branches. The separate
instrumented provider with the previous host covered 84.38% lines and
70.79% branches of SoiQualification.c. Profiling links warned LNK4098.
No script, vendor kernel or whole-system coverage measurement.

CTest -j 2 --timeout 600 --output-on-failure -E public_qualification
passed 18/18 targets including the 3,000 mutated input suite (seed
0x5EED2026). Only the focused public CLI blocks above were rerun.
The test build depended on the running CLI and hit LNK1104. Serializing
the relink after the native replay resolved it. A separate PD ring51
run with verified-cli.exe and the original deck also timed out at 240 s.

### Nonlinear startup and SOI ring51 (ARCH-QUAL-035, ARCH-QUAL-036)

Base 88fb63ce, Windows x64 MSVC 19.44 Release, ngspice-47+.
The 113 original path/hash pairs match between native and reference.
RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074 source review in
crates/rspice-core/src/engine/convergence/continuation.rs identified
staged Gmin, adaptive source stepping and pseudo-transient recovery
ending in a physical solve. In rspice-core-devices/src/device/mosfet/b3soi,
fd.rs uses an algebraic body, dd.rs separates the DC SmartVbs clamp
from transient charge and pd.rs documents DC limitations. This informed
the fallback and device-mode checks. No new RSpice timing or parity claim.

After existing recovery, the solver can relax zero-history DC equations
toward previously accepted voltages. It starts at 10 mS and limits retries
to 96 stages and 1 S. Each successful publication still requires the
unmodified circuit. Positive-time SOI derivatives use the kernel transient
stamp minus its conductive stamp, divided by a probe rate of 1e12/s.
The actual timestep and accepted charge remain host responsibilities.
The qualification adapter uses ngspice kernels at
e8285746c73a8229cf922487c8ccfcf6bea61bce, so this exercises integration
against a related implementation.

| Original input | Native result | Comparison |
| --- | --- | --- |
| general/mosmem | 102 samples through 2 us | 1,165 of 1,950 outside bounds |
| general and transient fourbitadder | 8 samples through 6 ns each | 9,071 of 15,930 outside per file |
| DD ring51 | OP solved, failed first transient step down to 1 fs | ngspice 3,450 rows |
| FD ring51 | 30 s timeout, extended probe finished 50 ns with 1,279 accepted and 633 rejected steps | 136,094 of 228,180 outside, all signals mapped |
| PD ring51 | 30 s timeout, extended probe finished 201 DC points and 2,447 transient samples | ngspice 201 DC and 6,229 transient rows |

Extended probes bring the execution total to 78/113. With the same
provider directory, run the CLI on the original FD ring with --csv
and --json, and PD with --json only. Allow more than the 30 s gate.
FD took about 261 s and PD about 727 s by output file timestamps.
PD reported 2,446 accepted steps and 1,217 rejections. Multi-analysis
CSV is unsupported, so the PD summary establishes execution only.
The two adder files have identical SHA-256. At the first sample, memory
V(5) was 2.66872416 V versus 2.66851127 V, adder V(9) 0.01783838 V
versus 0.01783980 V. Both meet the voltage bound. Throughout, the
comparison uses 1e-4 relative plus 1 uV or 1 nA absolute. The FD kernel
logged a NaN diagnostic during recovery. The accepted trace was finite.
DD smaller startup steps and an exploratory derivative approximation
did not resolve the update failure. Neither is a qualified fix.

30 s native totals moved from 73 to 76 completed, with 34 rejected,
one numerical failure and two timeouts. Original RAW agreement stayed
at 15 with 23 mismatches and 38 completions lacking usable original
RAW. Separate control capture still gave 23 agreements, one mismatch,
one unmapped and 13 unavailable. The reference including extended
DD and PD retries had 108 zero exits, three nonzero XSPICE exits and
two mesa12 timeouts. No new waveform agreement.

Reproduce using the checked paths from the SOI workflow above with
fresh output children on E: and a Release build of v2. Build the SOI
providers with Build-SoiQualification.ps1 before running and point
SPICE_V2_SOI_OSDI_DIR to their directory. The oracle pass used the
previous CLI for its discarded native side. For timed-out ring references
run ngspice -n -b -r with the same original input in its own directory
and record the actual exit in the reference table.

```powershell
& ./v2/scripts/Run-OriginalCorpus.ps1 -Corpus $corpus -Engine $cli -Ngspice $ng -Output "$run/ref"
& ./v2/scripts/Run-OriginalCorpus.ps1 -Corpus $corpus -Engine $cli -Output "$run/native"
& ./v2/scripts/Compare-OriginalCorpus.ps1 -Run "$run/native" -Reference "$run/ref" -Corpus $corpus
& ./v2/scripts/Compare-ControlPoints.ps1 -Run "$run/native" -Corpus $corpus -Output "$run/control" -Ngspice $ng
& ./v2/tests/NonlinearStartup.ps1 -Corpus $corpus -Engine $cli -Output $run
& ./v2/tests/SoiQualification.ps1 -Corpus $corpus -Engine $cli -Provider $run -Ngspice $ng -Output $run
```

CTest -j 2 --timeout 600 --output-on-failure -E public_qualification
passed 18/18 including 3,000 mutated inputs with seed 0x5EED2026.
StrictDoc 0.30.4 parsed six documents. The startup regression checks
bias, time, stimuli and failure without publication for impossible KCL.
The previous CLI fails the memory case with exit 4. No broad mutation
campaign or full public suite. Focused SOI qualification on the probe
passed three DC and three AC comparisons (42,129 values and 364
components), nine negatives and DD RampVg2 execution. The extended
probe relinked the same newton.cpp with unchanged prior Release objects.
LLVM 23 focused profiling measured newton.cpp 84.53% lines and 67.68%
branches, SoiQualification.c 82.08% and 68.69%. Profiling links warned
LNK4098. Scripts, upstream kernels and whole-system coverage unmeasured.

Local evidence in E:/Artifacts/Spice-V2-convergence-88fb63c, SHA-256

- b/spice_v2_cli.exe B47FDDD1969F3DCD61DBD2EB35FDA9CC900F6A8405E71707B357AF6BDDB59A40
- probe.exe 6153FFBBBE8A0763E12E49CE3C9D7358F8ACC4C5F27778C4CF4BFF65E980C83F
- ngspice_con.exe 12BC57018AA5142D28065704D09BC6B06DA2A3886F7864CA042ED4824CCF910F
- native/runs.csv 49B749B874FFA643D1AFB270DF90591C5623A0F11B65D1ABC9C7322FA67A0899
- ref/runs.csv C288567B507A3C4B34A01D1AF404D912D20DFEAAB7EBE9B73BB30CF19C776EFE
- native/comparison.csv EAAA33FF433D9A8678122D1BD93481A20838CF8EE8AA873F0324DEE4BAE192DF
- control/capture.csv 8031D83B38B6588DD882EDE5846FD108ABCEB2470C8CAE6C069D139EC669885B
- probe-bsim3soipd__ring51.json 9BBD3726D6AD8A438A5A4A8F89774A81301FF110410761EC43010B79CDD4C7BA
- probe-bsim3soifd__ring51.csv 571A3B07903CE79A05CFFA54622BFB568B8F20907C575CB54A06BD589F4CC1DC

### DD charge conditioning and RC accuracy (ARCH-QUAL-037 and ARCH-QUAL-038)

Base 0c19083, Windows x64 MSVC 19.44 Release. Reuse the SOI workflow
above with a fresh build directory and output root. The reviewed source
trees remain unmodified. This is a qualification-only ngspice-derived
provider. Rebuild with Build-SoiQualification.ps1 to pick up the new DD
algebra. The build checks the pin and four source expressions, then
compiles a local b3soiddld.generated.c. No vendor source is checked in.

Source review at RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074

- crates/rspice-core/src/engine/transient/truncation.rs uses
  per-device charge divided differences. Compare ngspice e8285746
  src/spicelib/analysis/cktterr.c and dctran.c for integration order,
  startup and breakpoint timing. No RSpice execution or timing claim.
- crates/rspice-core-devices/src/device/mosfet/b3soi/dd/eval.rs
  explains cancellation in the depletion partition and substrate moment.
  For a surface potential phi and increment v, compute the square-root
  difference as v divided by the sum of roots. Expanding the third and
  fifth powers in this increment prevents loss of the small residual.
  The rounded kernel coefficient 0.6666666666 matters even at low bias.
  We change the charge values in DD CAPMOD 3 while retaining the original
  kernel derivative stamps. This leaves derivative consistency as a
  qualification limit. No tolerance or Newton iteration change.

The default trap controller for linear RC circuits with an omitted
SPICE pulse rise and operating-point startup now uses capacitor charge
differences, BE startup/restart and balanced final intervals. The
estimator uses interval-average currents, 1e-3 relative, 1 pA absolute,
10 fC charge floor and a truncation multiplier of seven. This is a
bounded subset, not general device LTE or deck option handling.
The original general/rc.cir progressed from 125 misses to one remaining
current miss before balancing, then zero across all 86 times and 258
signal values, with one rejected step. Independent analytic ramp and
KCL checks cover three time scales on dense and sparse LU.

The previous DD oscillator failed on its first step. The extended
run now reaches 50 ns with 1,290 accepted steps and 639 retries.
The provider logged a GbPtr NaN diagnostic during recovery. Verify
the accepted trace separately. The CLI comparison now recognizes the
extra MOS prefix in hierarchical ngspice body names. Without that
mapping 104 internal signals were omitted from comparison. The external
signals alone already missed 94,887 of 207,000 checks.
With all 164 signals mapped, an independent C# interpolation check
found 447,539 misses in 565,800 comparisons (3,450 reference times).
The bounds were unchanged at 1e-4 relative plus 1 uV or 1 nA. The
Release binary reproduced the extended diagnostic CSV byte for byte.

All 113 original hashes matched the fresh ngspice-47+ pass (108
zero exits, three XSPICE errors, two mesa12 timeouts). In 30 s per
native invocation, 76 completed, 34 were rejected and all three SOI
rings timed out. Original RAW agreements rose from 15 to 16 with no
losses. There were 22 mismatches and 38 completions without a usable
original RAW. Separate instrumented control captures were unchanged
at 23 agreements, one mismatch, one unmapped and 13 unavailable.
DD takes the fresh execution count to 77 when extended. FD and PD
completed on the previous extended run only. They were not repeated
beyond 30 s here.

Repeat with SPICE_V2_SOI_OSDI_DIR set to the provider build directory.
The oracle-only pass used the original runner with the discarded
native invocation omitted and a 440 s ring timeout. The ordinary
native runner keeps its 30 s bound. For the extended comparison use
Compare-Grid from Compare-OriginalCorpus.ps1 with the saved CSV, the
matching bsim3soidd__ring51.cir.raw and original deck text.

```powershell
& ./v2/scripts/Run-OriginalCorpus.ps1 -Corpus $corpus -Engine $cli -Output "$run/final"
& ./v2/scripts/Compare-OriginalCorpus.ps1 -Run "$run/final" -Reference "$run/ref" -Corpus $corpus
& ./v2/scripts/Compare-ControlPoints.ps1 -Run "$run/final" -Corpus $corpus -Output "$run/finalcontrol" -Ngspice $ng
& $cli run "$corpus/bsim3soidd/ring51.cir" --csv "$run/final-dd.csv" --json "$run/final-dd.json"
& ./v2/tests/SoiBodyMapping.ps1 -Output $run
```

CTest -j 2 --timeout 600 --output-on-failure -E public_qualification
passed 18/18, including 3,000 fuzz cases (0x5EED2026). The full public
suite was excluded. SoiQualification.ps1 passed all six comparisons
(42,129 DC values, 364 AC components), nine negatives and DD ramp
execution. Four body mapping tests include wrong path, leaf and value.
The prior solver failed the RC regression. Removing the rounded
coefficient correction failed the small-increment test. No broad
mutation campaign. StrictDoc 0.30.4 read all six documents.
LLVM focused coverage from the ten M2a tests measured analyses.cpp
66.67% lines, 50.87% branches and SoiCharge.h 15/15 lines with no
instrumented branches. Scripts, upstream code and system coverage
were not measured.

Local E:/Artifacts/Spice-V2-accuracy-0c19083 evidence, SHA-256

- b/spice_v2_cli.exe 6C0360562FC745D486AC0E6B4E857D44F4DC7E8A2F9F831EE643AD693B0BD330
- b3soidd.osdi 9390A8EE5976DDC37EF100C6F646A16A8E6F7C7C0E95972D9D0FD331813BFF9F
- generated DD kernel CFE533FB10A6E1639AD320288AC0D0D35D3B4B643E39F3900ED9EBFFC39682AA
- final/runs.csv 5DDE0C2BC19F504A74069CE49854F0094CBB6A578C57364D084285031BD98452
- ref/runs.csv 7307F1C79A6898E86441720113A64C167B579622471656665DA58A0771B5E213
- final/general__rc.cir.csv 51F8E4FDC0E68A272A8D6175EDF61CDE26CC495C024C31EFBA41E75040C3C57D
- final-dd.csv 2BF16154EC8276BB2C43A629B75AE2021BBDFC0977A29731CFA127A3B2A71AE7
- final/comparison.csv C9A4F5EC17E5E09BAD2299BC27003E771CD45B7E06BA561802A694BEC5D7B00B
- finalcontrol/capture.csv 8031D83B38B6588DD882EDE5846FD108ABCEB2470C8CAE6C069D139EC669885B

### SOI charge and waveform replay (ARCH-QUAL-039, ARCH-QUAL-040)

Baseline 37e2324, MSVC 19.44 x64 Release, ngspice-47+.
Source review of RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074
covered crates/rspice-core-devices/src/device/mosfet/b3soi/dd/eval.rs,
the DD and FD charge/accept paths, and
crates/rspice-core/src/engine/transient/truncation.rs. The DD
back-gate charge contains a partition factor Xc. Differentiating that
product adds a chain through the effective gate, body and channel
voltages. The pinned ngspice kernel omits that term. The local DD
build now adds it in MODETRAN only. Keep the reference AC path separate.
No new RSpice run or independent device implementation claim.

The default SOI trapezoidal path uses two first-order startup steps,
balanced approaches to source breakpoints and a first-order restart.
Store accepted displacement current explicitly. A static residual at
convergence should not supply fictitious history to a zero-charge
diagnostic row. Trial evaluation exposes electrical charges only on
the internal C++ Device boundary. Retain three charge levels per
instance before circuit-wide cancellation, rotating after acceptance.
RSpice tracks qb, qg, qd with companion current. This implementation
uses non-ground local electrical slots after pin collapse and interval
average currents in the existing charge error estimate. It is not
an exact reproduction of every model's integration controller. The
explicit adaptive path is unchanged. Rebuild all native modules after
the internal virtual interface change.

| Original RampVg2 | Previous misses | Current misses | Values |
| --- | ---: | ---: | ---: |
| DD | 2,304 | 1,406 | 55,566 |
| FD | 569 | 0 | 54,537 |
| PD | 69 | 0 | 2,058 |

These original diagnostic cards use DEBUG=-1 which suppresses charge
stamping. The new agreements come from grid handling. DD still fails
on nine internal diagnostic vectors despite agreement on the body
potential. A separate ngspice diagnostic with abstol=1e-12 reltol=1e-8
vntol=1e-10 itl4=100 eliminated the observed misses at the same sample
indices. This suggests sensitivity to iteration termination and does
not qualify the original deck.

The 113-file rerun increased original RAW agreements from 16 to 18.
No prior agreement was lost. There were 20 mismatches, 38 completions
without a usable original RAW, 34 rejected files and three 30 s ring
timeouts. Separate control capture remained at 23 agreements, one
mismatch, one unmapped and 13 unavailable. The ngspice reference
pass had 108 zero exits, three errors and two timeouts. Comparisons
retain 1e-4 relative plus 1 uV or 1 nA absolute.

Extended 50 ns oscillators, using all reference timestamps and
unshifted linear interpolation. RMS is over the reference samples
of V(out), in volts. Edges are rising 1 V crossings after 3 ns.

| Ring | Accepted / rejected | Misses before | Misses now | RMS before / now | Edges ngspice / V2 |
| --- | ---: | ---: | ---: | ---: | ---: |
| FD | 5,555 / 3,185 | 136,094 / 228,180 | 123,538 / 228,180 | 0.934 / 0.913 | 21 / 22 |
| DD | 4,518 / 2,152 | 447,539 / 565,800 | 447,355 / 565,800 | 0.435 / 0.799 | 19 / 20 |

The DD phase error regressed despite the small decline in mismatch
count. A DD trial logged a GbPtr NaN diagnostic during recovery.
The accepted CSV was finite. Two separate ngspice runs changed only
TMAX on each original .tran card. The last complete DD period was
2,508 ps stock, 2,413 ps at 10 ps maximum and 2,383 ps at 5 ps
maximum. FD was 2,248, 2,173 and 2,146 ps respectively. Native
periods were about 2,423 and 2,178 ps. Reference step sensitivity
is substantial. No phase alignment or refined reference was used to
award agreement.

PD completed 201 DC points and 7,076 transient samples, with 7,075
accepted and 3,414 rejected steps. The multi-analysis summary is not
a waveform comparison. The extended probes gave 79/113 executions,
with no extra agreements beyond the 18 original RAW and 23 separate
control captures. Wall times were 141 s FD, 335 s DD and 520 s PD
with two workers and competing jobs. These are not speed benchmarks.

Verification used the previous section's commands with the new
build and provider, native instead of final and control instead of
finalcontrol. The reviewed ngspice pin is unchanged. Rebuild the
provider with Build-SoiQualification.ps1 before running. In the same
checked directories, the additional commands are

```powershell
& "$run/b/spice_v2_soi_charge_tests.exe" $run $corpus
& ./v2/tests/SoiQualification.ps1 -Engine $cli -Corpus $corpus -Provider $run -Ngspice $ng -Output $run
foreach($id in 'fd','dd'){
    & $cli run "$corpus/bsim3soi$id/ring51.cir" --csv "$run/ring-$id.csv" --json "$run/ring-$id.json"
    & ./v2/scripts/Measure-SoiRing.ps1 -Csv "$run/ring-$id.csv" -Raw "$run/ref/bsim3soi${id}__ring51.cir.raw"
}
& $cli run "$corpus/bsim3soipd/ring51.cir" --json "$run/ring-pd.json"
```

- The C++ test checked 264 voltage derivatives by centered differences
  (10 uV perturbation, 1 aF absolute threshold) at Vg = 0.8, 1.0,
  1.2 and 1.4 V with Vd = 1.5 V. Worst error 1.07e-20 F or less.
  The old DD provider failed all four bias checks. DD error at 1.2 V
  fell from 5.84e-16 F to 1.43e-21 F.
- Each coarse transient forced at least one retry and reproduced all
  samples on the same plan. Worst integrated gate imbalance 6.53e-28 C
  or less. Deleting the prior displacement term in a local mutant
  produced errors above 1e-14 C in all three families.
- Nine auxiliary decks agreed on 42,129 DC values, 364 AC components
  and 4,420 charge-enabled transient values with a 1 mV gate pulse.
  Nine malformed device cards failed as expected. For exploratory
  0 to 2 V ramps with 10 ps steps, FD missed 145/576 and PD 208/648.
  The DD oracle stopped at a timestep failure. Small-pulse coverage
  does not qualify large-signal switching.
- Measure-SoiRing rejected a NaN, duplicate time, short trace and absent
  output. CTest -j 2 --timeout 600 --output-on-failure -E public_qualification
  passed 18/18 including 3,000 fuzz inputs (0x5EED2026). The full public
  suite and broad mutation campaigns were not run. StrictDoc 0.30.4
  parsed all six documents. LLVM focused coverage from the charge test
  was 44.71% lines and 27.97% branches of analyses.cpp, 47.99% and
  33.03% of osdi_loader.cpp. No coverage figures for PowerShell,
  upstream kernels, provider C code or the whole system.

Local E:/Artifacts/Spice-V2-history-37e2324 evidence, SHA-256

- b/spice_v2_cli.exe 3E12653E17B43B34571061BB6CE249C1FFE5CB520CE30E7A5FEAD8242105B38D
- b3soidd.osdi 65E177F2A6B2BA9C412D2471009E2A11F68B74280FA8A3AF1FC8DB9BDD79F3FD
- native/runs.csv 5DDE0C2BC19F504A74069CE49854F0094CBB6A578C57364D084285031BD98452
- ref/runs.csv 7307F1C79A6898E86441720113A64C167B579622471656665DA58A0771B5E213
- native/comparison.csv DFDA4D2E7807704AD4188CCCD4E4604D44723785093179443438347A760DBA8A
- control/capture.csv 8031D83B38B6588DD882EDE5846FD108ABCEB2470C8CAE6C069D139EC669885B
- ring-dd.csv C880B83B1068473E44C30B78772C4796F22075CF63936E8A575D2A0079C64117
- ring-fd.csv 18E67CA8B0B446C2FD84A262D8F59C9C2D19DDD12E5963FBF6956E336BBA4A04
- ring-pd.json DC349159FB01DC2C6AD8E1D4A340979C4646A6B932A8FC394689CC9E6A93825C

## Oscillator phase and resolution (ARCH-QUAL-041, proposed)

Baseline f862a3e, same 113 input hashes and same full-map thresholds
(1e-4 relative plus 1 uV or 1 nA absolute). No new original passes.
In the 30 s run 76 exited successfully, 34 rejected and three rings
timed out. Of the 76, 18 agreed, 20 mismatched and 38 lacked original
RAW comparisons. Separate control captures gave 23 agreements, one
mismatch and one unmapped result. Thirteen still lacked that evidence.
ngspice-47+ had 108 zero exits, three nonzero and two timeouts.
Four LTRA/TXL comparisons had fewer missed values with TMAX honored
but still lacked internal signals. PD was not extended this time.

### Why timestep selection matters

Source inspection at RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074,
crates/rspice-core/src/engine/transient/truncation.rs
(`b3soi_ngspice_truncation_limit`), shows accepted-step history and
companion coefficients for gate, body and drain. ngspice CKTterr
uses integrated endpoint currents for its current tolerance and
charge divided differences for curvature. V2 had used interval means
for both and skipped the external 1 pF load in SOI truncation.
We retained V2's post-collapse electrical charge rows, including the
derived source when present. We now use accepted endpoint currents
for compact models, include external capacitor secants in the error
budget, and preserve BE recovery through a rejected trial. No phase
alignment, circuit-specific timestep or modified tolerances. RSpice
was inspected only. Both V2 providers and ngspice share model ancestry.

Extended 50 ns originals, linear interpolation on the oracle time grid.
Signed lag is V2 minus ngspice at the last common ordinal 1 V rising
crossing from 3 ns onward. RMS is sample-weighted V(out) in volts.

| Ring | V2 edges before → after / reference | Last lag ps before → after | RMS before → after | Last period ps after / reference | Missed scalar comparisons after |
|---|---|---|---|---|---|
| DD | 20 → 19 / 19 | −746.26 → −281.53 | 0.799088 → 0.422900 | 2465.97 / 2507.55 | 427252 / 565800 |
| FD | 22 → 21 / 21 | −809.53 → +86.73 | 0.913045 → 0.437507 | 2234.58 / 2247.59 | 91821 / 228180 |

DD accepted 3677 steps with 1408 retries and still logged a recovered
GbPtr NaN at a trial. FD accepted 3715 with 1375 retries. Both complete
traces were finite. Neither met the original all-signal criterion.

### Separate TMAX diagnostics

Only the fourth .tran argument changed, with explicit zero start.
Keep 0.2 ns as the nominal interval. Stock runs above remain unchanged.
Last complete ngspice periods in ps follow.

| TMAX ps | DD | FD |
|---|---:|---:|
| stock | 2507.55 | 2247.59 |
| 10 | 2413.20 | 2173.20 |
| 5 | 2382.68 | 2146.00 |
| 4 | 2378.74 | untested |
| 3 | 2373.59 | untested |
| 2.5 | aborted 5.27129 ns | 2138.56 |
| 1.25 | aborted 5.26562 ns | 2136.71 |

DD failed on ve#branch at both finer steps. The completed sequence
does not establish a converged limit. Compared to the 5 ps reference,
**uncapped** V2 RMS actually worsened from 1.133 to 1.338 V DD and
1.084 to 1.360 V FD. Better stock tracking alone is insufficient.
With **both** engines capped at 5 ps, DD had 20 edges, last lag
−29.37 ps, period 2378.45 ps and RMS 0.111265 V. FD had 22 edges,
last lag −0.62 ps, period 2145.97 ps and RMS 0.003497 V.
Still 1203613/1642296 DD and 135493/600840 FD scalar misses.
Comparing 5 ps V2 to 3 ps DD and 1.25 ps FD raised RMS to
0.367 and 0.563 V respectively. These are resolution diagnostics.

With both capped at 2.5 ps the fresh CMake CLI completed FD with
20016 accepted intervals and zero retries. The last paired edge was
0.144 ps late across 22 edges. Last period 2138.557 ps, RMS 0.001653 V,
224798/1200840 scalar misses. The small lag on this shared grid does
not eliminate the difference between the 2.5 and 1.25 ps references.

### Reproduction and checks

Use the trusted snapshot, provider setup and original comparison commands
above. For this repeat the native run used probe.exe (MSVC 19.44
/O2 /MD /EHsc /std:c++latest /DNDEBUG rebuild of analyses.cpp linked
against the unchanged f862a3e Release objects). Oracle-only pass used
the same harness with a 440 s ring allowance, 30 s elsewhere. Extended
original DD and FD and 5 ps runs used probe.exe with a 1500 s limit.
Fresh CMake Release build used Ninja and the built-in SparseLu.

```powershell
# From the checkout with the existing provider environment, ngspice
# executable, trusted corpus and fresh artifact directory configured.
foreach ($dir in $run,$corpus,$env:SPICE_V2_SOI_OSDI_DIR) {
    if (!(Test-Path -LiteralPath $dir -PathType Container)) { throw $dir }
}
& ./v2/tests/SoiRingPhase.ps1 -Output $run
foreach ($id in 'dd','fd') {
    $case = Join-Path $run "max5-$id"
    & ./v2/scripts/Refine-SoiRing.ps1 -Corpus $corpus -Ngspice $ng -Output $case -Family $id -MaxPs 5
    if (!(Test-Path -LiteralPath $case -PathType Container)) { throw $case }
    & $cli run "$case/step.cir" --json "$case/run.json" --csv "$case/run.csv"
    if ($LASTEXITCODE) { throw $id }
    & ./v2/scripts/Measure-SoiRing.ps1 -Csv "$case/run.csv" -Raw "$case/step.raw"
}
```

- CTest -j 2 --timeout 600 --output-on-failure -E public_qualification
  passed 18/18 including 3000 parser mutations (seed 0x5EED2026).
  Rebuilt and reran m2b_parser_lte after adding the capped analytical
  decay check, 1/1 passed. SoiRingPhase passed synthetic unequal
  edge counts and three malformed traces.
- spice_v2_soi_charge_tests passed 264 derivative checks, charge
  balance, bounded-step checks, negative limit and deterministic
  retry replay. A targeted mutant ignoring nonadaptive TMAX failed
  with exit 19. SoiQualification.ps1 passed nine comparisons
  (42129 DC, 364 AC and 4420 transient values) and nine bad cards.
- Focused LLVM coverage from the SOI charge executable measured
  analyses.cpp at 46.10% lines and 30.63% branches, osdi_loader.cpp
  at 47.99% and 33.03%. No whole-system, PowerShell, upstream or
  provider coverage. No broad mutation or public qualification run.

Local E:/Artifacts/Spice-V2-phase-f862a3e, SHA-256

- probe.exe 9B450A1A53F97E3EBB254F43A25C6A73E0AEE77F64A6ACCC2C5D5FF5A888CF7A
- b/spice_v2_cli.exe 444A6E218841CFB29EDA5D54EB464A423E4201D0690F9CE9BB1AD56EBE16F2E7
- ngspice_con.exe 12BC57018AA5142D28065704D09BC6B06DA2A3886F7864CA042ED4824CCF910F
- native/comparison.csv CB5460F0CE9E73AB31CD24CBD3D1EC6E18FA8F5D63D73DB28521B6826D00AA96
- ring-dd.csv 04B3EA2EBADE2ABC691397A18A4B37083AC9EB9E0076F9EE5BC18B22BAE8751D
- ring-fd.csv FFF000CFD8A4FE5834D97336346CDC6F3FBD15106AAF0425B615D1D410DEEB4C
- cap-dd.csv 6BB40BDD277A50BC8FD79FD505B3C5360AA5389DD0516AD088C98C119D95EFE1
- cap-fd.csv 8D72B4660D0F20451A9F685DEE49183A53FE814C152F156B2439F2B9529F38D1
- max3-dd/step.raw E3CB0414677AD535893F24F8A9B9AAE28C18392286A00BD9363059EFA9F2AE63
- max1.25-fd/step.raw CF70F60EE2ADF9B65D3B880103EB6CAF1CCDF801A01E913B692FCDCFBF02AEA4
- fine-fd.csv E6364821C67F28783CD0F464692560985C36359194DCA439BABC098DDF4557A1

## Automatic SOI step selection (ARCH-QUAL-042, proposed)

The charge floor can hide switching on a small load. In the default
SOI trapezoidal path the variable-step Milne voltage estimate now
limits the proposal together with the existing charge estimate. Each
node has its own accepted peak. A rejected trial cannot increase that
peak. The scale in volts is the absolute tolerance plus the relative
tolerance times the larger of the accepted peak and trial magnitude.
The 0.85 safety factor and order-dependent exponent follow the existing
adaptive controller. At an input corner a smaller relative tolerance
also reduces the first backward-Euler step by the square root of the
tolerance ratio. Explicit TMAX remains a ceiling. These are local
controls and give no bound on accumulated phase.

On the first pass a purely algebraic FD diagnostic lost agreement
(244/54537 misses). There is no integration error to control when
the converged charge Jacobian is zero. Skipping the voltage estimate
in that case restored the FD result and the previous DD diagnostic
mismatch count. The original circuits and tolerances were unchanged.

### Original comparison versus resolution diagnostics

Baseline acbc7cf. Same corpus, providers, ngspice-47+ and scripts as
ARCH-QUAL-041. The new Release CLI completed 76 of 113 originals within
30 s each. There were 34 rejections and three ring timeouts. The
18 agreements, 20 mismatches, 38 without original RAW evidence and
supplemental control results (23 agreeing, one mismatch, one unmapped)
are unchanged. Both comparison CSVs are byte-identical to the baseline.
The new oracle run returned 108 zero exits, three nonzero and two
timeouts. No new original pass.

The extended FD job used the initial MSVC /O2 probe linked
with acbc7cf objects. The final validation scope and corner scaling
edits leave default tolerances unchanged. The later algebraic guard
is inactive throughout both oscillators because of their explicit
1 pF load. The 30 s corpus used the final build. PD was not extended.
No time shift or rescaling. See ARCH-QUAL-041 for reference limitations.

FD used 20884 accepted steps and 8119 retries over 50 ns, versus
3715 and 1375 previously. At 2139.10 ps its last period is closer
to the 1.25 ps reference (2136.71 ps) than the previous 2234.58 ps.
The last common rising-edge lag fell from +1745.24 to +49.93 ps
and RMS from 1.34654 to 0.21278 V (779164/2400840 misses).
Against the 5 ps reference RMS fell from 1.36019 to 0.47777 V.
Against stock it rose from 0.43751 to 1.30292 V, with 22 versus
21 rising edges (157808/228180 misses). Refined accuracy and stock
agreement measure different things here.

The first extended DD probe exceeded 1500 s. A standalone final Release
rerun completed in 1947.09 s (3000 s limit). It used 44105 accepted
steps and 17841 retries, up from 3677 and 1408. FD took 562.41 s.
Timing included different background loads. Neither is a speed benchmark.
DD last period was 2370.78 ps versus the 3 ps reference at 2373.59 ps.
The last common edge moved from +1358.82 to -45.84 ps and RMS fell from
1.38210 to 0.20466 V (2003787/2736340 misses). Against 5 ps the new
RMS was 0.48355 V. Stock RMS worsened from 0.42290 to 1.31294 V
(492759/565800 misses, 20 versus 19 edges). These improvements on
the finest completed references do not establish a converged solution.

### Regression evidence

Use the preceding build and comparison commands with a fresh E: root.
Run `spice_v2_soi_charge_tests <provider-dir> <corpus>` and compare
the original CSV against each RAW with Measure-SoiRing.ps1 as above.
No TMAX was added to the native oscillator inputs in this experiment.

- An independent 10 kOhm / 1 fF load driven by the gate pulse was
  checked against the sum of four delayed analytical ramp responses.
  Peak accepted-sample errors in DD/FD/PD were 5.405/5.473/2.067 mV
  at default relative tolerance and 72.69/72.58/72.43 uV at 1e-5.
  This measures accepted samples only. The first version without
  restart scaling missed the 1 mV tight-test threshold in all three.
  A targeted mutation disabling voltage control also failed all three
  at 3.94 to 4.06 mV. No broad mutation campaign.
- The final charge test passed including diagnostic retries, invalid
  tolerance, replay, balance and 264 centered derivative checks.
  SoiQualification.ps1 passed nine negative checks and nine comparisons
  covering 42129 DC values, 364 AC components and 4420 transient values.
- The first CTest pass overlapped CLI linking and hit a file-sharing
  error in m2f. After linking, CTest -j 2 --timeout 600 --output-on-failure
  -E public_qualification passed 18/18 including 3000 malformed/fuzz
  cases (0x5EED2026). StrictDoc 0.30.4 read six documents.
  Focused LLVM charge-test coverage of analyses.cpp was 48.79% lines,
  33.38% branches. No whole-system, upstream or PowerShell coverage.

E:/Artifacts/Spice-V2-auto-acbc7cf, SHA-256

- b/spice_v2_cli.exe 4235E7E6B6BDEE039E5A56C1F36D28C6825AB718F23F1791BBFE78000C4C2360
- probe.exe 345B7890B3EA3BC6F640A9CB095ADF5CF41CFF17D7773685AE3AF913602334A0
- verified/comparison.csv CB5460F0CE9E73AB31CD24CBD3D1EC6E18FA8F5D63D73DB28521B6826D00AA96
- ring-fd.csv CBF956E901DF6145A921C53D53FCAE0BBCC222EBD25852130B78752EA83F9A47
- solo-dd.csv 3B3948808CBC07FAAABF6F61FAECACC4E84B3A279608A5276950FC54234C2951

### Optional WaveForge cross-check (ARCH-QUAL-043)

With the native WaveForge WF-TOOLS-02 build (local eada53f), use
`./v2/scripts/Measure-SoiRing.ps1 -Csv $csv -Raw $raw -WaveDiff $exe`.
The executable path must be trusted. The original PowerShell timing and
RMS analysis stays independent. The native tool streams the full voltage
and current map and returns counts. A difference (exit 1) is evidence,
an incompatible or malformed input (exit 2) fails the request. Without
the optional path the original phase-only schema remains unchanged.
Tested with tests/SoiRingPhase.ps1 -Output $fresh -WaveDiff $exe, the
FD 1.25 ps and previous DD stock pair. The native tool also reproduced
the new DD 3 ps counts and RMS above. Of 18 transient pairs in the
30 s corpus, six gave identical counts, ten had incompatible dimensions
and two differed at endpoints. Keep the existing original comparison
for corpus scoring. No PowerShell coverage was collected.

## Newton reuse and timestep retry profile (ARCH-QUAL-044)

The default path keeps the accepted Newton probe at the same bias and
iteration when every OSDI instance has zero states. A single stateful
instance disables this reuse because the primary evaluation may enable
limiting. This cache lasts only within a Newton solve.

For a B3SOI trapezoidal transient, try
`spice_v2_cli run ring51.cir --limit-soi-growth --csv bounded.csv --json bounded.json`.
Omit the flag for normal replay. A positive Milne voltage defect caps
the next proposed step at 1.5 times the current step. The original
charge and voltage limits, rollback and source corner rules still apply.
Combining with generic adaptive control fails validation. This is an
experiment because phase error and total work can increase.

RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074 uses growth limits
according to source activity in `crates/rspice-core/src/engine/transient/state_recovery.rs`
and handles charge retries in `transient.rs`. We tested the 1.5 factor
with our own voltage estimator and retained strict error rejection.

### Windows diagnostic replay against 2d23505

Use the FD and DD bsim3soi ring51 folders from the 113-deck snapshot,
including their original model files. In separate copies shorten only
`.tran 0.2n 50n` to `.tran 0.2n 6n`. For refined oracle runs append
`0 3p` or, for FD only, `0 1.25p`. Run
`ngspice_con -n -b -r ring51.raw -o ring51.log ring51.cir` with
SPICE_ASCIIRAWFILE=1 and the CLI above with SPICE_V2_SOI_OSDI_DIR set.
Local evidence is under E:/Artifacts/Spice-V2-retry-2d23505. Diagnostic
builds timed solve attempts around Newton and classified rejections
before and after applying the voltage limit. These shortened runs do
not change original-deck status.

| 6 ns | Accepted | Rejected | Newton iterations | Wall seconds |
|---|---:|---:|---:|---:|
| FD baseline | 2076 | 691 | 12269 | 38.04 |
| FD reuse | 2076 | 691 | 12269 | 81.59 |
| FD reuse with cap | 2082 | 637 | 12178 | 61.79 |
| DD baseline | 4202 | 1653 | 25140 | 399.45 |
| DD reuse | 4202 | 1653 | 25140 | 391.91 |
| DD reuse with cap | 4255 | 1577 | 25004 | 457.44 |

All baseline rejections followed successful Newton convergence and came
from voltage control. These solves consumed 5.414 s FD and 92.782 s DD.
The cap saved 130 retries but added 59 accepted steps. Stock ngspice
took 1.388 s FD and 9.079 s DD. The debug RSpice case runner with
live references took 17.485 s FD and 11.934 s DD without a comparable
print table. Adding only `.print tran v(out)` gave 18.447 s and 38.460 s
with one and seven reported mismatches respectively. This includes
harness work and uses its own comparison. Runs overlapped other work.
These are observations without confidence intervals or speedup claims.

For a shorter MSVC Release CLI check, stop FD at 1 ns and retain both
CSV and JSON. In baseline/reuse/reuse/baseline order, process CPU times
were 4.750, 4.063, 3.891 and 4.656 s. Wall times were 8.367, 11.999,
15.759 and 13.451 s. All four CSV hashes matched. Two bounded runs
still rejected 85 steps each and added three accepted steps.

### Accuracy checks

Default 6 ns CSV files matched baseline byte for byte, including the grid.
SHA-256 FD `bd08e9bd44e01d92ba55979754a68af278b9adf6123c4dee18645a2d4f050ed9`
and DD `01b90390ec47ccd2e1902369eaa6952006b76ca4c89827128d978fcac34ba254`.
Compare all mapped signals by linear interpolation at ngspice times
with relative 1e-4 plus absolute 1e-6 V or 1e-9 A. The final reference
time is one binary64 unit above 6 ns. The independent C# check used
the last sample at that endpoint. WaveDiff rejected the original span.
For a separate diagnostic only, copies advanced the last timestamp by
one unit without changing any values before `wavediff --spice CSV RAW`.

| Reference | Default misses | Capped misses | Values | Default / capped output RMS (V) |
|---|---:|---:|---:|---:|
| FD stock | 9480 | 9487 | 25200 | 0.330302 / 0.330843 |
| FD 3 ps | 31743 | 31661 | 120840 | 0.042327 / 0.043297 |
| FD 1.25 ps | 76334 | 75946 | 288840 | 0.095462 / 0.094467 |
| DD stock | 44652 | 44704 | 61500 | 0.387643 / 0.388018 |
| DD 3 ps | 223136 | 223145 | 330296 | 0.305807 / 0.305681 |

Neither ring agrees. Keep the cap disabled for default qualification.
The analytic loaded RC ramp at relative tolerance 1e-5 improved peak
error for all three families. DD retries fell from 28 to 25 and FD
from four to three. PD rose from 12 to 13.

### Verification scope

Build with `cmake -S v2 -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release`
and `cmake --build $build -j 3`. Run
`ctest --test-dir $build -j 2 --timeout 600 --output-on-failure -E public_qualification`.
Two CLI tests failed during the initial overlapping rebuild. Both passed
on the completed build, 18/18 including 3000 fuzz cases (0x5EED2026).
Run `spice_v2_soi_charge_tests $provider $corpus` separately and
`v2/tests/SoiQualification.ps1 -Engine $cli -Corpus $corpus -Provider $provider -Ngspice $ng -Output $fresh`.
The charge test passed and the SOI gate found nine matching fixtures
and rejected nine invalid inputs. Two targeted compiled mutations
were detected (ignore stateful devices, disable growth cap).
StrictDoc 0.30.4 parsed six requirement files.

LLVM source coverage from the SOI charge executable alone, line / branch
percentages, was 55.14 / 34.15 for newton.cpp, 49.48 / 35.76 for
analyses.cpp, 18.00 / 13.28 for linear_devices.cpp and 48.04 / 33.21 for
osdi_loader.cpp. CLI coverage was unmeasured. No full 113-deck replay
or public qualification was performed for this change.

## Sparse factorization and device profile (ARCH-LIN-006)

Starting at 68c0c79, use the same MSVC /O2 Release build and providers
as ARCH-QUAL-044. RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074
(`crates/rspice-matrix/src/sparse.rs`) separates symbolic analysis and
numeric refactorization and can fall back on pivot growth. Its native
SOI devices can reuse a linearization under bypass tolerances
(`crates/rspice-core/src/circuit/nonlinear.rs`). Our generic OSDI
interface has no equivalent model-specific error contract. Instead we
precompute the resistive and reactive scatter lists and keep all model
evaluations. Duplicate slots retain accumulation order in each matrix.

The built-in CPU sparse solver caches the ordered reach of each column
while its predecessors retain the same pivots and ordered lower rows.
A cancellation can remove a row even without a pivot change. At the
first difference we recompute subsequent reach. We still recompute
all numeric factors, compare pivot magnitudes in the original order
and check backward error. A budget of 32 stored row indices per input
nonzero across the matrix limits the cached prefix. Further columns
share scratch space. KLU and dense solvers are unchanged.

### Reproduction and scope

Use the 6 ns ring copies above, then make separate 1 ns copies changing
only the stop time. Run `spice_v2_cli run ring51.cir --csv out.csv --json out.json`
without the growth cap. Check SHA-256 on each complete CSV, including
timestamps. In a separate profiling build, accumulate steady-clock
elapsed time and call counts around `plan.evaluate_all`, `linear_solver.factor`
and `linear_solver.solve` in newton.cpp. This measures Newton work only.
Device time includes stamping. Other costs include startup, transient
history evaluation, residual checks and export. Timers and raw results
are local under E:/Artifacts/Spice-V2-lu-68c0c79.

| 1 ns profile | Calls per run | Baseline seconds | Revised seconds |
|---|---:|---:|---:|
| FD device evaluation | 2214 | 1.822 | 1.792 |
| FD factor | 1804 | 0.431 | 0.202 |
| FD solve | 1804 | 0.028 | 0.025 |
| DD device evaluation | 3035 | 3.503 | 3.959 |
| DD factor | 2457 | 21.175 | 11.567 |
| DD solve | 2457 | 0.357 | 0.327 |

Separate uninstrumented runs in baseline, revised, revised, baseline
order. Each pair below gives wall / process CPU seconds. The machine
was shared with verification jobs. Two samples per build do not support
a confidence interval or a general speed ranking.

| Ring | Baseline | Revised | Revised | Baseline |
|---|---:|---:|---:|---:|
| FD | 8.116 / 3.719 | 5.067 / 3.297 | 4.780 / 3.656 | 8.102 / 3.922 |
| DD | 27.540 / 22.047 | 19.710 / 14.656 | 20.417 / 14.766 | 30.123 / 22.859 |

The same 1 ns ngspice-47+ ASCII raw command took 1.354 s FD and
1.564 s DD. RSpice debug case runner with live references computed
66 time points per circuit but lacked a comparable print table. With
only `.print tran v(out)` added, wall time including harness work was
3.231 s FD and 4.571 s DD. Its own comparison reported zero FD and
ten DD mismatches at relative 1e-4 and absolute 1e-9. This limited
output is different from the full-map comparison. V2 still missed
1781/3720 FD and 8481/10332 DD values under the ARCH-QUAL-044 bounds.
No new deck agreement or full 50 ns qualification is claimed.

All eight 1 ns CLI results matched their respective baseline CSV hashes.
FD retained 324 accepted steps and 85 retries. DD retained 430 and 142.
Both instrumented 6 ns runs also reproduced the ARCH-QUAL-044 default
CSV hashes exactly. FD took 31.062 s and DD 203.542 s. DD still spent
118.806 s in factorization and 36.194 s in device evaluation. There is
no consistent measured reduction in isolated device evaluation time.

### Checks

Repeat the CMake, CTest and SOI commands under ARCH-QUAL-044. The 18
suites passed including 3000 seeded fuzz cases, as did SOI charge replay,
nine ngspice fixtures and nine invalid-input checks. The extended M2a
suite passed separately with all 12 tests including a 256-row complex
chain and 128 real refactors (seed 0x51A2). A compiled mutation ignoring
the lower-row check failed the analytical solution test. StrictDoc 0.30.4
parsed six files. LLVM coverage from M2a and the SOI charge test combined
was 89.54% lines / 85.42% branches in sparse_lu.cpp and 48.32% / 33.39%
in osdi_loader.cpp. No whole-program coverage or public qualification.

## Column ordering and converged device stamps (ARCH-LIN-007, ARCH-QUAL-045)

Run `spice_v2_cli run ring51.cir --degree-order --reuse-soi-stamps --csv result.csv --json result.json`
to try both options. Omit either flag to isolate it. Defaults stay unchanged.
Use natural ordering for reproducible regression traces. Checkpoint sessions
reject these options. This is a batch CLI and internal C++ experiment.

* `--degree-order` selects built-in real and complex sparse LU. Count incoming
  and outgoing structural entries, defer high-degree columns and keep ties
  stable. Preserve the original matrix for the residual and restore physical
  unknown coordinates after triangular solves, including corrections.
  Different elimination order can change rounding, pivots and adaptive steps.
* `--reuse-soi-stamps` asserts that the supplied stateless B3SOI modules
  are independent of the iteration number. Only enable it for modules
  with this property. The ABI cannot establish that property from the
  state count alone. A direct, unlimited, converged full Newton step may
  supply its F, Q, dF/dx and dQ/dx at exactly the same bias and time for
  integration. Consume them once. Retry and rollback still use the same
  error checks. Recovery stages re-evaluate. The transient JSON field
  `stamp_reuses` includes trials rejected by truncation control. Stateful
  modules, mixed OSDI families and nonstandard integration modes are excluded.

RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074 uses maximum matching,
block triangular form and within-block AMD in `crates/rspice-matrix/src/klu.rs`.
Its DD bypass in `crates/rspice-core-devices/src/device/mosfet/b3soi/dd.rs`
checks changes in branch voltages and predicted drain and body currents.
This build lacks SuiteSparse KLU, and the generic OSDI interface lacks
those model-specific current predictors. We used the standard library
for static ordering and avoided predicting a new bias from older stamps.
No additional library or license dependency is required.

### Diagnostic runs from 9842d59

Repeat the ARCH-LIN-006 MSVC Release commands with the four flag
combinations. The first pass ran ordering, both, reuse, baseline.
The second reversed the order after moving validation before history reset.
The machine was shared with other verification jobs. Display both
observations in seconds. Two observations cannot establish a stable
speed ratio. The runs used the default timestep controller.

| 1 ns ring | Mode | CPU seconds | Wall seconds |
|---|---|---:|---:|
| FD | Baseline | 3.875 / 6.031 | 5.866 / 29.795 |
| FD | Reuse | 3.578 / 5.438 | 4.446 / 16.786 |
| FD | Degree | 3.750 / 3.875 | 7.464 / 9.050 |
| FD | Both | 3.453 / 4.000 | 4.473 / 10.236 |
| DD | Baseline | 15.875 / 16.000 | 28.231 / 29.578 |
| DD | Reuse | 15.141 / 14.359 | 35.167 / 21.536 |
| DD | Degree | 6.063 / 6.547 | 8.499 / 11.894 |
| DD | Both | 5.391 / 6.063 | 12.379 / 10.203 |

On the same 1 ns input, ngspice-47+ ASCII raw took 2.271 s FD and
1.848 s DD. RSpice debug case runner with live references computed
the transient but had no comparable print table. Adding only
`.print tran v(out)` produced 66 points per run, 4.940 s FD with
zero reported mismatches and 6.712 s DD with ten. This includes harness
time and checks just the requested output. Use the comparison controls
and tolerances in ARCH-LIN-006. V2 exports all signals.

Compared with full evaluation at the same ordering, bypass produced
byte-identical 1 ns CSVs. Natural FD/DD reused 409/572 evaluations.
Ordered FD/DD reused 409/571. The original 1 ns mismatch counts
against ngspice stayed at 1781/3720 FD and 8481/10332 DD across modes.
The 6 ns ordered CSVs also matched each other with bypass off and on
(2786 FD and 5831 DD reuses). Natural ordering with bypass reproduced the
ARCH-QUAL-044 6 ns CSV hashes exactly (2767 FD and 5855 DD reuses).

### Accuracy relative to ngspice

At 6 ns the ordered FD run accepted 2076 steps with 710 retries. DD
accepted 4195 with 1636 retries. Default counts are in ARCH-QUAL-044.
Keep the one-unit endpoint treatment, interpolation and voltage and
current tolerances from that check. The following numbers count every
signal. RMS is for v(out) only, in volts.

| Reference | Natural misses | Ordered misses | Values | Natural / ordered RMS |
|---|---:|---:|---:|---:|
| FD stock | 9480 | 9474 | 25200 | 0.330302 / 0.330067 |
| FD 3 ps | 31743 | 31703 | 120840 | 0.042327 / 0.042262 |
| FD 1.25 ps | 76334 | 76366 | 288840 | 0.095462 / 0.095509 |
| DD stock | 44652 | 44651 | 61500 | 0.387643 / 0.387662 |
| DD 3 ps | 223136 | 223223 | 330296 | 0.305807 / 0.305809 |

The ordering changes floating-point elimination and step selection.
The refined DD and finest FD comparisons regressed slightly. Neither
ring qualifies, and these shortened traces do not establish agreement
on the original 50 ns decks.

### Verification

Use the ARCH-QUAL-044 build and test commands. Repeat the nine generated
SOI cases with both switches added to the CLI run arguments before
running Compare-OriginalCorpus. Both sets of nine agreed with ngspice.
All 18 CTest suites passed, including 3000 seeded parser fuzz inputs.
M2a checked original coordinates for real and complex star matrices
(64 trials, seed 0xDE6), reanalysis and singular factors. The charge test
checked bypass on/off and incompatible adaptive mode. Removing the
inverse permutation failed the backward-error test and disabling stamp
publication failed the replay test (exit 30). StrictDoc 0.30.4 parsed
all six files.

LLVM coverage from M2a and the SOI charge tests (lines / branches)
was 90.15% / 86.71% for sparse_lu.cpp, 84.78% / 87.50% for the compiled
factory code in klu_solver.cpp, 78.08% / 62.17% for analyses.cpp and
56.27% / 36.21% for newton.cpp. External KLU was absent. CLI coverage
was unmeasured. No public qualification or full corpus rerun. Logs
and waveforms are in E:/Artifacts/Spice-V2-order-9842d59.

## AMD and exact Newton device bypass (ARCH-LIN-008, ARCH-QUAL-046)

Use `--amd-order` to order the symmetrized structure once per pattern
with SuiteSparse AMD. V2 keeps its own sparse numeric LU, row pivoting,
refinement and physical signal order. Select only one ordering. An
explicit AMD request fails when the library is absent. CMake can use
`SuiteSparse::AMD` or an explicit `SPICE_AMD_INCLUDE_DIR` and
`SPICE_AMD_LIBRARY`. Keep the matching runtime on PATH for dynamic builds.
This test linked AMD 2.2 from the KLU directory of ngspice source
e8285746c73a8229cf922487c8ccfcf6bea61bce separately, without KLU.
No external source or binary is bundled here.

RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074 uses block triangular
form with AMD (crates/rspice-matrix/src/klu.rs). Its native B3SOI DD
device checks terminal changes and predicted drain and body currents
before bypass (rspice-core-devices/src/device/mosfet/b3soi/dd.rs).
V2 has no such current predictors through generic OSDI. It applies AMD
to the whole matrix and restricts bypass to exact local inputs.

Use `--bypass-soi-devices` only with deterministic, iteration-independent
stateless B3SOI providers and the SOI trap controller. This switch asserts
that the provider ignores the changing Newton iteration parameter.
It skips an individual evaluation when every local unknown is bitwise
unchanged on an advancing iteration at the same temperature and trial
time. Other nodes can move. The same residual, charge and Jacobian
entries go through the usual finite checks. A failed evaluation, device
flag, rollback, commit or reset breaks reuse. Transient JSON counts
`device_bypasses` separately from `--reuse-soi-stamps`, which skips
the final whole-plan evaluation after convergence. These switches
exclude checkpoint/resume. Defaults remain unchanged.

### Release measurements from 41da06c plus this change

Repeat the ARCH-LIN-006 Windows MSVC Release setup with the AMD
paths above. Run `spice_v2_cli run ring51.cir --csv trace.csv --json run.json`
on the 1 ns FD and DD diagnostics with the indicated flags. First pass
used AMD, both, bypass, baseline (41da06c). Second pass reversed the
order and used this build with no switches as baseline. Each paired
CSV matched across passes. Times are seconds on a busy shared machine.

| Ring | Mode | CPU, passes 1 / 2 | Wall, passes 1 / 2 | Bypassed devices |
|---|---|---:|---:|---:|
| FD | Natural | 4.094 / 4.438 | 15.730 / 9.794 | 0 |
| FD | Bypass | 4.375 / 4.125 | 11.800 / 15.463 | 3817 |
| FD | AMD | 4.109 / 4.141 | 17.448 / 7.405 | 0 |
| FD | Both | 3.969 / 4.484 | 9.339 / 14.015 | 6030 |
| DD | Natural | 16.281 / 15.578 | 37.881 / 31.879 | 0 |
| DD | Bypass | 15.406 / 14.750 | 38.922 / 31.962 | 662 |
| DD | AMD | 6.703 / 5.750 | 42.901 / 15.842 | 0 |
| DD | Both | 6.563 / 7.219 | 19.924 / 31.173 | 3356 |

AMD reduced DD CPU time substantially versus natural. Static degree
took 3.969 s FD and 6.672 s DD CPU in a separate observation. There is
no reliable advantage over static degree here. Bypass alone reduced
DD CPU in both pairs but its incremental benefit with AMD was inconsistent.

A further sequential run on the same busy host gave these 1 ns wall
seconds. ngspice-47+ used `-n -b -r serial.raw -o serial-ng.log ring51.cir`
with ASCII raw output. RSpice was the debug case runner including its
live reference, with only `.print tran v(out)` added to get a comparison.
Its 1e-4 relative and 1e-9 absolute check reported zero FD and ten DD
mismatches. V2 emitted all signals. These are different workloads.
They cannot rank standalone solver kernels. In the earlier run ngspice
took 0.547 / 1.250 s and the printed RSpice harness took 3.031 / 4.526 s,
illustrating the contention.

| Ring | V2 AMD | V2 AMD + bypass | ngspice | RSpice harness |
|---|---:|---:|---:|---:|
| FD | 6.932 | 10.675 | 4.407 | 8.338 |
| DD | 15.814 | 16.343 | 4.870 | 7.884 |

### Accuracy

Against stock ngspice, 1 ns counts stayed at 1781/3720 FD and
8481/10332 DD outside tolerance. Bypass preserved every CSV byte at
each ordering. At 6 ns the AMD runs with and without bypass were also
byte-identical. FD accepted 2077 steps with 729 retries and skipped
17676 individual evaluations. DD accepted 4203 with 1637 retries and
skipped 26539. Compare all mapped reference signals by linear interpolation
as in ARCH-QUAL-044, using 1e-4 relative plus 1e-6 V or 1e-9 A absolute.
Only the final endpoint roundoff allowance applies. Reuse the frozen
6 ns ngspice references and natural results from that check.

| Reference | Natural misses | AMD misses | Values | Natural / AMD v(out) RMS error (V) |
|---|---:|---:|---:|---:|
| FD stock | 9480 | 9474 | 25200 | 0.330302 / 0.330061 |
| FD 3 ps | 31743 | 31694 | 120840 | 0.042327 / 0.042253 |
| FD 1.25 ps | 76334 | 76376 | 288840 | 0.095462 / 0.095511 |
| DD stock | 44652 | 44656 | 61500 | 0.387643 / 0.387712 |
| DD 3 ps | 223136 | 223229 | 330296 | 0.305807 / 0.305814 |

The DD and finest FD regressions preclude an accuracy-neutral claim for
AMD. Neither oscillator qualifies. No original 50 ns or full corpus claim.

### Verification and scope

Use the ARCH-QUAL-044 test commands plus the nine SOI qualification
decks with both switches passed to the CLI. All nine agreed with
ngspice. CTest passed 18/18 excluding public qualification. The SOI
charge executable also passed. The no-AMD M2a build passed 14 tests
including unavailable-provider refusal. Conflicting ordering flags
returned 2. The seeded real/complex star system test (64 trials per
ordering, 0xDE6) caught a collapsed AMD permutation. Removing the
local bias comparison failed the one-ULP test (exit 36). These are two
targeted mutations. No exhaustive mutation run.

LLVM instrumented translation units linked to M2a and SOI charge tests
gave line / branch percentages below. CLI, external libraries and
uncompiled KLU paths are outside these measurements.

| File | Line % | Branch % |
|---|---:|---:|
| sparse_lu.cpp | 89.64 | 83.33 |
| klu_solver.cpp | 84.48 | 84.38 |
| analyses.cpp | 78.10 | 62.39 |
| newton.cpp | 56.27 | 36.21 |
| osdi_loader.cpp | 49.95 | 35.86 |

StrictDoc 0.30.4 parsed six files. Local logs and waveforms are under
E:/Artifacts/Spice-V2-amd-41da06c. SHA-256 for the tested binaries follows.

```text
current.exe 4E15EFA199DA85EB081243937B89228DA7501B94C1A498FBA644385FFBB8C203
amd.dll D7ACF3CE539DCCD18065A078CF9AB6617CC9DEF1379A3C7D6AE3A6ACCA915933
ngspice_con.exe 12BC57018AA5142D28065704D09BC6B06DA2A3886F7864CA042ED4824CCF910F
rspice-ngspice-case-runner.exe 4F54523100FB57FFF20B4944A755812D4B5129D2E6E0EB1BDC43B0A50AC739F8
```

## Matched block ordering and SOI tangent trials (ARCH-LIN-009, ARCH-QUAL-047)

### Selection and implementation

`--btf-amd-order` uses SuiteSparse BTF structural matching and strong
components to form an upper block triangular pattern. It requires a
complete matching. Each nonsingleton diagonal block gets an AMD
permutation in matched coordinates. A single block keeps the existing
global AMD permutation. The resulting column order goes into V2 numeric
LU with global partial row pivoting. Off-block entries stay in the solve
and refinement. This does not schedule independent numeric factorizations.
Transient JSON includes `structural_blocks`. Select one ordering only.

RSpice at 29c28a022625fd7cc2c56ead1cce2d3066663074 performs structural
matching before component discovery and block AMD in
`crates/rspice-matrix/src/klu.rs`. Its native DD model in
`crates/rspice-core-devices/src/device/mosfet/b3soi/dd.rs` uses
model-specific predicted drain and body currents. V2 uses the terminal
derivatives already provided by OSDI. No native model internals or
RSpice solver code are required.

`--predict-soi-devices` includes exact bypass and inherits its
stateless, deterministic B3SOI trap restrictions. When a Newton update
is too large for convergence, a line search trial can use the previous
exact stamps plus G times the local voltage change for current and C
times that change for charge. Require each voltage change to be at most
1 nV and summed absolute contributions per terminal to be at most 1 pA
and 1e-21 C including multiplicity. These thresholds bound the linear
correction, not the nonlinear error. A prediction consumes the cache.
A convergence-eligible probe requires exact stamps. Rejected steps
discard trial state. JSON separates `predicted_devices` from exact
`device_bypasses`. Checkpoint sessions exclude both new options.
Neither option changes the default policy.

### Reproduction

Base 652896e plus this change. Repeat the ARCH-LIN-008 MSVC x64
Release setup, adding `-DSPICE_BTF_INCLUDE_DIR=<include>` and
`-DSPICE_BTF_LIBRARY=<import-library>`. CMake also accepts
`SuiteSparse::BTF` from a package configuration. The local test used
BTF 1.1.3 from the same ngspice source tree as AMD, built separately
with MSVC `/LD /MD /O2` from btf_order.c, btf_maxtrans.c and
btf_strongcomp.c, exporting btf_order. Keep the two DLLs on PATH.
No KLU numeric backend, vcpkg build or Linux build was exercised.

Use the same 1 ns FD and DD diagnostic decks and CLI outputs as
ARCH-LIN-008. Compare natural, AMD, BTF plus AMD (BTF), and BTF plus
prediction (Predict). Run AMD, Predict, BTF, natural then reverse.
The host was shared. CPU and elapsed observations are seconds.

| Ring | Policy | CPU seconds | Wall seconds |
|---|---|---:|---:|
| FD | Natural | 3.906 / 4.031 | 7.723 / 5.159 |
| FD | AMD | 3.688 / 4.047 | 10.913 / 5.986 |
| FD | BTF | 3.719 / 3.703 | 8.376 / 4.796 |
| FD | Predict | 3.203 / 3.609 | 7.930 / 6.169 |
| DD | Natural | 13.672 / 13.688 | 18.771 / 16.641 |
| DD | AMD | 6.172 / 5.750 | 21.122 / 8.255 |
| DD | BTF | 5.547 / 5.828 | 8.782 / 7.560 |
| DD | Predict | 5.625 / 5.734 | 16.937 / 7.787 |

Both rings formed seven structural blocks. FD recorded 34558 predictions
and 2785 exact hits. DD recorded 45327 and 2588. CSV hashes matched
between passes within each mode. Natural and AMD reproduced their
ARCH-LIN-008 hashes. Prediction saved CPU time on FD versus BTF alone
in both trials. DD results were mixed. Two passes on a shared host
do not establish a consistent wall-time gain.

Using the ARCH-LIN-008 oracle commands on the same shortened inputs,
ngspice-47+ took 1.039 s FD and 1.510 s DD wall. The debug RSpice
case runner with a live reference and added `.print tran v(out)`
took 8.810 s FD (zero reported mismatches) and 4.546 s DD (ten).
The harness checks one signal. V2 writes all signals. These timings
do not isolate solver kernels.

With the same all-signal comparison and interpolation as ARCH-LIN-008,
all four policies missed 1781/3720 FD and 8481/10332 DD values at 1 ns.
BTF versus Predict v(out) RMS errors were 0.503549 / 0.503549 V FD
and 0.379060 / 0.379067 V DD. No phase alignment was applied.

### Six-nanosecond diagnostics

Repeat with the frozen ARCH-LIN-008 stock and refined references, using
1e-4 relative plus 1e-6 V or 1e-9 A absolute on the reference grid.
The 3 ps and 1.25 ps rows are refined references only.

| Reference | BTF misses | Predict misses | Values | BTF / Predict v(out) RMS error (V) |
|---|---:|---:|---:|---:|
| FD stock | 9475 | 9475 | 25200 | 0.330086 / 0.330068 |
| FD 3 ps | 31704 | 31704 | 120840 | 0.042268 / 0.042262 |
| FD 1.25 ps | 76370 | 76372 | 288840 | 0.095504 / 0.095509 |
| DD stock | 44655 | 44650 | 61500 | 0.387722 / 0.387738 |
| DD 3 ps | 223284 | 223154 | 330296 | 0.305816 / 0.305816 |

FD accepted steps / retries changed from 2077 / 713 to 2076 / 710.
DD changed from 4212 / 1646 to 4209 / 1657. Prediction reduced DD
misses but increased stock DD RMS error and finest FD misses. Neither
ring agrees with ngspice. Keep both policies experimental. These tests
do not qualify the original 50 ns decks.

### Verification

* Release CTest 18/18 (`ctest --test-dir <build> -j2 --timeout 600 --output-on-failure -E public_qualification`).
  Includes 3000 seeded malformed decks (0x5EED2026) and 64 real/complex
  star trials per ordering (0xDE6). The off-diagonal matching case
  exposed three blocks and retained its off-block couplings. With
  both provider defines omitted the linear suite passed 15/15 including
  explicit refusal. Conflicting ordering flags returned 2, incompatible
  adaptive prediction returned 4.
* `spice_v2_soi_charge_tests <provider> <corpus>` passed. Original
  exact modes still require bitwise replay. The first attempt to compare
  predicted and unpredicted trajectories bitwise failed at DD (exit 31).
  Diagnostics after limiting prediction to nonconverged updates measured
  a peak time shift of 1.21e-22 s and a peak absolute scalar difference
  of 1.61e-12. The separate prediction test checks every sample within
  1e-20 s, 1e-10 V and 1e-12 A of full evaluation, with identical
  retry counts and bitwise replay with converged stamp reuse enabled.
  No ngspice comparison thresholds changed.
* Replayed the nine ARCH-LIN-008 SOI cases via Run-OriginalCorpus
  with both new flags and Compare-OriginalCorpus against ngspice.
  Nine agreed across body, charge and AC checks. No full corpus run.
* Two targeted mutants detected. Replacing the singleton permutation
  with zero failed the structural tests. Disabling prediction failed
  the one-ULP case (exit 41). StrictDoc 0.30.4 parsed all six files.
* LLVM coverage from M2a and SOI charge tests (line / branch) was
  91.57% / 81.62% sparse_lu.cpp, 84.29% / 82.50% klu_solver.cpp,
  78.12% / 62.71% analyses.cpp, 56.39% / 36.93% newton.cpp and
  51.47% / 37.75% osdi_loader.cpp. CLI and external libraries were
  unmeasured.

Raw logs and waveforms remain in E:/Artifacts/Spice-V2-btf-652896e.
Final CLI SHA-256 47DC36929995EEC9EAF8072B57348014592AC21FF8A033497472A1106F8A2E27.
BTF DLL SHA-256 AC0F691F884BF2F6B44CE22D4B5690E5B2E7222727D6348625A4FA0011A5F198.

## SOI accepted-error timestep control (ARCH-QUAL-048, proposed)

Use `--soi-pi` on a B3SOI trapezoidal transient to damp the next
proposal with the last two accepted voltage error estimates. Do not
combine with generic adaptive control, fixed SOI growth limiting or a
checkpoint session. Default step selection is unchanged.

At RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074 inspect
`crates/rspice-core/src/engine/transient/truncation.rs` for endpoint
current tolerances, charge differences and order-dependent step roots.
`state_recovery.rs` limits growth according to source activity and
integration mode. V2 keeps its own charge and voltage tests. This
experiment changes only what happens after acceptance.

For a usable trap estimate let r = min(2, 0.85 / cbrt(voltage norm)).
The additional ceiling on the next interval is h times r^0.7 divided
by previous_r^0.4. The gains are experimental. Do not apply the filter
until a second estimate is available. Rejection cannot publish an
estimate. A breakpoint, BE restart or missing estimate clears history.
The original rejection threshold, source corner handling, TMAX, step
floor, Newton criteria and model equations still apply.

### Ring diagnostics

Repeat the ARCH-LIN-009 Release setup on base 99c0f2b. Shorten only
the original ring51 stop time to 6 ns as in ARCH-QUAL-044. Use

```text
spice_v2_cli run ring51.cir --btf-amd-order --reuse-soi-stamps --csv base.csv --json base.json
spice_v2_cli run ring51.cir --btf-amd-order --reuse-soi-stamps --soi-pi --csv pi.csv --json pi.json
ngspice_con -n -b -r ring51.raw -o ring51.log ring51.cir
```

Use ASCII raw and repeat the oracle with only TMAX changed via
`.tran 0.2n 6n 0 <limit>`. Use `Measure-SoiRing.ps1 -Csv pi.csv -Raw ring51.raw -StopNs 6`
on completed runs. The script still defaults to 50 ns. Require both
time axes to cover the specified interval. Pair 1 V rising edges
in order after 3 ns. Lag below is the last paired V2 edge minus the
reference edge in ps. No time shifts. RMS is unaligned v(out) in V.
Misses cover all mapped signals at the reference times with the
ARCH-LIN-008 bounds. Each pair is baseline / PI.

| Reference | Last lag ps | RMS V | Misses | Values |
|---|---:|---:|---:|---:|
| FD stock | -54.4258 / -55.4775 | .330086 / .335116 | 9475 / 9446 | 25200 |
| FD 3 ps | -1.6310 / -2.6827 | .042268 / .058603 | 31704 / 31424 | 120840 |
| FD 1.25 ps | 2.6583 / 1.6067 | .095504 / .079491 | 76370 / 71801 | 288840 |
| FD 0.625 ps | 3.3250 / 2.2733 | .113005 / .097540 | 154592 / 146770 | 576840 |
| DD stock | -29.6936 / -30.0085 | .387722 / .393949 | 44655 / 44811 | 61500 |
| DD 3 ps | -2.3319 / -3.3370 | .305816 / .303545 | 223284 / 224428 | 330296 |

V2 produced two edges in each run. Stock DD had only one reference
edge, so its lag describes the first edge only. Other completed
references had two. ngspice-47+ aborted DD at 2, 1.25 and 0.625 ps
near 5.271, 5.266 and 5.137 ns respectively (timestep too small,
ve#branch). All three partial files were rejected. The two finest
FD comparisons improved, while stock and 3 ps edge errors increased.
Neither ring qualifies. A two-edge diagnostic cannot demonstrate
long-term phase stability.

### Cost and retries

In pass one, use the previous Release binary and a probe linked with
the rebuilt analysis and CLI objects (MSVC /O2 /Ob2 and prior Release
libraries). In pass two, use the fresh Release build for both policies
in reverse order. Both CSVs reproduced their respective SHA-256 hashes
across builds on each circuit. All times below are seconds.

| Ring | Mode | Accepted | Retries | CPU 1 / 2 | Wall 1 / 2 |
|---|---|---:|---:|---:|---:|
| FD | Base | 2077 | 713 | 22.844 / 22.906 | 50.449 / 44.044 |
| FD | PI | 2308 | 501 | 22.203 / 22.313 | 31.107 / 52.608 |
| DD | Base | 4212 | 1646 | 54.359 / 53.875 | 104.004 / 63.226 |
| DD | PI | 4865 | 1100 | 53.031 / 53.359 | 102.836 / 94.785 |

PI trades retries for more accepted steps. Total attempted solves
increased on both decks. Measured process CPU declined slightly in
each pass but wall times were inconsistent under concurrent work.
There is no established speedup. Keep the controller opt-in.

Stock ngspice-47+ wall time was 3.384 s FD and 20.176 s DD. Completed
refined runs took 5.639, 6.644 and 8.496 s FD at 3, 1.25 and 0.625 ps,
and 54.616 s DD at 3 ps. The RSpice debug harness with live ngspice
and only an added `.print tran v(out)` took 25.879 s FD and 34.772 s DD
and reported one and seven mismatches respectively (1e-4 relative,
1e-9 absolute). This is an output-only harness comparison with different
work and reporting overhead from V2 all-signal export.

### Verification

* MSVC 19.44 x64 Release via CMake/Ninja. CTest passed 18/18
  (`ctest --test-dir <build> -j2 --timeout 600 --output-on-failure -E public_qualification`),
  including 3000 mutated parser inputs at seed 0x5EED2026.
  The separate SOI charge executable passed the DD/FD/PD analytic
  ramp, deterministic replay, TMAX and incompatible-mode checks.
  At 1e-5 relative tolerance the predicted 1 V RC crossing was
  79.9755 / 79.9752 / 79.9752 ps against the analytic bracket
  79.97 to 79.98 ps. Retries fell from 28/4/12 to 16/2/9 while
  peak voltage errors fell below 55 microvolts. Removing the PI
  ceiling was detected by the tight RC test (exit 51).
* Replayed the nine SOI cases through Run-OriginalCorpus with
  `--btf-amd-order --reuse-soi-stamps --soi-pi` and compared with
  ngspice via Compare-OriginalCorpus. Nine agreed. CLI combinations
  with adaptive, fixed growth or BE returned 4 and checkpoint returned 2.
* SoiRingPhase.ps1 passed both intervals and five negative checks.
  Measure-SoiRing rejected all three actual incomplete DD references.
  StrictDoc 0.30.4 parsed six files. No full corpus or GPU run.
* LLVM coverage of analyses.cpp with the SOI charge executable was
  51.64% lines and 38.75% branches. CLI, PowerShell and provider code
  were unmeasured. Targeted mutation only.

Evidence under E:/Artifacts/Spice-V2-phase-99c0f2b. SHA-256 follows.

```text
baseline 47DC36929995EEC9EAF8072B57348014592AC21FF8A033497472A1106F8A2E27
probe EC5554E30F4B9E31564736314140505B13B77BC3183D650AFBD178D74AC48333
release BD3C754439281794A3FD2C06C00073788C3AD49754CF69B370F3994C28F0AAAF
ngspice 12BC57018AA5142D28065704D09BC6B06DA2A3886F7864CA042ED4824CCF910F
```

### ARCH-QUAL-049 DD contact charge and edge resolution

Base 9a8cdce, Windows x64 Release MSVC 19.44 /O2 /Ob2, AMD/BTF as in
ARCH-QUAL-048. Rebuild the optional provider with the CLI. The old
provider has no b3soidd_resistive descriptor. This remains a local
ngspice-derived qualification kernel (e8285746c73a8229cf922487c8ccfcf6bea61bce).
No vendor implementation is redistributed.

Source comparison with RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074
(crates/rspice-core-devices/src/device/mosfet/b3soi/dd.rs and dd/eval.rs,
rspice-core/src/engine/transient/truncation.rs) found separate floating,
ideal and resistive modes and per-device body charge history. The
ngspice b3soiddset.c setup adds B behind P in the last case. V2 used to
reserve only five rows and reject the kernel's sixth node. Reserve six
rows for five external pins only in this case. Keep the existing kernel
body-current law, dynamic Qb and compensating source charge. DEBUG=-1
expansion is outside this descriptor. No changes to floating-body physics.

From the x64 developer shell with validated paths as in ARCH-QUAL-048,
use a fresh output directory and the pinned original corpus. Set the
provider directory to that output. Commands below use PowerShell variables.

```powershell
& ./v2/scripts/Build-SoiQualification.ps1 -Source $ns -Output $o
cmake --build $new -j4
ctest --test-dir $new -j2 --timeout 600 --output-on-failure -E public_qualification
ctest --test-dir $new --timeout 600 --output-on-failure -R public_qualification
& "$new/spice_v2_soi_charge_tests.exe" $o $a
& ./v2/tests/SoiQualification.ps1 -Corpus $a -Engine $engine -Provider $o -Ngspice $ng -Output $o
& ./v2/tests/SoiBodyMapping.ps1 -Output $o
& ./v2/tests/SoiDdContact.ps1 -Corpus $a -Engine $engine -Provider $o -Ngspice $ng -Output $o
```

The three generated N1 fixtures have VD 1.5 V, VP 0.3 V, a 1 mV gate
pulse and RBODY 100, RBSH 1000 or both. All failed before the change.
Compare all six node voltages and five branch currents at every ngspice-47+
time without phase adjustment (1e-4 relative plus 1 uV or 1 nA absolute).
With only the topology repair, stock passed but linear interpolation
across each slope change missed gate and substrate current at the first
refined samples, 12 misses per case. Limit the first BE step after a
corner to the existing startup resolution, here 20 fs. This takes 181
accepted intervals instead of 169 in the combined case, with zero retries.
The same native CSV now passes both references for each fixture.

| Reference | Samples per case | Mismatches / comparisons across three |
|---|---:|---:|
| Stock .tran 2p 300p | 170 | 0 / 5610 |
| TMAX 0.5 ps | 618 | 0 / 20394 |

The independent accepted-interval KCL check found peak body residual
1.91602e-29 C for the combined contact and 3.28537e-28 C on the
floating 2 V pulse (51 accepted, eight retries). Bound 1e-22 C.
Moving Qb onto P in a disposable DD module failed the charge test at
exit 57. Five malformed/unsupported cases rejected. Nine existing SOI
oracle cases agreed and four hierarchical mapping checks passed.
18 CTests plus public qualification passed, including the 3000-deck
malformed input test (0x5EED2026). StrictDoc 0.30.4 parsed six files.
LLVM 23 instrumented DD adapter coverage on the charge suite was
312/372 lines and 167/224 branches. Vendor objects were uninstrumented.

The same charge test with clang-cl /Od /clang:-fprofile-instr-generate
/clang:-fcoverage-mapping on the two C++ units reported 481/922 lines
and 290/732 branches in analyses.cpp and 1182/8389 lines and 652/7888
branches in spice_parser.cpp. These are narrow test scopes. No PowerShell
coverage was measured.

Repeat the ARCH-QUAL-048 baseline CLI command (BTF AMD, stamp reuse,
no PI) on the 6 ns DD ring in candidate/base/base/candidate order.
Wall seconds 35.094 / 51.584 / 62.243 / 64.712 and CPU seconds
32.469 / 44.422 / 54.109 / 58.484 under variable shared load.
The two-run wall averages were 49.903 s candidate and 56.914 s base.
No aggregate slowdown observed, insufficient timing stability for a
speedup claim. Each CSV was identical with 4212 accepted intervals,
1646 retries and 5858 stamp reuses. SHA-256 identifiers follow.

- CSV 167B64246C8EE99B268A4CE3AB70AAB59D065714167CEC561E65FE89CC52FFD2
- Candidate FA4E1C4E6F699F6E6881F9B0B27DBD8032ED17A75981DF937D4C32FF0150A7D0
- DD CB1AEC496066CDE70D659635B9CA599FC01F96F01FCD806B0C97B515225A0FC7
- Oracle 12BC57018AA5142D28065704D09BC6B06DA2A3886F7864CA042ED4824CCF910F
- N1 card 6DDAF77E821457DC4B0A89E3BB7664C4E9F81CFD211F39F9F89C3BD5B6FD0FA8

The generated fixtures add zero original corpus passes.
At VP 0.1 V the combined case still fails Newton recovery. Stock ngspice
reported about -65.25 V initial internal B after transient OP recovery,
so this is unresolved. The 6 ns floating ring remains a diagnostic.
Measure-SoiRing.ps1 -StopNs 6 on the unchanged ARCH-QUAL-048 references
gave -29.694 ps lag for the single stock pair and -2.332 ps for the
last of two refined 3 ps pairs. Unshifted output RMS remained 0.387722
and 0.305816 V. Neither waveform agrees. RSpice review was source only.

### ARCH-QUAL-050 DD operating-point integrity

Base 571d95f, same MSVC x64 Release, AMD/BTF and external SOI build,
ngspice-47+ and N1 card as ARCH-QUAL-049. Repeat those commands with a
fresh build and output, using ctest --test-dir $new -j2 --timeout 600
--output-on-failure for all 19 CTests. Rebuild the provider too. Replacing
only the CLI leaves the old device behavior in place.

At P = 0.1 V and 0.24 V the original standalone OP returned B =
-7.87915545924519e19 and -3.69500350249764e18 V. The DD kernel adds
a body-source shunt of 1e-6 times the configured 1e-20 S GMIN.
Multiplying those voltages by 1e-26 S accounts for the negative of
the remaining body current to the displayed precision. A finite result
can therefore balance numerically while losing even the thermal voltage
scale. The old transient failed at the first integration step.

RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074 dd.rs and dd/eval.rs
and ngspice b3soiddld.c separate resistive contact behavior from the
floating-body DC floor. Reusing that floor for a contact would change
the device equations. Instead reject a resistive DD trial when either
junction bias rounds to itself after adding kT/q. This is a precision
guard, not a model validity bound. The solver evaluates a failed relaxed
anchor once without the artificial continuation shunt. It reports signed
KCL in A and trial voltage in V, without publishing the anchor. This
diagnostic does not establish that a root cannot exist.

| P (V) | Stock / refined initial B (V) | Last relaxed trial, physical B residual (A) |
|---|---:|---:|
| 0.10 | -65.25093477 / -65.25093477 | 7.879187e-7 |
| 0.24 | -22.14703884 / -22.14703884 | 3.695224e-8 |

Both ngspice runs used transient OP recovery after DC stepping failed.
Changing TMAX to 0.5 ps did not independently validate the shared startup.
At the 0.1 V oracle's initial B, probing V2 with the prescribed terminal
voltages gave 7.87938e-7 A on the body row. These cases remain unresolved.
Both OP and transient startup now exit 4 without CSV/JSON publication.
The unshunted reverse diode test independently checks the expected 1 mA
residual, signal identity and unchanged solver input on repeated failure.

SoiDdContact.ps1 now includes combined contacts at 0.25, 0.26, 0.27,
0.28, 0.35 and 0.40 V alongside the three original 0.30 V cases.
All nine matched stock (0/16830 misses) and refined (0/61182) at the
ARCH-QUAL-049 bounds. The six additional generated cases also passed on
the previous binary. No new original corpus passes. The prior nine SOI
comparisons and accepted-charge checks passed separately.

A harder diagnostic replaces the combined deck's gate pulse with 1.2 V DC
and uses VP pulse(0.3 0.1 20p 100p 100p 50p 400p). Matching native and
oracle .tran steps of 2, 0.5 and 0.125 ps over 300 ps produced 14/1870,
4/6820 and 2/26620 misses respectively. The contact can enter the low
bias region dynamically. Current discrepancies remain under investigation.

19/19 CTests passed including seeded parser fuzz (0x5EED2026) and SIMD
properties (50 trials, seed 20261130). StrictDoc 0.30.4 parsed all six documents. Removing the guard
by loading the previous DD module reproduced the false OP success, caught
by the exit/output gate. LLVM 23 clang-cl /Od profile generation and
coverage mapping for CLI transients at 0.1, 0.24, 0.245, 0.3 and 0.4 V
covered 316/381 lines and 121/188 branches of newton.cpp, 314/364 lines
and 160/230 branches of the DD adapter. No vendor or PowerShell coverage.
SHA-256 CLI 1BDF478F951B3100627C38C24584D414A1E708490AD7C7898476D5126546DAF9
and DD C33D1D440002F9B489B84A69E6CD674AE97C47147544A3D1C56276E60DCF40A8.

Repeat the 6 ns DD ring baseline command from ARCH-QUAL-048 with stamp
reuse and BTF AMD. The sequential run took 36.463 s base and 49.148 s
candidate (33.516 and 43.656 CPU seconds) under changing load. To compare
under shared contention, run both concurrently in separate output files,
candidate launched first then base launched first in the second pair.
Base / candidate wall seconds were 56.555 / 56.606 and 54.062 / 54.177.
CPU seconds were 51.828 / 52.219 and 49.719 / 49.688. The paired
candidate mean wall time was 0.15% higher. These short trials cannot
exclude a small regression. All six CSV hashes matched ARCH-QUAL-049,
with the same unresolved oscillator phase errors.

### ARCH-QUAL-051 DD pulse restart

Base 7eb82a9. Repeat the ARCH-QUAL-050 Windows x64 Release build,
19 CTests, standalone charge test, SoiQualification.ps1 and
SoiDdContact.ps1 with fresh E: output and the same DD provider and
ngspice-47+ executable. CLI SHA-256
F38BB72D0E5FDDD8E242052ECD95D8FD80909F9B091878DB7B990A7222D03A23.

RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074 separates source
activity from breakpoint control in engine/transient/step_control.rs.
Its DD charge equations in device/mosfet/b3soi/dd/eval.rs put stored
body charge on B. This was source review only. In V2, one resistive
DD instance used to shorten every source restart to startup resolution.
At P a finite ramp changes contact current continuously. When only
grounded voltage pulses drive those contacts, use the standard BE
restart. Keep the smaller cap for direct gate drive or uncertain coupling.
Classify once per transient. No changes to the kernel, LTE rules,
comparison bounds, accepted history, or signal mapping.

The same combined-contact VP pulse as ARCH-QUAL-050 now has 169
accepted intervals instead of 181 at 2 ps, with no rejected trials.
All 11 voltages and currents were compared without shifting the time axis.
The drive starts at a valid 0.3 V operating point. This does not solve
the separate 0.1 V DC problem.

| Requested step on both engines | Before misses | After misses | Comparisons |
|---|---:|---:|---:|
| 2 ps | 14 | 0 | 1870 |
| 0.5 ps | 4 | 0 | 6820 |
| 0.125 ps | 2 | 0 | 26620 |

These are three resolutions of one generated fixture, zero additional
original decks. The nine fixed-bias contacts still passed stock and
TMAX-refined references. Nine prior SOI comparisons passed separately.

Cross-grid accuracy remains open. Using linear interpolation from the
2 ps trace to the 0.5 and 0.125 ps references, all-signal misses rose
from 42 to 59 and 181 to 230 respectively. For i(vp) alone, the peak
absolute errors fell from 55.18 to 46.72 nA and 68.46 to 53.85 nA near
59.7 ps. Unweighted RMS fell from 3.224 to 3.055 nA and 3.362 to
3.209 nA. These statistics do not replace the pointwise gate.

Forward and reversed contact drives retained a 200 fs first interval at
each of four corners. Gate, mixed and 1 fF loaded drives retained 20 fs.
Worst accepted body imbalance across all five was 2.12e-29 C.
Linking the new test against the previous analysis library caught the
old restart at exit 58. LLVM 23 clang-cl /Od with profile generation
and coverage mapping on the standalone charge test measured analyses.cpp
at 509/951 lines and 322/774 branches. No PowerShell or kernel coverage
in that run. StrictDoc 0.30.4 parsed six documents.
All 19 CTests passed including 3000 malformed parser trials (0x5EED2026)
and 50 SIMD property trials (20261130).

Repeat the ARCH-QUAL-050 concurrent 6 ns DD ring benchmark, reversing
launch order between pairs. Base / candidate wall seconds were
72.636 / 73.194 and 64.120 / 64.697. CPU seconds were 55.219 / 55.922
and 52.516 / 52.266. Mean wall time was 0.83% higher on the candidate.
Two pairs under contention cannot establish a stable performance delta.
All four CSV hashes matched ARCH-QUAL-049. Floating ring phase is unchanged.

## Coarse output and retry recovery (ARCH-QUAL-052 and ARCH-QUAL-053)

On base d91e67c, MSVC 19.44 Release, both experiments default off.
RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074 separates linear output
interpolation from accepted points in crates/rspice-core/src/analysis/transient.rs.
Its engine/transient/step_control.rs limits growth around recovery events
and truncation.rs tracks individual terminal charges. This was source review.
The two V2 experiments below use different algorithms.

### CSV projection

Use `run pulse.cir --csv display.csv --csv-subdivide 8 --json run.json`
for a single transient without checkpointing. Factors 2 through 32 insert
samples at equal fractions of each accepted interval, subject to a conservative
10 million cell budget. JSON samples still counts the original knots.
Use the original CSV for comparison and measurements. The optional output
uses weighted harmonic interior tangents as in the
[SciPy PCHIP notes](https://docs.scipy.org/doc/scipy/reference/generated/scipy.interpolate.PchipInterpolator.html).
V2 uses local secants at boundaries and source corners. The four-point
stencil works directly on accepted rows without a Python runtime or a
second spline representation. Interpolating signals independently does
not impose KCL on synthetic samples.

Repeat tests/SoiDdContact.ps1 as in ARCH-QUAL-051 with ngspice 47+.
Nine contact cases agreed on both grids. The 300 ps pulse agreed on each
matching grid (0/1870, 0/6820, 0/26620). Comparing the same 2 ps solution
against finer oracle times gave the following linear / 8x projection results.
Use linear evaluation between CSV rows at each reference time for i(vp).
RMS weights every reference sample equally.

| Reference | All missed / total | Peak nA | RMS nA |
|---|---:|---:|---:|
| 0.5 ps | 59 / 60 of 6820 | 46.72 / 43.05 | 3.055 / 3.157 |
| 0.125 ps | 230 / 247 of 26620 | 53.85 / 50.63 | 3.209 / 3.277 |

Peak error improved near 59.6 ps. RMS and miss counts worsened.
Subdivision cannot recover unresolved current dynamics.

### Retry growth

Repeat the 6 ns ring51 commands above with `--btf-amd-order --reuse-soi-stamps`
and add `--soi-retry-growth` only to the candidate. After a truncation
rejection the next successful non-corner recovery caps growth at 1.5x
for one proposal. Corner restart takes precedence. Use SOI trap without
PI, fixed growth, adaptive or checkpoint options. Compare via
`Measure-SoiRing.ps1 -Csv retry.csv -Raw ring51.raw -StopNs 6` and
repeat for previously frozen ngspice TMAX refinements. Unshifted
baseline / retry results follow. Stock refers to the original step
settings on the shortened deck. DD stock has only one paired rise.

| Reference | Last lag ps | Output RMS V |
|---|---:|---:|
| DD stock | -29.6936 / -29.6930 | 0.387722 / 0.387528 |
| DD 3 ps | -2.3319 / -2.2302 | 0.305816 / 0.305782 |
| FD stock | -54.4258 / -54.5331 | 0.330086 / 0.330633 |
| FD 3 ps | -1.6310 / -1.7383 | 0.042268 / 0.043555 |
| FD 0.625 ps | +3.3250 / +3.2177 | 0.113005 / 0.111612 |

DD accepted/rejected steps changed from 4212/1646 to 4188/1559,
FD from 2077/713 to 2071/658. DD finer aborted references were excluded.
The FD ranking depends on the oracle grid. Neither ring qualifies.
No full-length deck or corpus pass is inferred.

### Verification

Build spice_v2_cli and tests with CMake Release and Ninja -j4.
CTest -j2 --timeout 600 passed 19/19 including the 3000 parser mutations
(seed 0x5EED2026) and 1000 monotonicity trials (seed 20261229).
Qualification.ps1 passed 2300 assertions. Run spice_v2_soi_charge_tests
with provider and corpus directories for DD, FD and PD replay and
incompatible-controller checks. A separate constant-unit-tangent mutant
failed the nonuniform cubic midpoint check. No exhaustive mutation run.
LLVM 23 clang-cl instrumented SOI charge and C++26 test targets measured
29/29 lines and 14/18 branches in output_segment.hpp and 515/957 lines
and 332/786 branches in analyses.cpp. CLI and other linked libraries
were outside that coverage scope.

Two concurrent triples per family, with launch order reversed on repeat.
Columns give old / new default / retry seconds, including native CSV
and JSON. The first triple overlapped other verification work.

| Run | Wall | CPU |
|---|---:|---:|
| DD 1 | 130.106 / 130.017 / 126.316 | 60.672 / 61.484 / 59.453 |
| DD 2 | 106.472 / 106.102 / 104.234 | 66.750 / 66.875 / 66.766 |
| FD 1 | 41.901 / 43.750 / 41.416 | 27.219 / 27.094 / 26.734 |
| FD 2 | 35.367 / 34.969 / 33.224 | 26.844 / 27.484 / 26.969 |

Repeat CSV hashes matched for all modes. Old and new default were byte
identical in each family. Default FD wall time increased 4.4% in run one
and decreased 1.1% in run two. Two trials cannot exclude a regression.
Extra display output was excluded from the solver timings. Local evidence
under Spice-V2-interp-d91e67c includes finaltime.log and revtime.log.
Release CLI SHA-256 C5E21FAA959A9D449A1183580C01968E4E1929461E745153022A8ADB1D046D6A.

## ARCH-QUAL-054 DD contact current resolution

Base fd9acfc, Windows x64 MSVC 19.44 Release. RSpice source
29c28a022625fd7cc2c56ead1cce2d3066663074,
crates/rspice-core/src/engine/transient/truncation.rs,
b3soi_ngspice_truncation_limit monitors qb, qg and qd. It does not
supply a separate current error estimator for the uncharged P contact.
V2 already checks terminal charges. This experiment reuses the adaptive
chord estimate for the algebraic source current. It does not change
device charge equations or use interpolated display points.

Repeat tests/SoiDdContact.ps1 as above. On pulse/2.cir compare

```text
spice_v2_cli run 2.cir --csv default.csv --json default.json
spice_v2_cli run 2.cir --soi-contact-lte --csv contact.csv --json contact.json
```

Use a single uncheckpointed trapezoidal transient with continuous
ground-referenced PULSE sources confined to resistive DD contacts.
No external loads, gate pulses or other dynamic drive. For intervals
k then h and corresponding current increments d0 and d1, estimate
midpoint error as abs(d1 - h/k * d0) * h / (4 * (h+k)). Compare with
1 nA plus 0.001 times the larger absolute endpoint current by default.
Limit the next proposal to 0.85 h times the square root of tolerance
over error. Apply the existing rejection threshold and reset the slope
at source corners. This is a local estimate, not a global error bound.

The coarse pulse spans a current peak between 59 and 61 ps. Refinement
accepted 178 intervals with 8 retries versus 169 with none. At the
same reference times as ARCH-QUAL-052, using native rows only, each
pair below gives default / contact control. ngspice 47+ tolerance
remains 1 nA or 1 uV absolute plus 0.0001 relative.

| Reference | Misses | i(vp) peak error nA | i(vp) RMS error nA |
|---|---:|---:|---:|
| 2 ps | 0 / 9 of 1870 | 0.056 / 1.483 | 0.018 / 0.308 |
| 0.5 ps | 59 / 24 of 6820 | 46.72 / 11.88 | 3.055 / 0.642 |
| 0.125 ps | 230 / 78 of 26620 | 53.85 / 22.24 | 3.209 / 0.871 |

The optional mode loses stock agreement. Finer comparisons still fail.
These generated fixtures do not add an original corpus pass.
Run spice_v2_soi_charge_tests with provider and corpus directories.
Both contact polarities reached 300 ps with peak hidden-body charge
imbalance 2.33e-29 C. Loaded, mixed, gate drive and zero absolute
current tolerance were rejected for this mode. A single mutation
disabling the defect limit failed with code 69. LLVM 23 clang-cl
coverage of analyses.cpp in the SOI charge executable was 540/983
lines and 359/816 branches. CLI and provider code were unmeasured.

CTest -j2 --timeout 600 passed 19/19 including the seeded parser and
interpolation tests listed above. StrictDoc 0.30.4 parsed all six files.
Additional CLI checks rejected adaptive, BE and checkpoint combinations
without CSV output.

Median wall time in ms for CLI run with native CSV and JSON on the
2 ps pulse, one warmup per mode then nine rotating triples, old /
new default / contact refinement. During compilation and differential
testing the medians were 1210 / 1480 / 1421. Repeating after CTest
finished gave 298 / 289 / 280. Default CSV matched the old binary
byte for byte. Startup and I/O are included. The variability precludes
a solver speedup claim. No oscillator or full corpus rerun in this slice.
Evidence directory Spice-V2-charge-fd9acfc on the artifact drive.
Release CLI SHA-256 5CA53E83AD382CC97BC20AB45CADD9CB32BEA547FE9E315F92111620B175843C.

## ARCH-QUAL-055 Contact bends and floating ring drift

Base 0e484ef, x64 MSVC 19.44 Release. At RSpice
29c28a022625fd7cc2c56ead1cce2d3066663074 the actual DD stamp in
crates/rspice-core-devices/src/device/mosfet/b3soi/dd.rs uses a linear
body-tie conductance. The overview still lists this as deferred.
The ngspice DD load function b3soiddld.c instead uses bias-dependent
conductance for RBODY > 0 and limits the contact potential. No jump in
current was demonstrated. The resolved features look like sharp changes
of slope. Retain V2's constitutive law and refine its sampling.

For --soi-contact-lte project the accepted and trial P conductance rows
onto the same voltage increment. This gives endpoint tangent increments
L and R in amperes. Use the signed source-current increment D and
intersect at (D-R)/(L-R) of the trial interval. For reversals or slope
changes beyond a factor of two, retry at this fraction (clamped to
0.1 through 0.8) if the intersection is interior and the chord defect
exceeds the current absolute tolerance. Keep the tighter ordinary
proposal. The cache advances only after acceptance. No extra model call
or reference data is required. The estimator cannot certify arbitrary
unobserved features between two knots.

Repeat the ARCH-QUAL-054 pulse procedure on the original 2 ps grid.
Old / new opt-in results using the existing tolerances follow.

| ngspice grid | Misses | Peak current error nA | RMS nA |
|---|---:|---:|---:|
| 2 ps | 9 / 10 of 1870 | 1.483 / 1.643 | 0.308 / 0.341 |
| 0.5 ps | 24 / 14 of 6820 | 11.88 / 1.48 | 0.642 / 0.310 |
| 0.125 ps | 78 / 47 of 26620 | 22.24 / 1.50 | 0.871 / 0.315 |

Both accepted 178 intervals. Retries increased from 8 to 9. Keeping
TSTEP at 2 ps, use .tran 2p 300p 0 0.0078125p and ngspice_con -n -b
with ASCII RAW as above. The 38,417-point diagnostic supplies the two
samples at 59.53515625 and 230.43359375 ps in soi_charge_tests.cpp.
Peak current in the first window was 4.921341 uA versus 4.920787 uA
at TMAX 0.03125 ps. Both polarities met the original comparison bounds
at both probe times. Removing intersection refinement failed test 72.
Worst refined hidden-body balance was 1.95e-29 C. Neither agreeing
probe points nor a lower miss count qualify an entire trace.

### Floating DD and FD recovery

RSpice engine/transient/step_control.rs applies additional growth
constraints during recovery. Its B3SOI truncation checks major terminal
charges separately. These observations came from source inspection.
V2 keeps its charge tests and extends ARCH-QUAL-053 from one to two
accepted proposals while refreshing the predictor history. A geometric
mean cap based on the rejected interval was discarded after DD 3 ps
and FD 0.625 ps last rising errors increased and FD retries grew to 681.

Repeat the ARCH-QUAL-053 6 ns commands with --soi-retry-growth enabled
in both releases. Measure-SoiRing.ps1 reports rising and falling edges
at 1 V from 3 ns, paired in order. Drift compares equal spans between
the first and last paired rises, divided by their cycle count. With
fewer than two paired rises it is unavailable. Post-startup RMS uses
all oracle points from 3 ns without time shifts. Old / new values follow.

| Reference | Last rise lag ps | Last fall lag ps | RMS after 3 ns mV | Full RMS V |
|---|---:|---:|---:|---:|
| DD stock | -29.693 / -29.671 | -57.293 / -57.245 | 356.01 / 355.77 | 0.387528 / 0.387318 |
| DD 3 ps | -2.230 / -2.171 | -1.374 / -1.326 | 12.66 / 12.30 | 0.305782 / 0.305851 |
| FD stock | -54.533 / -54.701 | -37.979 / -38.026 | 292.22 / 292.79 | 0.330633 / 0.330997 |
| FD 3 ps | -1.738 / -1.906 | -1.369 / -1.416 | 12.51 / 13.37 | 0.043555 / 0.043360 |
| FD 0.625 ps | +3.218 / +3.050 | +1.952 / +1.905 | 19.66 / 18.76 | 0.111612 / 0.111951 |

DD stock had one reference rise versus two native. Other rows had
two paired rises and one fall. DD 3 ps drift changed from -1.977 to
-1.939 ps/cycle. FD 0.625 ps changed from +2.514 to +2.365 ps/cycle.
Each estimate spans only one cycle. Startup still dominates the
refined DD RMS. No complete 50 ns ring or new corpus pass is claimed.

### Verification and timing

CTest -j2 --timeout 600 passed 19/19, including the existing seeded
parser (0x5EED2026) and interpolation (20261229) tests. SoiRingPhase.ps1
checked unequal counts, drift, falling edges, missing pairs, three
malformed traces and two incomplete runs. All six documents parsed with
StrictDoc 0.30.4. The nine DD contact fixtures agreed on each matched
grid. The default 2 ps pulse CSV was byte-identical to the prior one.
LLVM 23 clang-cl coverage of analyses.cpp in the SOI charge test was
570/1013 lines and 384/842 branches. No coverage instrumentation of the
PowerShell scripts, provider or release benchmarks. One targeted mutant
was tested. No full mutation or corpus campaign.

Concurrent pairs with reversed launch order, native CSV and JSON,
old / new release seconds. Compilation overlapped the first pair and
CTest overlapped the second. Repeated CSV hashes matched per mode.

| Ring | Wall seconds | CPU seconds | Accepted | Rejected |
|---|---:|---:|---:|---:|
| DD 1 | 185.651 / 197.280 | 56.000 / 56.813 | 4188 / 4157 | 1559 / 1552 |
| DD 2 | 201.544 / 185.004 | 56.484 / 56.703 | same | same |
| FD 1 | 72.146 / 77.261 | 21.875 / 22.422 | 2071 / 2076 | 658 / 641 |
| FD 2 | 58.837 / 64.691 | 22.641 / 22.125 | same | same |

Sequential FD, new first after CTest, gave old / new wall times of
37.848 / 31.781 s and CPU times of 20.813 / 20.344 s. The concurrent
FD penalty did not persist in that pair. No reliable speedup or
non-regression guarantee follows from these samples.

A local pulse.cpp timing probe compiled against each release library
used the combined-contact fixture above with its model card inlined.
Alternate default and contact controls on one compiled plan, 12 solves
per batch, one warmup and nine timed batches per mode, running binaries
in old/new/new/old order. With concurrent workloads the old / new
median batch means were 10.480 / 14.626 ms default and 11.715 / 12.052 ms
contact. After the ring tests they were 9.633 / 8.778 ms default and
10.191 / 10.466 ms contact. Allow for the observed extra cost of
refinement. Both controls remain opt-in. Local evidence lives under
Spice-V2-kink-0e484ef on the artifact drive. Release CLI SHA-256
EF11400BDA9E995D7F50731AC5CED7F7D4A769C6C20CDF54FF678742BB1B1F31.

## ARCH-QUAL-056 — sine startup and unshifted ring diagnostics

Base 9e44883, RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074.
Select top-level *.cir in tests/xyce/Netlists under ACtests, BJT_ANALYTIC,
CAPACITOR, DIODE, DIODE_ANALYTIC, INDUCTOR, IPULSE, NJFET_DC, PJFET_DC,
RESISTOR, SOURCES, VPULSE, VCVS, VSIN and ISIN. Exclude exact stems
ErrorMessageTest, diffpair_spiceManOld, lowpass_old, RC_simple, reg0,
njfet-2109, pjfet-2108 and vcvs. This is a separate 41-input sample.
Run byte-identical decks with Run-OriginalCorpus.ps1, release CLI and
ngspice 47+ (-n -b -r with SPICE_ASCIIRAWFILE=1). Compare-OriginalCorpus.ps1
uses 1e-4 relative plus 1 uV or 1 nA. For ramp_test1 and both VSIN bug
cases a local streaming cross-check read the time, voltage and branch
current columns in order, interpolating at every RAW point with those
same bounds. Unchanged results were checked by CSV SHA-256.

VSIN/vsin.cir formerly failed validation. Permitting signed delay alone
left 114/118 mismatches. Applying the implicit ceiling and startup ramp
to coarse resistive sine drives gave 0/118 mismatches including t=0.
Qualification.ps1 checks voltage and current sources against the damped
cosine identity, explicit TMAX and invalid inputs. A targeted mutation
clamping negative delay to zero failed the waveform assertion.
The AC axis fix exposes 28/4242 mismatches in ACtests/rca3040.cir
previously obscured by integer conversion. Six sidewall diode cases
disagree. IPULSE and ISIN need a dialect check on the 1A suffix.

Measure-SoiRing.ps1 on retained 6 ns ring51 traces from 9e44883 with
retry growth, BTF/AMD and SOI stamp reuse. Unshifted v(out) RMS in V
before / from 3 ns, sampled at each oracle time:

| Ring | Stock | TMAX 3 ps | First error above 10 mV, refined |
| --- | --- | --- | --- |
| DD | 0.47131 / 0.35577 | 0.43172 / 0.01230 | 0.7915 ns |
| FD | 0.45111 / 0.29222 | 0.05976 / 0.01338 | 0.9325 ns |

Through 1.4 ns the refined comparison at stage 25 peaked below 7.4 mV
for both rings. Stage 50 reached 2.116 V DD and 0.765 V FD of error.
Investigate propagation between these taps during supply startup.
No phase alignment, new ring solve or floating-body closure is claimed.

V2 completed 33 before and 34 after, with 7 then 8 agreeing. The eight
agreeing decks cover 4,228,100 signal checks. Fourteen disagreed, twelve
completed without a usable oracle and seven did not complete (five
rejections and two step limits). Two VSIN million-point cases timed out
at 240 s under contention, then completed serially with 480 s limits.
Their V2 elapsed times were 140.51 and 109.60 s versus 13.07 and 14.47 s
for ngspice. Across the five common passes, median process times were
1707 ms V2, 414 ms ngspice and 2047 ms RSpice. These are single runs
under varying contention. The debug RSpice case runner includes live
reference work and uses its own selected signals and 10 s limit. Its ten
passes include three AC and two resistor cases V2 did not match.
These timings cannot establish a speedup or isolate solver cost.

Local evidence under Spice-V2-startup-9e44883 on the artifact drive
includes summary.csv, Grid3.cs, startup.csv and tests.log. Incremental
MSVC release CLI SHA-256
61A2564125F0CD20A9F30AFF94A5ABC355D209226ADC2AF605E7EB5159FCD741.
Independent Ninja Release rebuild (ctest -j2 --timeout 600) passed 19/19
and reproduced VSIN/vsin.cir agreement. StrictDoc 0.30.4 parsed six
documents. LLVM 23 focused sine coverage (line / branch) was 34.47% /
24.36% in analyses.cpp and 54.63% / 5.15% in circuit.cpp. No PowerShell
coverage measurement or full mutation campaign.

## ARCH-QUAL-057 — 41-deck replay, diode perimeter and BJT Early effect

Base 4261bf9, same unmodified selection and tolerances as ARCH-QUAL-056.
Verified deck hashes against the RSpice checkout. Its
crates/rspice-core-devices/src/device/semiconductor/diode.rs separates
perimeter saturation, NS and the saturation sum used for breakdown
matching. Its bjt/intrinsic/charge.rs protects the reciprocal Early term
near zero. V2 retains its own denominator guard with a C1 quadratic
transition from 0.08 to 0.12, restoring the exact slope above 0.12.
The signed derivative propagates through the existing dual numbers.
DC sidewall conduction alone does not qualify CJSW, MJSW, PHP or FCS
charge, temperature dependence, RSW or Xyce internal N(D1:Cd) printing.

Replay with the same release build procedure, CLI timeout 480 s,
oracle 30 s and two workers per pass. As before, use the streaming
comparison on the three largest grids. Ngspice produced 24 complete
references, 15 errors and two timeouts. Compare all mapped voltages and
source currents, both components for AC. Diagnostic copies insert
.options reltol=1e-9 abstol=1e-15 vntol=1e-12 itl1=500 itl2=500
before .end for ngspice alone. V2 always uses the original input.

| Original case | Previous stock misses | Stock misses now | Tighter reference misses |
| --- | ---: | ---: | ---: |
| diffpair_spiceMan | 131 | 82/1782 | 0/1782 |
| diffpair_spiceManLIN | 200 | 0/2200 | 0/2200 |
| rca3040 | 28 | 0/4242 | 0/4242 |
| diode_with_sidewall, _fcs, _mjsw, _php (each) | 26 | 8/244 | 0/244 |
| diode_with_sidewall_ns | 32 | 8/244 | 0/244 |
| diode_with_sidewall_nbv | 46 | 20/212 | 0/212 |

Of 41 inputs, 34 still execute, 11 agree (previously 8), 11 disagree,
12 have no usable oracle and seven are blocked. The third new pass,
BJT_ANALYTIC/ramp_test1, went from 255533/1600016 misses to zero.
Cross-checking old V2 against fresh RAW and updated V2 against prior
RAW reproduced those counts. The 11 passing decks cover 5,834,558
scalar checks. The tighter reference diagnostic covers all 9,656
targeted checks with zero misses, without changing acceptance bounds.

At 1 V, VMON current on the basic case is 0.163918245 A in V2,
0.163815162 A stock and 0.163918490 A refined. The earlier RSpice
harness also reported a stock mismatch there (0.163918490 A).
At -25 V in the NBV case V2 gives -9.925444439 A, stock -9.890557466 A
and refined -9.925444465 A. A separate physical check with V2 thermal voltage
8.617333262e-5 V/K times 300.15 K gives the 1 V residual
1.5e-15 * expm1((1 - I * 1 ohm) / VT) + 1e-12 * (1 - I * 1 ohm) - I.
Using full precision currents this is below 1 pA in V2 vs about
758 uA for stock. This diagnostic uses V2 constants, not a claim of
identical constants in both engines. Preserve the stock failures. RSpice's
selected AC outputs passed its earlier harness. That result does
not establish agreement on every complex component in this replay.

### Transient export performance

On Windows x64 with E: storage, /O2 /Ob2, the prior CLI took 13.75 s
without CSV vs 175.21 s with CSV on VSIN/bug510.cir (3.41 vs 10.25 CPU s).
The CLI now uses general-format to_chars, avoids a full string copy and
writes preformatted native line endings in binary mode on normal transients.
No timestep or output decimation changes. Timed the release CLI with
run <deck> --json <file> --csv <file> and ngspice -n -b -r <ascii-raw>
-o <log> <deck> sequentially using process start/exit and CPU time.

| bug510 in run order | Wall s | CPU s |
| --- | ---: | ---: |
| Updated | 8.26 | 3.72 |
| ngspice | 14.00 | 9.14 |
| Previous | 94.58 | 9.78 |
| Updated | 15.58 | 4.52 |

All three V2 CSVs were byte-identical (61,188,358 bytes, SHA-256
B8729FD2A5C0FA4B3BED578EFEE112D6E63A1CFEE256127D4220CA35EB160D94).
Wall times vary substantially. Different export formats and the earlier
RSpice runner timeout preclude a solver speed ranking. Subdivided output
retains its separate high precision formatter. V2 still buffers CSV in RAM.

Release CLI SHA-256
6F5BEF2AE66C8ED84000EEDABED50A10CE2E406B47DFF497942A4DE51AF308C0,
ngspice 47+ SHA-256
12BC57018AA5142D28065704D09BC6B06DA2A3886F7864CA042ED4824CCF910F.
Local evidence under Spice-V2-sidewall-4261bf9 includes ref/runs.csv,
final/comparison.csv, bench.txt and the nine *.fine.raw diagnostics.
StrictDoc 0.30.4 parsed all six requirements files. A targeted mutant
removing multiplicity from perimeter saturation failed the edge DC test.

Ninja Release build, ctest -j2 --timeout 800 passed 19/19, including
3,000 parser fuzz inputs (0x5EED2026) and interpolation properties
(20261229). LLVM 23 clang-cl /Od focused run of the ARCH-QUAL-057
CLI checks and VSIN/vsin.cir measured line / branch percentages below.
These are whole source files for a narrow exercise, excluding PowerShell
and external libraries. No full mutation sweep was run.

| File | Lines % | Branches % |
| --- | ---: | ---: |
| linear_devices.cpp | 19.94 | 15.10 |
| semiconductor_devices.cpp | 17.89 | 13.75 |
| circuit.cpp | 56.42 | 12.13 |
| physical_audit.cpp | 27.40 | 25.33 |
| spice_parser.cpp | 12.82 | 7.00 |
| main.cpp | 15.92 | 13.80 |

## ARCH-QUAL-058 — execution across the same 41 original inputs

Base 04c969a. Reused the ARCH-QUAL-056 selection at RSpice
29c28a022625fd7cc2c56ead1cce2d3066663074 and verified SHA-256 against
the source checkout. The release CLI ran the original files with
`run <deck> --dialect ngspice --max-transient-steps 11000000 --json <out> --csv <out>`.
The run script retried four multi-analysis cases in JSON mode without
these flags. No input or timestep edits. The normal non-checkpoint
transient budget stays at one million accepted plus rejected steps.
Only the two long transients needed the higher allowance. Explicit
ngspice mode is required for recovery from the missing resistor.
The other four newly executable decks also completed with default flags
and identical CSV hashes. Do not infer unconditional default support.

Run the ngspice 47+ ASCII oracle as in ARCH-QUAL-056 with a 1200 s
timeout instead of 30 s. Compare-OriginalCorpus.ps1 -Run <native>
-Reference <oracle> -Corpus <selection> streams large simple transient
plots via TransientGrid.cs. The grid comparison retains the 1e-4
relative plus 1 uV or 1 nA tests. Verify declared point counts,
strictly increasing times, both endpoints and every oracle column.
Native execution rose from 34 to 41, agreement from 11 to 14 with
65,834,615 passing scalar checks across the 14 matches. Twelve disagree
and 15 lack usable references. Agreement covers saved signals, not
every dialect-specific print expression.

| Deck | Evidence and boundaries |
| --- | --- |
| breakdown_model, forward_model | Each matched 30,000,024 checks at 10,000,008 ngspice points against 10,000,003 native samples. Neither requests UIC. Operating-point startup puts the capacitor near 0 V and 0.2 V respectively. This does not demonstrate the intended IC-driven trajectories. |
| DefaultValueWarning | 9/9 in ngspice mode. Warn and omit the invalid bare resistor and use one square for default sheet geometry. Default mode rejects omission. Explicit Xyce mode uses 1 kOhm for a bare omitted value. No claim for all Xyce model defaults. |
| resistor_lv3 | Five of 18 values differ. V2 imposes zero voltage with a branch unknown, giving 5 mA at 5 V through 1 kOhm. Stock clamps to 1 pOhm and reports 4.8828125 mA. |
| sources | All 1,002 sample rows checked against 1, 2, 3 and 4 mV cancellation, maximum absolute error 2.20e-16 V. Only constant arguments and the tested arities are supported. Independent source breakpoints are shared on this deck. Standalone behavioral calls do not schedule extra corners. |
| pjfet_temp | 64 DC points. Three TNOM knots with explicit TEMP, clamped quadratic interpolation, existing reduced level-2 channel model. No independent numerical oracle for this deck. |
| rc_osc | TIMEINT METHOD=7 selects trapezoidal integration. Zero first step uses the existing TSTOP/100 fallback. Peak absolute error against the analytical RC sine response was 194.5 uV over 101 samples. No claim of Xyce variable-order controller equivalence. |

The last three have no stock reference. See the Xyce 7.6 Reference
Guide, model interpolation and Table 2-4, at
https://xyce.sandia.gov/files/xyce/Xyce_Reference_Guide_7.6.pdf .
RSpice guidance included rspice-core-netlist/src/netlist/ast.rs,
rspice-core/src/circuit/storage/passive.rs and
rspice-core-devices/src/device/behavioral.rs. Its debug ngspice case
runner passed 9 of 41 by its own selected-signal criteria, including
resistor_lv3. It rejected QUADRATIC and reported the two-million-point
limit on both long decks. The runner uses live references, 1e-4 relative,
1e-9 absolute, a 10000 ms case limit and 30 s process timeout.

### Wall times under shared load

Rotated the three tools for three rounds each on diffpair_spiceManLIN,
rca3040, resistor, resistor_neg, vpulse and vsin. Median process elapsed
over 18 invocations each was 342.92 ms V2, 350.56 ms ngspice and
1207.51 ms for the RSpice debug harness including reference work.
All 18 V2 outputs agreed. This does not rank standalone RSpice.
Separate two-worker batch times for breakdown and forward respectively
were 158.70 and 163.48 s V2 vs 125.25 and 144.34 s ngspice. These are
single runs with different output formats and concurrent jobs.

CTest Release passed 19/19 including the seeded fuzz and property checks
from ARCH-QUAL-057. StrictDoc 0.30.4 parsed six documents. A targeted
mutation freezing expression waveform time at zero was caught. Focused
LLVM 23 line / branch coverage was 16.48 / 15.38 percent for main.cpp,
23.46 / 24.24 for expr_vm.cpp and 15.37 / 8.27 for spice_parser.cpp.
PowerShell and the Add-Type C# comparator were not coverage-instrumented.
No exhaustive mutation run. See local Spice-V2-blockers-04c969a on E:
for Run.ps1, Oracle.ps1, final/comparison.csv, rsp.csv, micro.csv,
tests.log and report.log. CLI SHA-256
41733918905DA61149F403A296F327E5C5C4D3CA0425A7B85374B07402B249B0.
Oracle hash unchanged from ARCH-QUAL-057. RSpice harness SHA-256
4F54523100FB57FFF20B4944A755812D4B5129D2E6E0EB1BDC43B0A50AC739F8.

## ARCH-QUAL-059 — streamed transient Arrow and WaveDiff, 2026-12-29

The optional V2 `run --arrow NEW.arrow` path replaces transient history
retention with synchronous delivery of the initial solution and accepted
states. The CLI buffers up to 32,768 rows or 1,048,576 doubles (at least
one row), then waits for the writer. Memory for the IPC footer grows with
batch count. The file is staged next to the destination and published on
successful close. No overwrite or live tailing. Use a single .tran with
no other waveform export, .measure, .step, .alter, control checks, DATA
sweep, checkpoint or resume. Leave CSV subdivision off.

Two formats matter. The solver writes an uncompressed Arrow IPC **file**
with schema metadata `spice.transient=1`, non-null float64 `time_s` followed
by named signals in plan order, each with `unit` metadata (s, V, A).
It uses Apache Arrow record batches directly. A WaveformIO v1 analog
recording requires a known count, one signal, two traces and mismatch
flags. A running solver has no reference or final count. Consequently
the raw file is for Arrow readers, not the WaveForge v1 comparison viewer.
The separate spice-wave bridge uses WaveformIO Writer and Reader for
paired comparison files. WaveDiff's SPICE input here still requires CSV,
so verification reads the actual Arrow recording into round-trip decimal
CSV offline. That conversion and pairing are outside solver timings.

### Reproduction on Windows x64

Build the solver normally with MSVC Release. Configure the optional
adapter separately with WaveForge's UCRT64 GCC 16.2 toolchain and Ninja.
Use WaveForge reader-cpp headers, matching built wave-arrow and
wellen-native archives and an Arrow 26.0.0 prefix with Parquet.
Keep UCRT64 and Arrow bin directories first on the adapter runtime PATH.
Use an absolute trusted provider path. The C interface isolates both
runtimes. No compiler flags below imply measured SIMD utilization.

PowerShell 7.4+, from the Spice root. Supply existing absolute paths for
the fresh E: run directory, native dependencies, CLI, WaveDiff, ngspice
and original DIODE_ANALYTIC directory. Use a new run directory per replay.

```powershell
foreach ($p in $run,$readerCpp,$waveBuild,$arrowRoot,$decks,'v2/cpp/waveformio','v2/tests','v2/scripts') {
    if (!(Test-Path -LiteralPath $p -PathType Container)) { throw $p }
}
$env:TEMP = $env:TMP = $run
$env:SPICE_ASCIIRAWFILE = '1'
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
cmake -S v2/cpp/waveformio -B "$run/adapter" -G Ninja -DCMAKE_BUILD_TYPE=Release `
    "-DCMAKE_CXX_FLAGS_RELEASE=-O3 -mavx2 -DNDEBUG" "-DWAVEFORGE_SOURCE=$readerCpp" `
    "-DWAVEFORGE_BUILD=$waveBuild" "-DWF_ARROW_ROOT=$arrowRoot"
cmake --build "$run/adapter" -j2
if (!(Test-Path -LiteralPath "$run/adapter" -PathType Container)) { throw 'adapter' }
$env:SPICE_WAVEFORMIO = "$run/adapter/spice-waveformio.dll"
$bridge = "$run/adapter/spice-wave.exe"
& ./v2/tests/ArrowStreaming.ps1 -Engine $exe -Provider $env:SPICE_WAVEFORMIO -Bridge $bridge -Output $run
foreach ($tag in 'breakdown_model','forward_model') {
    $deck = "$decks/$tag.cir"
    $d = "$run/$tag"
    $signal = if ($tag -eq 'breakdown_model') { 'v(1)' } else { 'v(2)' }
    Measure-Command { & $ng -n -b -r "$d.raw" -o "$d.log" $deck }
    foreach ($mode in 'arrow','csv') {
        Measure-Command {
            & $exe run $deck --dialect ngspice --max-transient-steps 11000000 `
                --json "$d-$mode.json" "--$mode" "$d.$mode"
        }
    }
    & ./v2/scripts/Verify-ArrowTransient.ps1 -Bridge $bridge -WaveDiff $waveDiff `
        -Arrow "$d.arrow" -Csv "$d.csv" -Raw "$d.raw" -Signal $signal -Output $run
}
```

### Observations

Unmodified decks on the 58f50f9 worktree with the streaming change.
Each V2 run emitted 10,000,003 states (306 Arrow batches, zero rejected
steps). WaveDiff used the full ngspice-47+ ASCII RAW grid from 0 to 10 s
with 10,000,008 points. Both CSV and Arrow readback had **zero misses**
across 30,000,024 values per deck per format. No alignment, relative
1e-4, absolute 1e-6 V and 1e-9 A, two WaveDiff threads. Breakdown
v(2), v(1), i(Vdummy) had maximum absolute voltage error 4.187e-8 V
and zero current error. Forward v(1), v(2), i(V1) stayed below 2.78e-16 V
and 1.23e-28 A. Both selected WaveformIO comparisons read back 10,000,008
points with zero misses. The decks omit UIC and remain near their DC
solutions. This checks throughput, not diode charge dynamics. The driven
RC regression also matched ngspice on 120,024 values (40,008 times).

| Deck | Output | Wall s | CPU s | File MB | Peak working set MB |
|---|---|---:|---:|---:|---:|
| Breakdown | Arrow | 76.02 | 47.80 | 320.10 | 13.75 |
| | CSV | 110.78 | 58.95 | 439.99 | 1188.60 |
| | ngspice ASCII RAW | 170.75 | 98.86 | 1048.89 | unavailable |
| Forward | Arrow | 84.51 | 49.34 | 320.10 | 13.63 |
| | CSV | 102.14 | 61.00 | 279.99 | 1188.56 |
| | ngspice ASCII RAW | 220.04 | 115.47 | 1038.89 | unavailable |

Single process start-to-exit observations under variable concurrent load,
decimal MB, peak working set sampled every 250 ms. No confidence interval
or general solver ranking. Native order was Arrow/CSV then CSV/Arrow.
The breakdown Arrow timing was repeated after a log sharing collision.
Both Arrow files had identical SHA-256. ngspice ran with SPARSE 1.3 and
warned about missing spinit under -n. No binary RAW throughput claim.
CSV can be smaller for nearly constant short decimal values.

Local evidence under E:/Artifacts/Spice-V2-arrow-58f50f9 includes
times.txt, native-times.txt, *.diff.json, *.wfap, *-pair.arrow, report.log
and tests.log. WaveForge sources were being updated during testing.
The benchmark used an existing WaveformIO archive and WaveDiff built
from reader-cpp tools.cpp and spice-diff.cpp. Hashes below identify
the exact timed binaries before the final CLI capability listing and
UTF-8 path constructor cleanup. The final build reran the short RC test.

| SHA-256 input | Digest |
|---|---|
| breakdown_model.cir | 78037F3A1CAEA359826ABC8A3ADBA761AB3EEB2F610435EB6B7F32C8BB88BB5F |
| forward_model.cir | A2FF0570F75D14CCB3DE4619364CB86664AE2E0C2BF664B9A73C4DA046163E6F |
| V2 CLI | 939DAB1114C32DCC836FCA49C77BD9822CC25EF9B20B73EFDAB6ACB3110BD276 |
| provider | 38DD3BB58834EE8D3DB93C2172FCC0AAEA4D06C7A887B81BA3ED0EDF5ADE781D |
| ngspice | 12BC57018AA5142D28065704D09BC6B06DA2A3886F7864CA042ED4824CCF910F |
| WaveDiff | 0CE10D8C30F2015FAD5FB386D87CE2D7F74EBEDD55805E0D49982E4C05846815 |
| libwave-arrow.a | B26278B737C387FFC2F4DFDB1056B7DADC3379BE42B079D0C420C1CA42C37583 |

Checks used `cmake --build <release> -j3` and
`ctest --test-dir <release> -j2 --timeout 800 --output-on-failure`.
The release suite includes 3,000 mutated decks (seed 0x5EED2026)
and interpolation properties (20261229). StrictDoc 0.30.4 SDReader
parsed all six requirement documents. The 40,001-row RC test checked
two batches against direct CSV (max absolute difference 5.56e-16),
malformed input, incompatible paths and modes, missing provider, existing
recording preservation and abort after a full batch. A targeted mutation
writing lane zero into every column was detected. No full mutation campaign.

LLVM 23 focused RC coverage (line / branch) on the benchmark sources
was 92.00 / 63.46 percent for arrow_sink.hpp, 29.88 / 19.11 for
analyses.cpp and 18.55 / 19.35 for main.cpp. This used clang-cl
-fprofile-instr-generate -fcoverage-mapping on the two translation
units linked with Release dependencies, llvm-profdata merge and
llvm-cov report. PowerShell, third-party libraries, Linux, non-ASCII
paths, actual disk exhaustion and the desktop viewer were not qualified.

All 19 Release CTest cases passed in 161.28 s. The final RC export
and paired readback ran with both Release and GCC 16.2 -O0 --coverage
adapter builds. gcov -bn reported line / branch taken at least once
of 88.89 / 48.05 percent for provider.cpp and 99.06 / 52.68 for
bridge.cpp. These are separate from the LLVM solver measurements.

## ARCH-QUAL-060 — native WaveDiff IPC verification, 2026-12-29

This supersedes the CSV readback step in ARCH-QUAL-059. Use
[WaveForge 8e174b2](https://github.com/jeffadickson/WaveForge/commit/8e174b252792bad426f621e977641c8afd2005d7)
or a compatible native build with WF_ARROW enabled. From the WaveForge
root, with existing absolute E: scratch and Arrow prefix paths, use

```powershell
foreach ($p in 'reader-cpp',$run,$arrowRoot) {
    if (!(Test-Path -LiteralPath $p -PathType Container)) { throw $p }
}
cmake -S reader-cpp -B "$run/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DWF_AVX2=ON -DWF_ARROW=ON "-DWF_ARROW_ROOT=$arrowRoot"
if ($LASTEXITCODE -or !(Test-Path -LiteralPath "$run/build" -PathType Container)) { throw 'configure' }
cmake --build "$run/build" --target wavediff wavecat spice-arrow-fixture -j2
if ($LASTEXITCODE) { throw 'build' }
ctest --test-dir "$run/build" -R '^wavediff' --output-on-failure
```

Keep the UCRT64 and Arrow runtime directories on PATH. From Spice,
use the original solver and ngspice commands above, omitting the CSV
solve and -Csv parameter unless benchmarking. Use .arrow filenames.
For a standalone check with no paired plot or bridge dependency, run

```powershell
& $waveDiff --spice "$d.arrow" "$d.raw" --reference-grid --rel 1e-4 --volts 1e-6 --amps 1e-9 --threads 2 --json
```

Verify-ArrowTransient.ps1 checks the discovered channels, compares the
entire recording, then uses --plot-binary on that same recording.
Only the paired WFAP1-to-WaveformIO plot uses spice-wave. There is no
automatic CSV fallback. The driven RC regression verified 120,024
values and 40,008 paired points with no CSV argument.

### Fresh runs

Spice 9977cfa and unchanged decks and ngspice-47+ binary from
ARCH-QUAL-059. Solver CLI SHA-256
F3ACDF41D09A919D5D3513A706EF326DD9301648E3479140A5D0C320F28B3432,
provider E34AA9937F86F2A0B9BCE4A94BACC663E24650A8353CDE4B42D2FB61DEDB4C77,
WaveDiff 3EBB2E2EE35D929F773C0E79AAA11AD096D06CA5238AF1E05E82274D7868FE9F.
Windows x64, GCC 16.2 WaveDiff, Apache Arrow 26.0.0. Release flags
include -O3, loop and SLP vectorization and -mavx2. SIMD utilization
was not measured.

| Deck | Output | Run wall s | Run CPU s | Peak MB | WaveDiff wall s |
|---|---|---:|---:|---:|---:|
| Breakdown | Arrow | 84.18 | 49.64 | 13.61 | 15.66 |
| | CSV | 94.13 | 61.30 | 1188.54 | 18.81 |
| | ngspice ASCII RAW | 192.43 | 106.81 | 11.24 | reference |
| Forward | Arrow | 54.37 | 48.23 | 13.61 | 7.05 |
| | CSV | 58.45 | 53.39 | 1188.63 | 7.82 |
| | ngspice ASCII RAW | 161.65 | 117.58 | 10.60 | reference |

Each timing is one observation with variable concurrent compilation
and verification load. Peak process working sets sampled at 250 ms in
decimal MB. Simulation includes startup and writing its own output.
WaveDiff timing includes startup, full JSON comparison and loading
the report, excluding discovery and paired plot export. CSV was a
separate solver run, never a conversion. No confidence interval or
general speed ranking. ngspice warned about missing spinit with -n.

Each solver file had 10,000,003 samples. Each comparison checked
10,000,008 reference times and all three signals, no alignment,
1e-4 relative plus 1e-6 V or 1e-9 A absolute. Both formats had zero
misses on both decks. Direct Arrow peak errors on breakdown were
4.187e-8 V (rounded up) and zero A. Forward was below 2.78e-16 V
and 1.23e-28 A. Both selected plots read back 10,000,008 paired
points with zero misses. These are near-DC throughput cases, not a
test of rapidly varying diode charge.

Local evidence on E:/Artifacts/Spice-WaveDiff-native-9977cfa includes
benchmark.ps1, *.time, *.verify.txt, verify-*/arrow.json, paired IPC
files and the independent CSV reports. StrictDoc 0.30.4 parsed all
six Spice documents. PowerShell coverage was not instrumented. Native
reader coverage, mutation and fixture scope are in WaveForge
docs/verification/wavetools.md. No changes to solver numerics.

The timed WaveDiff was built in an isolated checkout before the
concurrent WaveForge changes landed. The same reader sources re-linked
on 52d61a1 (SHA-256 of final executable
697499CFE0DA5B62CD946FB1C97735666F4166E1F3AD541AF7C785F3F2DC6E64)
produced byte-identical Arrow reports on both decks (*-final.json).

## Default transient recording and original-deck replay (ARCH-QUAL-061)

Set SPICE_WAVEFORMIO to the compatible WaveformIO adapter library.
With it configured, `spice_v2_cli run input.cir --json results.json`
streams a standalone transient into results.arrow. Without a JSON
path the default is input.arrow in the working directory. Supply a
fresh destination for each recording. Use --no-waveform for summary
only, --csv file.csv for the legacy path or --arrow file.arrow for
an explicit recording. An unset adapter preserves ordinary JSON runs.
Explicit streaming requires the adapter. Recording errors fail the run.

The format is chosen after parsing. --waveform stem selects .arrow
for a streamable transient and .csv for other single-grid exports.
Steps, alterations, data tables, measurements, checks, checkpoints,
resumes and subdivision require other handling. Multi-analysis runs
that cannot emit one CSV retry with JSON and include both process times.
The original-corpus runner accepts -LegacyCsv for a CSV control.
Production callers should use explicit outputs when multiple consumers
need history. Forced process termination may leave staged files.

### Windows x64 replay, 2026-12-29

Use PowerShell 7 from v2/scripts with verified absolute paths to the
original tests/ngspice corpus, installed binaries and a fresh output
root. Configure SPICE_V2_SOI_OSDI_DIR and the provider above. Keep
ngspice and RSpice working files in isolated copies with the same
relative paths and input hashes. The runner sets SPICE_ASCIIRAWFILE=1.

```powershell
foreach($d in $corpus,$ngCopy,$peerCopy,$out){
    if(!(Test-Path -LiteralPath $d -PathType Container)){throw $d}
}
./Run-OriginalCorpus.ps1 -Corpus $corpus -Engine $cli -Output "$out/primary" -TimeoutSeconds 300 -SolverOptions @('--dialect','ngspice','--amd-order')
./Run-OriginalCorpus.ps1 -Corpus $ngCopy -Engine $cli -Ngspice $ng -ReferenceOnly -Output "$out/ref" -TimeoutSeconds 120
./Compare-OriginalCorpus.ps1 -Run "$out/primary" -Reference "$out/ref" -Corpus $corpus -WaveDiff $wd
./Run-OriginalCorpus.ps1 -Corpus $peerCopy -Engine $peer -RspiceOnly -Output "$out/rsp" -TimeoutSeconds 120
./Measure-OriginalCorpus.ps1 -Run "$out/primary" -Reference "$out/ref" -Rspice "$out/rsp"
./Measure-ShortTransients.ps1 -Corpus $corpus -Engine $cli -Ngspice $ng -Rspice $peer -Output "$out/short"
```

Input pin 29c28a022625fd7cc2c56ead1cce2d3066663074, 113 paths
(112 distinct hashes, duplicated fourbitadder). MSVC release based
on d097e39, AMD ordering, no device bypass. An exploratory run with
SOI bypass applied indiscriminately was discarded. Local evidence
under E:/Artifacts/Spice-V2-default-d097e39 includes primary/runs.csv,
ref/runs.csv, primary/comparison.csv and control/capture.csv.

| Executable or adapter | SHA-256 |
| --- | --- |
| Spice V2 | 8DBF3877B516D34D83C27D7EB0AEAC2E224388B226B57306CC60050D67715279 |
| WaveformIO | E34AA9937F86F2A0B9BCE4A94BACC663E24650A8353CDE4B42D2FB61DEDB4C77 |
| ngspice-47+ | 12BC57018AA5142D28065704D09BC6B06DA2A3886F7864CA042ED4824CCF910F |
| WaveDiff 9fb9dfa | 69627CCA34F5BD6EC7498BF302A83E4EAF0E45EF18C8E65682034EDAFDB99440 |

Spice exited successfully on 76, rejected 34 and timed out on the
three ring51 paths. ngspice exited successfully on 108, failed three
digital cases and timed out twice. Of the 76, 17 agreed (three
transient, nine DC, five pole-zero), 11 mismatched, ten lacked a
complete WaveDiff map or exact span, 28 had no usable reference and
ten had no single CSV. One mismatch also lacked v(z1#gate).
Control-point instrumentation separately returned 23 matches, one
mismatch and one unmapped case. These are supplemental only.

All 18 completed standalone transient recordings used direct IPC.
WaveDiff checked --reference-grid --reference-signals --threads 2
--rel 1e-4 --volts 1e-6 --amps 1e-9 without alignment or conversion.
Eight paths yielded 207241 checks and 72953 misses. FD RampVg2,
general/rc and resistance/res_simple matched. DD RampVg2, both
fourbitadder paths, mosamp and mosmem differed. Each adder exposed
180 extra candidate columns. Six transmission paths and PD RampVg2
lack required observables. The separate --endpoint-ulp diagnostic
exposed differences on schmitt and both MOS6 inverters after allowing
adjacent stop timestamps. None changed the strict totals. The CSV
SHA-256 before and after adding the disabled endpoint option was
70F5C019A4FD38634CF9B7653276A6D39A8A3B457AB02A8DE880AB88C3C82521.

Release CTest passed 19/19 including 3000 fuzz inputs (0x5EED2026)
and properties (20261229, 20261130). ArrowStreaming.ps1 exercised
40001 changing RC samples, automatic versus explicit IPC, collisions,
conflicts, opt-out and nontransient selection. Disabling the automatic
selection was caught by the missing output assertion. CorpusPairing.ps1
checked reordered rows, timeout exclusion and mismatched hashes.
Targeted LLVM 23 line/branch coverage was 20.38%/22.44% in cli/main.cpp
and 92.00%/63.46% in cli/arrow_sink.hpp. No PowerShell coverage or
exhaustive mutation campaign. StrictDoc 0.30.4 parsed all six documents.

### Timing scope

Standalone RSpice 0.1.0 was built from the corpus source snapshot
with cargo +1.99.1 build --release --locked -j4 -p rspice-cli
(SHA-256 C9C6AFF58144E68C09283AAF9770610F03BCC8B37670A4A1B1414C7340B34A6B).
All 104 zero exits had passing summaries with at least one run. Eight
exits were 65 and one was 3. No numeric RSpice equivalence is inferred.

[Original results and serial replay times](arrow-replay-113.csv)
show process outcomes on 113 paths. Blank times are outside the
three-way successful subset. The initial two-worker batches overlapped
different system loads including compilation. Their summed process
times on 69 common paths were 138.07, 123.96 and 18.41 seconds for
Spice, ngspice and RSpice respectively. Discard them for speed ranking.

After compilation repeat the three Run-OriginalCorpus commands with
fresh destinations, -Workers 1 -CommonFrom "$out/primary/benchmark.csv"
and 120 seconds per process. Rerun comparison and measurement against
these fresh directories. All 69 classifications reproduced exactly.

| Process | Serial median ms | Sum seconds | Sum on 17 Spice matches, seconds |
| --- | ---: | ---: | ---: |
| Spice | 134.04 | 15.106 | 2.607 |
| ngspice | 106.06 | 8.047 | 2.181 |
| RSpice | 216.34 | 16.877 | 3.999 |

Whole-process Windows times include startup, reporting and different
retention (Spice JSON plus eligible Arrow or CSV, ngspice ASCII RAW
where emitted, RSpice RAW plus summary). These are single observations
per path on a selected subset. Unequal outputs, failed comparisons
and variable load preclude a general solver or codec speed claim.

Measure-ShortTransients.ps1 warms each executable once then runs six
serial trials rotating launch order. Medians in ms (min to max) follow.
Each deck produced identical Arrow hashes across all seven trials
and its initial run. The MOS amplifier still disagrees numerically.

| Path | Spice | ngspice | RSpice |
| --- | ---: | ---: | ---: |
| general/rc | 185.91 (173-257) | 109.51 (97-132) | 191.53 (172-203) |
| resistance/res_simple | 173.05 (156-182) | 90.20 (85-97) | 174.09 (168-187) |
| general/mosamp | 320.88 (310-351) | 348.98 (332-368) | 227.03 (211-259) |

### Isolated timeout retries

Retried the five initial timeouts serially with unchanged per-process
limits. Both ngspice MESA runs timed out again. DD and PD ring51
still timed out, but FD ring51 completed in 286.320 seconds with
20869 accepted and 7144 rejected steps. Its 20870-row Arrow recording
failed strict stop matching. The separate endpoint diagnostic showed
157813 misses in 228180 values. See nretry/comparison.csv, ring.ulp.json
and ngretry/runs.csv. The original timing subset remains frozen at 69.

Including retries, Spice completed 77/113 paths, 17 agreed, 11 differed
and 49 had insufficient strict evidence. Of 19 completed Arrow paths,
three agreed, five differed and eleven were unavailable. The aggregate
does not count diagnostic adjustments or supplemental captures.

## WaveformIO transient library (ARCH-QUAL-062)

Use the shared wave-transient library built with WF_ARROW in WaveForge 0182136
(see reader-cpp/arrow.cmake and docs/verification/arrow-native.md).
Set SPICE_WAVEFORMIO to its trusted absolute path, with its matching
Arrow runtime on the library search path. Leave SPICE_WAVEFORMIO_CODEC
unset or set it to plain for uncompressed IPC. Set it to zstd for
lossless compression. Explicit CSV keeps its previous behavior.
The solver prefers wf_transient_v1, or wf_transient_zstd_v1 when
requested. The former spice_arrow_v1 table is accepted only for plain
recordings. Keep that synchronous provider for reproduction and for
workloads where avoiding a copy is more important than compression.

The same accepted-state callback and column-major batching feed both
providers. The original WaveformIO 0182136 copies each batch, holds
one pending batch and writes on one background thread with backpressure.
Finish drains and publishes. Stopping before finish discards staging
on normal release. Abrupt termination can leave orphan staging. No
additional integration method or numerical control is used.

### Reproduction

Use the same two DIODE_ANALYTIC originals for all runs. Check the
hashes in the table below. From the Spice repository root with PowerShell
7.4 or later, set the variables to absolute paths. Use a new working
directory under the artifact root for RAW and timing results.

```powershell
foreach ($dir in $decks,$out) {
    if (!(Test-Path -LiteralPath $dir -PathType Container)) { throw $dir }
}
$env:SPICE_ASCIIRAWFILE='1'
foreach ($tag in 'forward_model','breakdown_model') {
    if (Test-Path -LiteralPath "$out/$tag.raw") { throw 'Use fresh output' }
    & $ng -n -b -r "$out/$tag.raw" -o "$out/$tag.log" "$decks/$tag.cir"
    if ($LASTEXITCODE) { throw $tag }
}
& ./v2/scripts/Measure-DiodeWriters.ps1 -Engine $exe -Apache $adapter -WaveformIO $lib -WaveDiff $wd -Decks $decks -RawDirectory $out -Output "$out/four"
foreach ($mode in 'plain','zstd') {
    $env:SPICE_WAVEFORMIO_CODEC=$mode
    & ./v2/tests/ArrowStreaming.ps1 -Engine $exe -Provider $lib -LegacyProvider $adapter -Bridge $bridge -Output $out
}
```

### Windows x64 measurements, 2026-12-29

Base a00444d, MSVC 19.44 release. WaveformIO GCC 16.2, -O3,
AVX2, loop and SLP vectorization enabled. No hot-loop SIMD claim.
All IPC modes use the Apache Arrow encoder. The library modes exercise
a different delivery path. The table measures the whole solver process
including recording, excluding later verification. Each deck ran once
per mode serially in reversed orders on E: exFAT. Peak working set is
sampled at 250 ms intervals. Sizes in MB use 1000000 bytes.

| Deck | Output | Wall s | CPU s | Peak MB | File MB |
| --- | --- | ---: | ---: | ---: | ---: |
| Breakdown | CSV | 100.09 | 60.38 | 1188.65 | 439.99 |
| Breakdown | Synchronous IPC | 71.79 | 48.77 | 13.73 | 320.10 |
| Breakdown | WaveformIO plain | 85.11 | 49.39 | 14.82 | 320.10 |
| Breakdown | WaveformIO Zstd | 73.70 | 49.08 | 15.77 | 69.53 |
| Forward | WaveformIO Zstd | 113.98 | 71.95 | 15.67 | 69.53 |
| Forward | WaveformIO plain | 96.62 | 71.27 | 14.90 | 320.10 |
| Forward | Synchronous IPC | 76.28 | 50.33 | 13.63 | 320.10 |
| Forward | CSV | 89.39 | 62.34 | 1188.60 | 279.99 |

ngspice-47+ took 146.85 and 165.54 seconds respectively writing
ASCII RAW with different reporting and sample retention. CPU time and
elapsed time varied substantially. This is a finite end-to-end sample,
without repeated trials or a confidence interval. Synchronous IPC had
the lowest measured wall time on both decks. Zstd saved 78.3% relative
to plain IPC. The decks settle near DC and favor compression.

All eight runs retained 10000003 states including time zero. WaveDiff
9fb9dfa compared three channels on 10000008 unaligned reference knots
per run, with relative tolerance 1e-4 and absolute floors 1e-6 V and
1e-9 A. Zero misses in 240000192 repeated scalar checks. The two plain
writers produced matching SHA-256 per deck. These measurements do not
qualify fast-switching or broadly nonlinear behavior.

| Artifact | SHA-256 |
| --- | --- |
| Breakdown input | 78037F3A1CAEA359826ABC8A3ADBA761AB3EEB2F610435EB6B7F32C8BB88BB5F |
| Forward input | A2FF0570F75D14CCB3DE4619364CB86664AE2E0C2BF664B9A73C4DA046163E6F |
| Spice | FA3CDE098661DA76923BD258CBFBB19DBBB9B3C2491D7E52FE968824CEFA5A0C |
| WaveformIO | A54F8CB75708F7B568ED85D5D8178B18CB2BC0915C219696E94DAC05433334E5 |
| Synchronous adapter | E34AA9937F86F2A0B9BCE4A94BACC663E24650A8353CDE4B42D2FB61DEDB4C77 |
| WaveDiff | 69627CCA34F5BD6EC7498BF302A83E4EAF0E45EF18C8E65682034EDAFDB99440 |

Local evidence under E:/Artifacts/Spice-WaveIO-a00444d includes
four/hashes.csv, four/times.csv, four/*.diff.json and sink.txt.
The 40001-row RC test exercises changing samples, conflicts, failed
runs and closed-provider behavior. After restoring the matching DLL
search order for the bridge, LLVM coverage across the three provider
configurations measured 92.98% lines and 69.44% branches in
cli/arrow_sink.hpp. PowerShell scripts were not instrumented.

Release CTest passed 19/19. StrictDoc 0.30.4 parsed six Spice files.
Both native codecs passed ArrowStreaming.ps1 including unknown codec
and unavailable compression diagnostics. WaveForge transient-check
compared the uncompressed and Zstd files for each deck. Both had
10000003 identical four-double rows including timestamps (80000024
bitwise comparisons). The seeded library property test, time-order
mutant and separate binding coverage are in WaveForge 0182136,
docs/verification/arrow-native.md. Windows x64 only.

## Reusable transient buffers (ARCH-QUAL-063)

With the new WaveformIO module, Spice requests a writable column-major
batch on the first accepted sample and submits its actual length. No
additional packed payload is built for partial batches. There is no extra
Spice-to-library batch copy. State-to-column placement, validation, IPC
encoding and OS file I/O remain. The provider holds two fixed-capacity
slots. A producer blocks until a slot is no longer borrowed by Arrow.
Summary JSON reports arrow_delivery as leased or append. Missing optional
extension selects the original append ABI. A malformed extension fails.

Use the same variables and original ngspice files as ARCH-QUAL-062.
Pass a fresh output path and keep the synchronous adapter separate from
the WaveformIO module. The script checks the reported delivery path before
accepting a time. The explicit RC regression verifies both exact and short
final batches. The script can also check a previous provider with
-ExpectedDelivery append.

```powershell
if (!(Test-Path -LiteralPath $out -PathType Container)) { throw $out }
& ./v2/scripts/Measure-DiodeWriters.ps1 -Engine $exe -Apache $adapter -WaveformIO $lib -WaveDiff $wd -Decks $decks -RawDirectory $out -Output "$out/pair" -CompareBuffers
foreach ($mode in 'plain','zstd') {
    $env:SPICE_WAVEFORMIO_CODEC=$mode
    & ./v2/tests/ArrowStreaming.ps1 -Engine $exe -Provider $lib -ExpectedDelivery leased -LegacyProvider $adapter -Bridge $bridge -Output $out
}
```

### Counterbalanced measurements on Windows x64, 2026-12-29

Spice base 9a3757e and WaveForge base a0f1ee6. Same MSVC and GCC
release configurations as ARCH-QUAL-062. Original input hashes, synchronous
adapter and WaveDiff unchanged. New Spice SHA-256
D4FC693DAED7671AA5AD666A40DEF4B1AD3EABC359F06A711803AA58AEABECD7
and WaveformIO SHA-256
9339FAE80475BC2D91BE9F4341A06F609763E1BBB3290A3AB39475CBAC2B3E21.
Reused ngspice-47+ ASCII RAW hashes
54C1E72CCB7519104C1FB62F933403C157F982AA77BAA82F482895D2C75257A6
and BEF7D943162934F3D81B4F1268D8685CED18AC75C2B3317C8BAE3638B63B6D06
for breakdown and forward respectively.

| Deck | Provider | Wall seconds, trials 1 / 2 | CPU seconds, trials 1 / 2 | Highest sampled MB |
| --- | --- | ---: | ---: | ---: |
| Breakdown | Synchronous | 58.59 / 131.35 | 47.80 / 47.97 | 13.63 |
| Breakdown | Leased | 59.22 / 122.46 | 49.17 / 66.20 | 14.94 |
| Forward | Synchronous | 72.29 / 72.95 | 49.33 / 49.30 | 13.74 |
| Forward | Leased | 113.98 / 108.22 | 49.86 / 69.95 | 14.88 |

Serial order was synchronous, leased, leased, synchronous on breakdown
and the reverse on forward. Summed elapsed seconds were 335.17 for
synchronous and 403.89 for leased. CPU totals were 194.39 and 235.19.
Two trials under varying host load cannot isolate the cost of copying or
establish a general speed ranking. Both output paths wrote the same
320096642 and 320096626 bytes for breakdown and forward respectively.

Each run emitted 10000003 states. All four recordings per deck were
byte-identical by SHA-256. Direct WaveDiff --reference-grid at the same
1e-4 relative, 1e-6 V and 1e-9 A absolute limits found zero misses in
240000192 repeated scalar checks (three signals times 10000008 points
times eight runs). No alignment or CSV conversion. These near-DC tests
do not establish switching accuracy. Local evidence is under
E:/Artifacts/Spice-Lease-9a3757e in pair/, ipc.csv, sink.txt and release.log.

LLVM 23 coverage of cli/arrow_sink.hpp across plain, compressed, previous
WaveformIO and synchronous paths was 93.59% lines and 71.11% branches.
The exact 32768-row boundary test ran separately on both release codecs.
The scripts themselves were not instrumented. StrictDoc 0.30.4 parsed all
six Spice documents.

Release CTest passed 19/19. The companion [WaveformIO implementation](https://github.com/jeffadickson/WaveForge/commit/761136ae206fcacae19e474e4af324a3abde0e58)
includes the two-address property test, mutation results and library
coverage. Output SHA-256 for both providers and both trials was
2F0728FE3888325E41FB13F96DB56ACC4E64F2884524C6EE34BE77C08DBBE717
for breakdown and
7F1BC0E5C790558C01E3A5DE9F14186FF34890B018DB4725FB0E61250B9F9FE7
for forward.

## Writer pipeline profile (ARCH-QUAL-064)

With a pipeline-capable WaveformIO module, Spice selects two slots
by default. Set SPICE_WAVEFORMIO_BUFFERS to 2, 4, 8 or 16 for a
specific depth. Remove the variable for earlier modules and the
synchronous adapter. Unsupported explicit settings fail. The codec
option remains independent. Accepted states are placed directly in
the leased columns. The writer validates batches in submission order
before encoding. Solver numerical safeguards remain in force. Wait
for a successful process exit and finish before consuming a recording.
A failed finish can leave an empty JSON file, never a success report.

The top-level arrow_profile object reports acquire_ns for acquiring
columns, submit_ns for submission (including synchronous writes for
the Apache adapter) and finish_ns including close and publication.
Configured modules add the WaveformIO worker counters described in
WaveForge docs/verification/arrow-native.md. Timers are wall time.
wait_ns is part of acquire_ns, file_ns is part of ipc_ns, and drain_ns
is part of finish_ns. Producer and worker times overlap. The difference
ipc_ns minus file_ns includes wrapping, encoding and compression.
File API time includes OS caching and is not a durability measurement.

To repeat on the same two original diode inputs use the variables
and ngspice RAW hashes in ARCH-QUAL-063. Provide separate verified
absolute directories for RAW inputs and fresh output under an existing
artifact root. Run from the Spice repository root with PowerShell 7.4+.

```powershell
foreach ($d in $decks,$raw,$out) {
    if (!(Test-Path -LiteralPath $d -PathType Container)) { throw $d }
}
& ./v2/scripts/Measure-DiodeWriters.ps1 -Engine $exe -Apache $adapter -WaveformIO $lib -WaveDiff $wd -Decks $decks -RawDirectory $raw -Output "$out/pool" -ProfilePool
foreach ($mode in 'plain','zstd') {
    $env:SPICE_WAVEFORMIO_CODEC=$mode
    & ./v2/tests/ArrowStreaming.ps1 -Engine $exe -Provider $lib -ExpectedDelivery leased -ExpectPipeline -LegacyProvider $adapter -Bridge $bridge -Output $out
}
```

Serial order was synchronous Apache Arrow, plain depth 2, 4, 8, 16
then Zstd level 1 at depth 2 for breakdown, reversed for forward.
One trial per configuration, Windows x64 MSVC and GCC release settings
as in ARCH-QUAL-062. Each recording has four double columns, 32768
rows per full batch, 306 batches and 10000003 rows including time zero.
Each allocated pool slot holds 1 MiB. Raw evidence and hashes remain in
E:/Artifacts/Spice-Pool-0293963/pool. See [per-run metrics](writer-pool.csv).
Blank counters indicate unavailable measurements on the synchronous path.

### Results, Windows x64, 2026-12-29

| Configuration | Breakdown seconds | Forward seconds | Sum seconds |
| --- | ---: | ---: | ---: |
| Synchronous Apache IPC | 64.95 | 71.04 | 136.00 |
| Plain, 2 slots | 75.16 | 95.42 | 170.58 |
| Plain, 4 slots | 114.33 | 105.85 | 220.19 |
| Plain, 8 slots | 88.63 | 105.18 | 193.80 |
| Plain, 16 slots | 96.30 | 108.79 | 205.09 |
| Zstd, 2 slots | 74.53 | 82.90 | 157.43 |

Every worker run peaked at one outstanding batch and zero full-pool
waits. Validation consumed 68 to 116 ms per deck. Plain IPC consumed
284 to 347 ms, including 258 to 316 ms in file calls. Zstd IPC took
404 to 433 ms including 85 to 91 ms in file calls. The writer spent
most of the run awaiting samples. During the two-slot plain runs,
acquire, submit and finish combined accounted for 1.36 s of 75.16 s
and 0.22 s of 95.42 s. Most elapsed time is outside those calls. These
counters do not distinguish Newton solves, model evaluation, sample
placement and OS scheduling. No inference of a compression-only time.

Two slots remain the default. Peak process working set rose from about
15 MB at depth two to 30 MB at sixteen. Solver process CPU varied from
47 to 71 seconds. One trial per configuration under variable host load
cannot establish a general speed ranking or causality for the timing gap.

Spice 0293963 base, executable SHA-256
706CFA907D137BF767A9F6FBF8A1E1119B77676A6853589CF594027EB1A61430.
WaveForge 68f0354 base, writer SHA-256
160A97EA8A78732201A7E03FA6B8F4418637FFF0894F2B7B75875C1874C53168.
Unchanged synchronous adapter and WaveDiff 9fb9dfa from ARCH-QUAL-062.

All twelve WaveDiff runs checked three signals at 10000008 original
ngspice points with --reference-grid, relative tolerance 1e-4 and absolute
floors 1e-6 V and 1e-9 A. Zero misses in 360000288 repeated scalar checks.
Plain recordings matched the ARCH-QUAL-063 file hashes at every depth.
The [WaveformIO writer and tests](https://github.com/jeffadickson/WaveForge/commit/bce5f3353843189f9d330ef5d2a39c3f51e47267)
also verified bitwise equality of decoded compressed and synchronous
recordings on both decks including the complete time axis.

Release CTest passed 19/19. RC checks covered all depths, both codecs,
exact and partial batches, invalid settings and fallback providers.
LLVM coverage of cli/arrow_sink.hpp was 92.74% lines and 75.00% branches.
No instrumentation of PowerShell or coverage claim for the full solver.
StrictDoc 0.30.4 parsed all six documents. See WF-ARROW-12 for seed,
worker mutation and library coverage. Only Windows x64 was exercised.

## Transient solver isolation (ARCH-QUAL-065)

For a single streamable transient, `--no-waveform` now discards the
trajectory as it is produced. It used to accumulate a vector per sample.
The CLI retains history when consumers such as measurements require it.
Add `--profile-transient` for the JSON counters on a streamable transient.
The first attempt and every 997th attempt thereafter contribute wall-clock
nanoseconds. Timer overhead and scheduling affect these samples. Newton
includes device evaluation, linear factor and solve (including refinement),
and independent backward error. These timers cover Newton calls only.
Step includes Newton and the sink callback. The callback excludes final
drain and asynchronous worker activity. Use process elapsed time for
end-to-end comparisons. No internal timers run without the flag.

### Windows x64 release measurements

Base 5755a98, MSVC 19.44 /O2 /Ob2, default sparse LU without KLU.
No CPU-specific flags or verified SIMD claim. Two preliminary runs
with recording disabled and stop shortened to 300 ms showed Newton at
83–86% of sampled step time. Newton now reuses per-analysis trial and
stamp storage, saving fallback candidates only on rejection. Sparse LU
reuses traversal and numeric workspace, clearing it even after failures.
Real backward error uses stack scratch through 32 rows and a single
allocation above that. Each step still evaluates devices and checks the
actual factorization, residual, update and backward error.

Paired 300,002-step diagnostic reruns, baseline with identical profiling
and discard but without the allocation changes, reversed order on forward.
Process CPU seconds fell from 1.391 to 0.688 on breakdown and 1.547 to
0.828 on forward. Elapsed seconds were 1.670 to 1.659 and 2.046 to 0.990.
These short runs are separate from the unmodified ten-second decks below.

| Original input | Disabled | Sync Apache | Async two slots | ngspice 47+ ASCII RAW |
|---|---:|---:|---:|---:|
| breakdown_model | 26.11 s | 24.52 s | 25.48 s | 158.87 s |
| forward_model | 26.86 s | 25.17 s | 26.16 s | 190.71 s |

One run per configuration. The first ngspice run overlapped some build
activity. Process CPU seconds for ngspice were 101.34 and 116.19.
Different output encodings and time grids limit comparisons to these
workflows. [Recorded counters](solver-profile.csv) include sampled peak
working set in bytes. Newton took 76–79% of sampled step time, with
device evaluation and factor/solve each near one fifth of the step.
Recorded callbacks took 2.7–4.0%. Both asynchronous runs had 306 batches,
one occupied slot at peak and zero waits. There is no evidence of a
throughput advantage from background writing on these decks.

All six runs accepted 10,000,002 steps, zero retries, one Newton iteration
per step. WaveDiff used all 10,000,008 original reference times without
alignment, both node voltages and the source current. Zero mismatches
per 30,000,024 values in each of four files at relative 1e-4, absolute
1 µV and 1 nA. Maximum absolute differences were 41.87 nV and zero A
on breakdown, 2.78e-16 V and 1.23e-28 A on forward. Both writers matched
the previous plain file hashes exactly. Disabled runs have no waveform
to compare. These constant-bias inputs offer limited dynamic coverage.
The separate sinusoidal diode test exercised 4,780 Newton iterations in
2,001 steps with matching recorded and discarded counts.

### Replay

Use ARCH-QUAL-064 tool paths and original decks, a fresh existing
artifact directory and the ngspice console executable. For each deck
time the ngspice process independently, with no reader during timing.

```powershell
foreach ($d in $decks,$out) {
    if (!(Test-Path -LiteralPath $d -PathType Container)) { throw $d }
}
$env:SPICE_ASCIIRAWFILE=1
foreach ($tag in 'forward_model','breakdown_model') {
    if (Test-Path -LiteralPath "$out/$tag.raw") { throw "Use a fresh directory" }
    Measure-Command { & $ng -n -b -r "$out/$tag.raw" -o "$out/$tag.log" "$decks/$tag.cir" }
    if ($LASTEXITCODE) { throw $tag }
}
& ./v2/scripts/Measure-DiodeWriters.ps1 -Engine $exe -Apache $adapter -WaveformIO $lib -WaveDiff $wd -Decks $decks -RawDirectory $out -Output "$out/full" -ProfileSolver
```

Local evidence under E:/Artifacts/Spice-Solver-5755a98, including
full/hashes.csv and WaveDiff JSON. Timed CLI SHA-256
974408E82A286213260691342A04AF9A5FE13F810D68611B8E08B1DA8DFB58A9,
diagnostic baseline 8EE8333384B00591FC63A662828B650B41EF529C7502CD7AD1771E24E0D8E599.
The full test build subsequently relinked the CLI. Fresh reference SHA-256
breakdown 3E05326BA235CECB099F24BD9FEF0FC5946420B1D417879212A4FF468110DB9D
and forward A86059264CED50C579317F5A589DC43008EF9FF6809F65C465A0346C1F3C283F.

ngspice reported missing spinit and ran SPARSE 1.3 at 27 °C without a
compatibility mode. Both reference logs confirmed four columns including time.

### Verification scope

MSVC Release build and `ctest --test-dir $build -j2 --output-on-failure --timeout 1200`
passed 19/19 after making the repeated CLI ramp test explicitly request
summary-only mode. It had collided with its own automatic recording on
the second run. ArrowStreaming.ps1 with -ExpectedDelivery leased
-ExpectPipeline and the synchronous legacy provider passed on both
release and instrumented builds. StrictDoc 0.30.4 parsed six documents.
Sparse replay exercised 128 trials (0x51A2), including singular factors.
The fuzz suite uses 0x5EED2026 and its XOR with 0xA5A5A5A5 for 3,000
deck and 1,500 SPEF/expression/API mutations. One targeted mutation
replacing RHS assignment with resize in sparse LU failed 14 checks,
including the new workspace boundary test. No broad mutation campaign.

LLVM 23 clang-cl source coverage via -fprofile-instr-generate and
-fcoverage-mapping, llvm-profdata merge and llvm-cov report, line/branch:
ArrowStreaming and 3 ms diode diagnostics covered analyses.cpp 41.28/27.39%,
newton.cpp 42.89/24.21%, newton.hpp 100/100% and main.cpp 22.41/24.92%.
Separate unmutated M2a run (16 cases) covered dense_lu.cpp 74.83/61.11%
and sparse_lu.cpp 85.00/76.07%. No PowerShell, whole-suite or Linux
coverage measurement.

## Exact diode and sparse factor reuse (ARCH-QUAL-066)

RSpice snapshot 29c28a022625fd7cc2c56ead1cce2d3066663074 compares
the complete factored input in crates/rspice-matrix/src/sparse.rs.
Its crates/rspice-core/src/engine/transient/residual.rs caches a static
base and restores a source-side trial for eligible diode topologies.
Spice retains its own F/Q assembly order. Sparse LU compares all CSC
bytes against its validated snapshot, invalidating on failure or new
analysis. Each RHS is still solved and checked. A one-entry scalar
diode cache keys intrinsic voltage bits and effective temperature.
A hit re-stamps current, charge and derivatives, recalculating the
external series current. The cache contains no integration state.

For native diode, independent source and RLC networks the final
direct physical Newton evaluation at the accepted bias also supplies
the trial stamps. Recovery and unsupported families retain independent
evaluation. The existing experimental SOI switch is unchanged.
The profiler counts numeric factorizations, exact reuse and final
stamp consumption. Device timings inside Newton exclude the final
evaluation that used to occur outside Newton.

### Original 10 s diode decks on Windows x64

[Six profiles](factor-reuse.csv), MSVC 19.44 Release /O2 /Ob2, automatic
sparse LU. Each accepted 10,000,002 steps with no retries. Each needed
four numeric factorizations and reused factors 9,999,998 times.
Each consumed 10,000,002 converged stamps. The two asynchronous runs
each produced 306 batches without waiting for a slot.

| Process | Breakdown elapsed / CPU s | Forward elapsed / CPU s |
|---|---:|---:|
| Disabled | 21.51 / 16.75 | 22.25 / 18.23 |
| Apache Arrow synchronous | 48.46 / 18.95 | 24.58 / 19.55 |
| WaveformIO asynchronous | 31.13 / 18.06 | 26.37 / 18.89 |
| ngspice 47+ ASCII RAW | 147.20 / 101.55 | 352.23 / 117.91 |
| RSpice 0.1.0 release binary RAW | 359.31 / 91.09 | 363.69 / 92.72 |

One observation per cell. System contention varied, including concurrent
compilation during ngspice and test and comparison activity during RSpice.
Recording formats differ. RSpice exports just the printed node, while
Spice and ngspice export two voltages and one current. Use CPU time to
assess work here. The elapsed ratios cannot establish a general speedup.

A second comparison ran unprofiled, two-buffer plain Arrow with 6654b48
and this change, old first on breakdown and new first on forward.
Breakdown CPU fell from 23.75 to 18.406 s (22.5%), elapsed rose from
28.74 to 44.87 s. Forward CPU fell from 25.375 to 18.484 s (27.2%),
elapsed fell from 35.13 to 23.60 s. Each pair was byte-identical
and matched both profiled writers. These constant-bias decks favor exact
reuse. Dynamic devices with changing Jacobians can still require every factor.

### Accuracy and replay

Repeat ARCH-QUAL-065 with the same decks and tools. WaveDiff compared
each writer to 10,000,008 ngspice knots at relative 1e-4, absolute
1 µV and 1 nA without alignment. All four comparisons passed, zero
misses in 120,000,096 values. Maximum voltage errors were 41.87 nV
breakdown and 2.78e-16 V forward, maximum current error 1.23e-28 A.

RSpice initially exited 75 for both inputs (2,000,000 point default).
Use the standalone release executable from the 113-deck replay and
a fresh output directory containing the full/ recordings above.
Only the child run budgets need raising. Use a dedicated PowerShell session.

~~~powershell
foreach ($d in $decks,$out,"$out/full") {
    if (!(Test-Path -LiteralPath $d -PathType Container)) { throw $d }
}
$env:RSPICE_MAX_ANALYSIS_POINTS='11000000'
$env:RSPICE_MAX_RESULT_VALUES='100000000'
foreach ($tag in 'forward_model','breakdown_model') {
    & $rsp run "$decks/$tag.cir" -q --format raw --output "$out/$tag-peer.raw" --summary "$out/$tag-peer.json"
    if ($LASTEXITCODE) { throw $tag }
}
& ./v2/scripts/Compare-DiodePeer.ps1 -Directory $out -WaveDiff $wd
~~~

Both RSpice summaries recorded one successful run. The helper checks
the binary header, length, endpoints, finiteness and monotonicity, then
exports round-trip decimal ASCII RAW for WaveDiff. It deliberately
returns failure on disagreement. Breakdown V(1) passed with maximum
41.87 nV error. Forward V(2) missed all 10,000,008 points from time
zero. RSpice started at 0.1994903913246726 V versus 0.2 V in ngspice
and Spice, a sustained 509.61 µV discrepancy. Cause unresolved.
No other RSpice signals were available. No accuracy thresholds changed.

### Verification

MSVC release build and ctest -j2 --output-on-failure --timeout 1200
passed 19/19, including the ARCH-QUAL-065 seeded fuzz and sparse
property cases. StrictDoc 0.30.4 parsed all six documents. The binary
adapter rejected truncated input. LLVM 23 clang-cl instrumented
source coverage (-fprofile-instr-generate -fcoverage-mapping,
llvm-profdata merge and llvm-cov report) measured these lines/branches:
17 M2a cases, sparse_lu.cpp 86.12/76.25%. Six M2b cases,
linear_devices.cpp 34.76/26.30% and analyses.cpp 47.83/31.04%.
No coverage measurement for CLI reporting, PowerShell, the complete
suite or Linux. Two isolated mutations failed as expected. Comparing
only the first matrix entry failed seven checks and ignoring diode
temperature failed the new constant-bias temperature test.

Raw evidence E:/Artifacts/Spice-Factor-6654b48, including full/hashes.csv.
SHA-256 of the compared executables and original input reference files:

- Spice before D3D9D099AE5AE3785380C80BF5BF020FA062229D1CB91B0CDA14BC471ACC3F32
- Spice after 83AADCB36E08BC20C36537FD6B252D72CA6EE734EC2BD075A5E1C6514C6446BD
- RSpice C9C6AFF58144E68C09283AAF9770610F03BCC8B37670A4A1B1414C7340B34A6B
- ngspice breakdown RAW 1A07F8A189CBB975105409F399082A51B7562D74699EA4C5A30141C03E8AF7C2
- ngspice forward RAW 5690AF11545F2DEDFEADE71F76B09687333C4DAC1461155507C590C3B5DC9B3A
### Dynamic benchmarks (ARCH-QUAL-067)

Windows x64 release, MSVC 19.44 /O2, based on 5076704. Use the pinned
RSpice corpus 29c28a022625fd7cc2c56ead1cce2d3066663074 (tests/ngspice)
and the real b3soi OSDI providers via SPICE_V2_SOI_OSDI_DIR. The three
ring51 decks are unchanged. The two 100 kHz, 50-cycle converters in
tests/dynamic are new common fixtures with winding resistance, diode
series resistance and capacitor ESR. They exercise real switching,
without the mixed-signal controller in the separate VAMS example.

Set SPICE_WAVEFORMIO to the native wave-transient.dll (two leased buffers).
From the repository root supply existing executable paths, corpus and
an existing unique artifact root. Use fresh children. For example:

```powershell
foreach ($dir in $corpus,$root,'v2/scripts') {
    if (!(Test-Path -LiteralPath $dir -PathType Container)) { throw $dir }
}
$bins = @{ Corpus=$corpus; Engine=$exe; Ngspice=$ng; Rspice=$rsp }
& ./v2/scripts/Measure-Dynamic.ps1 @bins -Output "$root/power" -Cases buck,boost
& ./v2/scripts/Measure-Dynamic.ps1 @bins -Output "$root/ref" -Cases fd,pd,dd -Tools ng,peer
& ./v2/scripts/Measure-Dynamic.ps1 @bins -Output "$root/soi" -Cases fd,pd,dd -Tools native -Extra '--autonomous-soi' -TimeoutSeconds 3600
& ./v2/scripts/Compare-Dynamic.ps1 -WaveDiff $wd -Native "$root/power" -Reference "$root/power" -Output "$root/powerdiff" -Cases buck,boost
& ./v2/scripts/Compare-Dynamic.ps1 -WaveDiff $wd -Native "$root/soi" -Reference "$root/ref" -Output "$root/soidiff" -Cases fd,pd,dd
```

Comparisons return failure on disagreement. Run independently to collect
both reports. WaveDiff 9fb9dfa reads Arrow, except for the multi-analysis
PD deck where the transient RAW is projected to CSV. PD requests both
201 DC points and a transient. Only transient v(out) is compared for PD.
Use each reference grid with no shift, relative 1e-4, absolute 1 µV
and 1 nA. The endpoint ULP option handles a last-bit difference in 50 ns.
This is a diagnostic comparison, separate from strict corpus totals.
Use every ngspice reference signal for FD, DD and converters, twelve
external ring signals for RSpice FD/DD and nine for both converters.
Do not infer equivalence of internal device nodes across simulators.

RSpice's matrix sparse.rs retains factor storage and checks numeric values,
and engine/transient/residual.rs distinguishes carried and attempt data.
Here sparse LU exchanges the finished lower column with scratch after
pattern validation, copying instead for overlarge buffers. Voltage switches
can reuse final converged stamps before normal commit or rollback. In the
ngspice dialect positive SW VH selects hysteresis unless overridden. Direct
PULSE crossings get two interior samples around each threshold on finite
nonoverlapping ramps, limited to 25,000 cycles. The smooth transition and
adaptive grids still differ from ideal discontinuities.

For rings use BTF/AMD and reuse-soi-stamps throughout. The experimental
autonomous-soi switch additionally asserts time and iteration independence
for stateless B3SOI. It permits identical local voltages at the same
temperature to reuse accepted responses on iteration zero. Never enable
it for time-dependent providers. It excludes prediction. No change to
default SOI behavior. The FD recording retained its exact SHA-256
ed0811f0de0c30cbd998d4f2d9a0184eac6ebd2c9b11b0ce7e548f6b123c7736.
There were 20,911 accepted steps, 8,505 retries, 126,668 factorizations
without numeric reuse, and 2,334,818 device bypasses in the experiment.
Device evaluation took 160.55 of 168.31 ms of sampled Newton time
(30 sampled attempts). Baseline was 166.62 of 173.29 ms. Arrow never
waited for buffers. Sparse solves took only 5.24 ms in those samples.

#### Ring results

Single full 50 ns runs, wall / CPU seconds, with other processes active.
The baseline FD took 327.57 / 211.25. The ring trial took 359.00 /
220.17, and the release repeat 452.70 / 252.73 with identical Arrow.
This experiment did not demonstrate a ring speedup. Keep the flag opt-in.
The initial native PD and DD attempts exceeded 600 s in both configurations.
An initial attempt to export multi-analysis PD via Arrow was rejected,
then repeated with RAW. Longer PD and DD trials used a 3600 s timeout.
Those two results use the ring trial binary before switch-only changes
and internal option field reordering. Only FD was repeated on the
final binary. Timing includes PD's additional DC sweep. DC count
confirmed, DC values unverified. No PD profile available in RAW mode.

| Ring | Spice | ngspice | RSpice | ng misses / values, output RMS | RSpice misses / values, output RMS |
|---|---:|---:|---:|---:|---:|
| FD | 452.70 / 252.73 | 8.12 / 4.61 | 40.60 / 23.58 | 157800 / 228180, 1.303 V | 71466 / 106908, 1.241 V |
| DD | 1039.52 / 597.27 | 185.41 / 84.16 | 91.07 / 41.03 | 492753 / 565800, 1.313 V | 57088 / 84588, 1.344 V |
| PD | 1207.10 / 674.06 | 49.25 / 28.42 | 75.56 / 49.78 | 5547 / 6229, 1.468 V | 9972 / 11134, 1.476 V |

DD recorded 44,118 accepted and 17,764 rejected steps. Device evaluation
used 607.73 of 652.67 ms sampled Newton time, linear work 33.26 ms,
4,901,299 bypasses and zero numeric hits in 261,279 factorizations.
PD accepted 49,446 steps, rejected 19,825 and bypassed 5,195,952 calls.
Investigate time integration and phase drift before relaxing any error
control. No complete waveform agreement on any of these five decks.

#### Converter observations

Median wall / CPU seconds, three process runs each in rotated tool order.
Spice uses Arrow, the references ASCII RAW. Concurrent work, E: I/O,
and different serializers make wall times noisy. This measures the
requested workflow, not isolated solver throughput.

| 500 µs | Spice | ngspice 47+ | RSpice 0.1.0 |
|---|---:|---:|---:|
| Buck | 2.572 / 0.734 | 3.984 / 1.578 | 26.488 / 2.453 |
| Boost | 2.927 / 0.750 | 3.394 / 1.484 | 26.398 / 2.500 |

Separate paired native runs (old/new, new/old, old/new) had median CPU
seconds 0.781 → 0.734 buck and 0.781 → 0.656 boost. Median wall seconds
were 4.599 → 2.067 and 2.998 → 4.566. Three new recordings matched
byte for byte per deck. No consistent wall-time gain established.
Linear work took 281.5/801.3 and 318.8/842.2 µs of sampled step time
(51 samples per deck). With 200 extra crossings per deck, factorizations
went from 82,090 to 80,240 and 65,641 to 66,540 respectively. The
solver reused 50,201 and 50,151 final stamps. Neither deck rejected a step.

| Deck / reference | All-channel misses before → after / values | Output RMS before → after | Output misses after |
|---|---:|---:|---:|
| Buck / ng | 258314 → 15996 / 465930 | 19.761 mV → 27.59 µV | 0 / 51770 |
| Buck / RSpice | 258998 → 16266 / 468072 | 19.750 mV → 28.88 µV | 0 / 52008 |
| Boost / ng | 287593 → 284 / 463572 | 21.831 mV → 11.07 µV | 0 / 51508 |
| Boost / RSpice | 289739 → 300 / 467172 | 21.786 mV → 748.08 µV | 100 / 51908 |

Against ngspice, buck still misses 2,368 switch-node, 8,533 inductor
current and 5,095 supply current values. Peak switch error reaches
10.21 V at edges. Boost misses 142 values each on copper and switch.
The RSpice boost output peak difference is 26.73 mV. These are failures
under the stated bounds, even where output voltage passes.

#### Verification scope

Release CTest 19/19 (cmake --build with two jobs, ctest -j2
--output-on-failure --timeout 1200), including public qualification,
seeded fuzz and malformed-input cases (0x5EED2026, also XOR 0xA5A5A5A5),
and sparse randomized checks (0x51A2). Ran spice_v2_soi_charge_tests
with the provider directory and corpus, including rollback, one-ULP bias
change and committed reuse for all three families. StrictDoc 0.30.4
SDReader read all six requirements files.

Clang-cl source coverage (-fprofile-instr-generate -fcoverage-mapping,
llvm-profdata merge -sparse, llvm-cov report), selected translation
units linked with release test objects. Line / branch coverage percentages
were 85.75 / 76.03 for sparse_lu.cpp (M2a), 33.76 / 23.90 for
linear_devices.cpp and 41.61 / 25.11 for analyses.cpp (M2c),
51.78 / 38.83 for osdi_loader.cpp (SOI charge). Three separate scratch
mutations caught out of three tried, halving the first swapped lower
entry, suppressing crossing brackets and disabling committed reuse.
No global coverage estimate, parser/CLI or script coverage measurement,
or exhaustive mutation campaign. Also checked rejection of a timed-out
candidate by Compare-Dynamic.

Local evidence under E:/Artifacts/Spice-Dynamic-5076704. SHA-256:

```text
5076704 baseline 83AADCB36E08BC20C36537FD6B252D72CA6EE734EC2BD075A5E1C6514C6446BD
ring trial       00DE27654E556D95CCDD580982D62E56DEFD11CE0B7B178086207B10C7E28536
release CLI      B7382CFE30682CD0F223C27A7768C5BA23C0D76CDD784354BB56C8DCB042787E
ngspice          12BC57018AA5142D28065704D09BC6B06DA2A3886F7864CA042ED4824CCF910F
RSpice           C9C6AFF58144E68C09283AAF9770610F03BCC8B37670A4A1B1414C7340B34A6B
WaveDiff         69627CCA34F5BD6EC7498BF302A83E4EAF0E45EF18C8E65682034EDAFDB99440
wave-transient   160A97EA8A78732201A7E03FA6B8F4418637FFF0894F2B7B75875C1874C53168
```

### Explicit SOI scratch reuse (ARCH-QUAL-068)

The previous timer attributed most sampled Newton time to device loads.
It did not account for a large cost outside Newton. The host also copied
opaque instance storage at commit and rollback. The x64 FD, DD and PD
qualification descriptors report 144496, 144624 and 144152 bytes per
transistor respectively, including arrays sized for diagnostic nodes.
The bridge already reconstructs trial data from its pristine device,
current bias and setup. Its only charge history lives in the host.

The private library-wide uint32 export SPICE_REPLAYABLE_SCRATCH_V1 must
equal one. It promises that subsequent evaluations, including those after
a rejected trial, are independent of old scratch and that no separate
accepted instance snapshot is required. The loader also requires zero
states and zero noise sources. All other providers retain byte snapshots.
A zero state count alone is insufficient. Accepted DAE history, cache
invalidation, finite checks and timestep tolerances remain unchanged.
An older CLI ignores the symbol. Older modules need rebuilding with
Build-SoiQualification.ps1 to obtain the benefit.

#### Full rings

Windows MSVC 19.44 /O2. Repeat the ARCH-QUAL-067 native commands above
with the same unmodified corpus and flags, using e912fa2 as the starting
point. Build the three providers using the script above with -Source
pointing at clean ngspice e8285746c73a8229cf922487c8ccfcf6bea61bce and
-Output pointing at a fresh artifact directory. Set SPICE_V2_SOI_OSDI_DIR
to that directory. Compare-Dynamic.ps1 used the original retained
ngspice and RSpice RAW plots, with source deck hashes checked. No new
reference timings. Prior numbers are the ARCH-QUAL-067 release FD and
trial DD/PD runs. Single observations with concurrent work, so use CPU
time as the primary indicator. The PD DC sweep executed but only the
transient was recorded.


| Ring | CPU seconds prior → new | Wall seconds prior → new | Accepted / rejected | Output |
|---|---:|---:|---:|---|
| FD | 252.73 → 100.50 | 452.70 → 219.45 | 20911 / 8505 | identical Arrow |
| DD | 597.27 → 285.91 | 1039.52 → 606.02 | 44118 / 17764 | identical Arrow |
| PD | 674.06 → 353.78 | 1207.10 → 864.08 | 49446 / 19825 | identical ASCII RAW |

All three recordings matched their prior SHA-256. WaveDiff again failed
all six comparisons with exactly the ARCH-QUAL-067 counts and output RMS
errors. This is a performance improvement only. For FD the sampled
step time outside Newton fell from 184.91 to 2.01 ms over 30 samples.
Device evaluation still consumed 145.64 of 153.05 ms inside Newton.
DD used 727.44 of 775.96 ms inside Newton for device evaluation.
The remaining phase errors and retry rates are open.

#### Controller experiment

Separate 6 ns FD diagnostic, same circuit and flags with --csv instead
of --arrow and only the transient stop shortened. Run ngspice -n -b
with ASCII RAW on this diagnostic and separately with a maximum step
of 0.625 ps. Measure-SoiRing.ps1 -StopNs 6 compared unshifted v(out).
Only two rising edges were paired after 3 ns. These are diagnostics,
not additional original-deck passes.

| Policy | Accepted / rejected | Stock RMS V | Fine RMS V | Fine last rise lag ps |
|---|---:|---:|---:|---:|
| Existing | 2077 / 713 | 0.330086 | 0.113005 | 3.325 |
| --soi-pi | 2308 / 501 | 0.335116 | 0.097540 | 2.273 |
| --soi-retry-growth | 2076 / 641 | 0.330997 | 0.111951 | 3.050 |

Neither alternative improved both references. Keep the existing default.
With the same marked modules, the e912fa2 CLI versus this release took
22.19 versus 10.14 CPU seconds for the existing policy. Both CSV files
had SHA-256 756d96cb039afcd827ef288809dd9cea54c810b6d3898854d78e2b360847fcdb.
The control CLI lacks the extension so it always snapshots. Local artifacts
are under E:/Artifacts/Spice-SOI-e912fa2, including probe, the three
native recordings, comparisons and coverage.

#### Verification

Release CTest passed 19/19 including fuzz and public qualification.
The final M2b fixture assertion passed in a separate 6/6 rerun.
Ran spice_v2_soi_charge_tests with both older and marked modules. Seed
0xDDA067 exercises 16 rejected perturbations at each of four biases in
three families and checks exact residual, charge and both Jacobian arrays.
M2b also checks an unmarked OSDI 0.3 fixture. StrictDoc 0.30.4 SDReader
parsed all six files. Targeted clang-cl instrumentation of osdi_loader.cpp
linked with the release SOI charge tests recorded 51.88% lines and 38.99%
branches via llvm-cov. Removing rollback cache invalidation in a scratch
copy failed check 37. Only this mutation ran. No provider C or global
coverage measurement.

SHA-256 for replay:

```text
CLI  2D6EA726146066F17CD0E47EFB5D3CC6FC154AC202337AE91465062A25D7F7C3
FD   88B10991C92551243789A40D9DFE39277D8635DCB969CF2E362240D240486763
DD   C0D5BD8FB81FA8154F9B3E05D9E02C62B6F4AF92DC74E745B01C71AB8FC59310
PD   09BA88F94218728779B07FF1686AC20EB3C08B2207B4307B9791BE6DD75A2BA9
```

### Single SOI bias evaluation and terminal limits (ARCH-QUAL-069)

**Scope.** Windows x64 qualification modules only. Rebuild them with
Build-SoiQualification.ps1 against the clean kernel pin in ARCH-QUAL-068.
The simulator still owns Newton, integration, acceptance and rollback.
RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074 separates charge
companions from accepted history in engine/transient/state_advanced_mos.rs.
Its truncation.rs uses accepted time intervals and evaluates gate, body
and drain charge limits separately. That code was inspected for the
design. Our adapter has a different problem because the kernel provides
a combined transient matrix.

The old bridge called the semiconductor kernel once to get F and G and
again to obtain Q and G + aC. For non-debug transients the generated
local kernel now calls a capture hook at the end of the device stamp.
It saves G + aC with a = 1e12 per second, clears only the matrix and RHS,
and revisits the pinned kernel's zero-charge stamp with the same bias
solution. The second visit exits the hook without looping. The adapter
returns the second stamp's F and G, the retained Q and the difference
quotient for C. Failure to visit the capture hook is fatal. Keep separate
paths for AC, static and debug behavior. The build checks the kernel
revision, inputs and insertion point. Do not apply to other revisions
without rechecking the zero-charge path and the side effects of stamping.

The trapezoidal estimator now minimizes squared terminal limits before
one square root per trial. Backward Euler limits are already in seconds.
All voltage and charge checks and source corner handling remain active.

#### Time selection trials

Separate 6 ns FD experiment as in ARCH-QUAL-068, using Measure-SoiRing.ps1
against stock and 0.625 ps maximum-step traces. The last two rows were
rejected changes to the optional retry controller. Counts and unshifted
v(out) RMS in volts follow. The two-step control row uses retained
ARCH-QUAL-068 evidence.

| Growth after rejection | Accepted / retries | Stock | Refined |
|---|---:|---:|---:|
| Default | 2077 / 713 | 0.330086 | 0.113005 |
| Existing two intervals at 1.5× | 2076 / 641 | 0.330997 | 0.111951 |
| 1.25× then 1.5× | 2081 / 667 | 0.330805 | 0.111338 |
| Three intervals at 1.5× | 2080 / 652 | 0.330950 | 0.111327 |

Neither candidate reduced retries against the existing optional policy.
Both increased stock error against default. The shipped reduction changes
the cost of determining the limit. It does not target a different grid.

#### Original ring benchmark

Repeat ARCH-QUAL-067 with all three original 50 ns ring51 decks, including
the PD DC sweep, and the marked modules above. Run Measure-Dynamic.ps1
with -Cases fd,dd,pd -Tools ng,peer and separately per case with
-Tools native -Extra '--autonomous-soi' -TimeoutSeconds 3600. Use the
new Compare-Dynamic.ps1 script per case with the same reference directory.
Windows MSVC 19.44 /O2. New ngspice and RSpice process runs use the
same reference binaries as ARCH-QUAL-067. Wall / CPU seconds include
startup and output. Jobs overlapped, so single-run timings are indicative.
FD and DD use Arrow for Spice, while PD and both reference tools use
ASCII RAW. PD records only transient v(out) for comparison, with no
numerical DC comparison. Prior CPU times are from ARCH-QUAL-068.

| Ring | Prior CPU | Provider-only CPU | Combined wall / CPU | ngspice wall / CPU | RSpice wall / CPU |
|---|---:|---:|---:|---:|---:|
| FD | 100.50 | 79.09 | 140.09 / 87.28 | 6.17 / 4.64 | 25.65 / 20.91 |
| DD | 285.91 | 250.66 | 419.22 / 262.41 | 61.61 / 55.91 | 72.27 / 33.02 |
| PD | 353.78 | 321.44 | 643.59 / 330.02 | 39.20 / 27.25 | 67.14 / 45.56 |

To isolate device cost, the same combined CLI ran the 6 ns FD CSV
diagnostic three times per provider in old/new, new/old, old/new order.
Median CPU seconds fell from 11.75 to 8.75. All six CSV files were
byte-identical. No separate wall-time benefit is established for the
terminal reduction. Per-attempt timings sample every 997th trial.
Device evaluation still used 140.49 of 148.11 ms of sampled FD Newton
time and 369.95 of 406.00 ms for DD. PD uses the multi-analysis exporter
which has no equivalent profile.

Full recordings matched the SHA-256 of the prior and provider-only runs.
No change in accepted steps or retries. In FD, DD and PD order the
accepted / rejected counts were 20911 / 8505, 44118 / 17764 and
49446 / 19825. All six waveform comparisons still fail.

#### Phase and waveform verification

WaveDiff --spice with --reference-grid, --plot 'v(out)' and the same
tolerances and signal maps as ARCH-QUAL-067. RingPhase.ps1 counts
positive-going 1 V crossings at or after 3 ns, interpolated on the
WaveDiff reference grid. Pair in order, no alignment or cycle wrapping.
Drift is the change in lag divided by the number of paired periods.
Negative is early. Sparse sampling can affect threshold timing. Different
edge counts preclude a whole-waveform pass.

| Ring / reference | Spice / reference rises | First / last paired lag ps | Drift ps/cycle | Output RMS V | Mismatches / values |
|---|---:|---:|---:|---:|---:|
| FD / ng | 22 / 21 | -8.27 / -1609.76 | -80.07 | 1.303 | 157800 / 228180 |
| FD / RSpice | 22 / 22 | -9.16 / -858.08 | -40.42 | 1.241 | 71466 / 106908 |
| DD / ng | 20 / 19 | -21.54 / -1682.30 | -92.26 | 1.313 | 492753 / 565800 |
| DD / RSpice | 20 / 20 | -19.74 / -1120.73 | -57.95 | 1.344 | 57088 / 84588 |
| PD / ng | 31 / 30 | -12.84 / -973.77 | -33.14 | 1.468 | 5547 / 6229 |
| PD / RSpice | 31 / 30 | -11.33 / -977.66 | -33.32 | 1.476 | 9972 / 11134 |

#### Reproduction and limits

Local evidence in E:/Artifacts/Spice-Ring-9e93faf. The provider-only
runs used the 9e93faf CLI. The combined runs used the same release
objects relinked with the updated analysis library while the first
executable was running. CTest used the normal CMake link. SHA-256:

```text
Combined CLI 63C37E229C11673F72E07B94622A2AF484E63C36BC6B9E58992D9AE6B0E170D6
CMake CLI    8B8F28634BA88431E30F4E9CBB310A0D072A6EB28C7EE136A3A873B841FBC6D9
FD  F9A76F8A6C44FCDD3C4C4CA653A32E073A175DB3E733EDBE015BACB0F456FDF1
DD  31975C5BFCF01FBA7F389FCEFDC217362E577D7EAAF5D7F78DD8C7BDEFD28AC3
PD  68BAF5FC5C0E1510B8D6FF77416928F6D30B2FD3DD5FC33070D16A011455BF97
```

CMake release build with two jobs and ctest -j2 --output-on-failure
--timeout 1200 passed 19/19, including the existing seeded fuzz cases
(0x5EED2026 and XOR 0xA5A5A5A5). Ran spice_v2_soi_charge_tests against older and rebuilt providers,
including rejected perturbations (0xDDA067). Ran tests/SoiRingPhase.ps1
with a fresh output directory including unequal edge counts, missing
drift, malformed traces and mismatched flags. StrictDoc 0.30.4 SDReader
parsed all six files. Selected clang-cl instrumentation and llvm-cov on
the charge tests measured line / branch coverage of 86.56% / 71.67%
for the FD bridge build and 56.22% / 44.41% for analyses.cpp. No full
application, PowerShell, DD/PD bridge or upstream kernel coverage.
Two targeted scratch mutations were caught. Zeroing the captured matrix
failed four FD derivative cases. Using squared seconds directly failed
charge check 55.

## ARCH-QUAL-070 — SOI ring frequency and integration grid

The original v2 run led stock ngspice. The lead nearly disappears when
ngspice uses smaller steps. A coarse trapezoidal trajectory can accumulate
a different period over many cycles. Do not compensate with a time shift
or calibrate a device delay against a particular deck.

In ngspice source e8285746, see dctran.c, cktterr.c and the FD/DD/PD
device truncation callbacks for charge differences, order and retry rules.
RSpice 29c28a02 uses charge history in engine/transient/truncation.rs
and state_advanced_mos.rs. Both track gate, body and drain charge.
Our additional voltage predictor check resolves transitions on a much
finer grid. The explicit run option --soi-charge-lte omits only that
check. It retains all local terminal and capacitor charge limits, startup,
corners, Newton retries and rollback. This is a comparison mode, not an
exact reproduction of either simulator's controller. Keep the default
for numerical refinement. The new mode is independent of stamp reuse.

Reproduce with Measure-Dynamic.ps1 using the ARCH-QUAL-069 providers,
-Cases fd,dd,pd -Tools native,ng,peer -Extra '--autonomous-soi','--soi-charge-lte'
and separate fresh output paths for Compare-Dynamic.ps1. Set Native and
Reference to the corresponding measurement directories. PD runs both DC
and transient. Phase results cover the transient only. Original 50 ns
ring51.cir SHA256 prefixes in table order are d1210b755c14, a6454f2a8e4b,
02fad30229aa. Base 9b91d09, release CLI SHA256 4d97d0164f8f36bfb928a0fc22c275a78d49d69c7c2769a0f8a4ae7ec165f52f.
Raw local evidence is under Spice-Phase-9b91d09 in the artifact root.
Prior default measurements are from Spice-Ring-9e93faf/final-*.

WaveDiff 9fb9dfa, reference grid, no alignment, relative 1e-4,
1 uV and 1 nA. RingPhase.ps1 pairs 1 V rising crossings after 3 ns
in order. Positive drift means the candidate falls behind. All stock
comparisons still fail the sample bounds. The charge mode matches the
stock rise counts but loses one rise per ring against the refined runs.

| Ring | Default vs stock ps/cycle | Charge vs stock ps/cycle | Charge vs RSpice ps/cycle | Charge/ng/peer rises | Stock v(out) RMS V | Stock misses/values |
|---|---:|---:|---:|---|---:|---:|
| FD | -80.07 | -3.57 | +36.10 | 21/21/22 | 0.158 | 83358/228180 |
| DD | -92.26 | -21.94 | +12.44 | 19/19/20 | 0.538 | 432234/565800 |
| PD | -33.14 | +18.01 | +17.82 | 30/30/30 | 0.885 | 4592/6229 |

For separate ngspice 47+ diagnostics, add .save v(out) and use
.tran 0.2n 50n 0 2p on copies, preserving models, other commands and
the PD DC sweep. Run -n -b -r with SPICE_ASCIIRAWFILE=1. DD at 2 ps
aborted at 5.271 ns on ve#branch. Exclude that trace and use 3 ps for DD.
Project the PD transient and use the same WaveDiff --plot and RingPhase
checks on v(out). Finite refinements cannot establish exact frequency.

| Ring | Refined rows | Default/refined rises | Default drift ps/cycle | Charge drift ps/cycle |
|---|---:|---:|---:|---:|
| FD | 25014 | 22/22 | +1.45 | +77.98 |
| DD | 16685 | 20/20 | -2.39 | +68.01 |
| PD | 25014 | 31/31 | +0.10 | +51.18 |

Single observations in CPU/wall seconds. Compilation and other jobs
overlapped these runs. Different output paths, grids and host contention
preclude a like-for-like throughput claim.

| Ring | Prior default | Charge | ngspice | RSpice | Charge accepted/rejected |
|---|---:|---:|---:|---:|---:|
| FD | 87.28/140.09 | 18.61/31.74 | 4.48/5.76 | 21.59/29.03 | 3931/1537 |
| DD | 262.41/419.22 | 36.00/102.34 | 58.63/67.78 | 31.25/44.27 | 3837/1471 |
| PD | 330.02/643.59 | 58.98/242.75 | 23.20/37.10 | 46.31/97.58 | 5384/1918 |

The 6 ns FD default replay produced identical CSV SHA256 756d96cb039a
(prefix) before and after, 8.73 and 8.86 CPU seconds. This single pair
cannot rule out small performance changes. StrictDoc 0.30.4 parsed all
six requirement files. Clang-cl instrumentation of analyses.cpp with
soi_charge_tests.cpp (seed 0xDDA067) covered 56.38% of lines and 44.92%
of branches, excluding CLI and providers. Restoring the voltage check
unconditionally in a scratch mutant failed test 74.
Release CTest (-j2 --timeout 1200 --output-on-failure) passed 19/19,
including fuzz stress and public qualification. Rebuilt the strengthened
spice_v2_soi_charge_tests separately and passed with both provider builds.
CLI pairings with --adaptive, --soi-pi, --soi-retry-growth and
--soi-contact-lte each returned 4 with the expected controller conflict.

## ARCH-QUAL-071 — SOI kernel evaluation at unchanged integration settings

The FD baseline spent 140.49 of 148.11 sampled Newton milliseconds in
device evaluation. RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074
defines transient bypass tolerances, stored linearizations and refresh
rules in rspice-core-devices/src/device/mosfet/b3soi/common.rs. Its
transient/state_advanced_mos.rs maintains charge and current histories.
We retain exact local-input comparisons and the voltage estimator.
Approximate bypass could change the orbit and the accepted grid.

For the optional Windows x64 modules the builder now accepts
-Compiler clang-cl in the MSVC developer environment. MSVC remains
the default. Use distinct output directories for simultaneous builds
and live modules. Intermediate filenames distinguish compilers, but
final DLL names are shared. Use fresh output after toolchain changes.
Only the external qualification kernels and adapter are rebuilt.
The CLI, sparse solver, step controller and recording are unchanged.

Clang 23.1.6, x64 baseline, -O3, loop and SLP vectorizers enabled
(driver -###), -ffp-contract=off and -fno-math-errno. The kernels rely
on the numerical result, not errno. No fast-math or native ISA override.
The three load objects no longer import sqrt, and FD/DD no longer
import _dclass, unlike MSVC 19.44 /O2. This does not isolate each
optimization or establish SIMD execution. Do not generalize these
options to code depending on math errno.

From the repository root set the variables below to existing directories
and tools. Use a fresh writable run directory on the artifact volume,
the ngspice pin in the builder and the corpus above. Use the existing
WaveformIO and SuiteSparse runtime setup from ARCH-QUAL-069.

```powershell
foreach($dir in $run,$src,$cor,$build){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
$env:TEMP=$env:TMP=$run
$env:SPICE_V2_SOI_OSDI_DIR=$run
& ./v2/scripts/Build-SoiQualification.ps1 -Source $src -Output $run -Compiler clang-cl
$env:SOI_TEST_EXE="$build/spice_v2_soi_charge_tests.exe"
$env:SOI_TEST_SOURCE=$src
$env:SOI_TEST_ROOT=$run
$env:SOI_TEST_CORPUS=$cor
Invoke-Pester ./v2/tests/SoiProvider.Tests.ps1
& $env:SOI_TEST_EXE $run $cor --benchmark
if($LASTEXITCODE){throw 'charge tests'}
& ./v2/scripts/Measure-Dynamic.ps1 -Corpus $cor -Engine "$build/spice_v2_cli.exe" -Ngspice $ng -Rspice $rsp -TimeoutSeconds 3600 -Output "$run/rings" -Cases fd,dd,pd -Tools native,ng,peer -Extra '--autonomous-soi'
& ./v2/scripts/Compare-Dynamic.ps1 -WaveDiff $wd -Native "$run/rings" -Reference "$run/rings" -Output "$run/check" -Cases fd,dd,pd
```

The comparison deliberately returns a disagreement for the stock
waveforms. Keep all recorded extrema, RMS and unmatched edges. Repeat
the refined comparison using the saved diagnostic references described
under ARCH-QUAL-070. The --benchmark test option exercises 50,000
transient stamps per bias at four biases per family. It includes the
other elements of the small plan, rollback and scatter, excludes the
linear solve and bypass, and requires exact restoration of F, Q, G and C.

Local evidence under Spice-Eval-9d0c42c on the artifact root uses
release/ for providers, final/ for CLI results, reference/ for fresh
ngspice 47+ and RSpice runs, check-* for WaveDiff and *-verified.phase.json
for refined references. The optimized/ folder is an intermediate -O2
experiment. CLI SHA256 4d97d0164f8f36bfb928a0fc22c275a78d49d69c7c2769a0f8a4ae7ec165f52f.
The historical MSVC baseline uses the immediately preceding fine-grid
measurements in Spice-Ring-9e93faf. Single process CPU / wall seconds
include different output formats, numbers of steps and overlapping
jobs. They are observations, not controlled speed ratios.

| Ring | Historical MSVC | Clang | ngspice | RSpice | Accepted / rejected |
|---|---:|---:|---:|---:|---:|
| FD | 87.28 / 140.09 | 75.77 / 143.16 | 5.06 / 16.56 | 24.11 / 118.66 | 20911 / 8505 |
| DD | 262.41 / 419.22 | 228.50 / 343.49 | 68.80 / 108.83 | 36.55 / 82.95 | 44118 / 17764 |
| PD | 330.02 / 643.59 | 251.00 / 332.65 | 30.02 / 59.25 | 44.78 / 74.72 | 49446 / 19825 |

The three final recordings were byte-identical to the MSVC baseline
(SHA256 prefixes ed0811f0de0c, 62f6cd4327cd, baa86fc9cba1). PD ran
both analyses. Its RAW recording and phase check cover the transient.
WaveDiff 9fb9dfa used the same unaligned reference grid and limits as
ARCH-QUAL-070. Drift in ps/cycle is unchanged. Positive means later.

| Ring | Stock ngspice | RSpice | Refined ngspice | Native/refined rises | Stock misses / values |
|---|---:|---:|---:|---:|---:|
| FD | -80.07 | -40.42 | +1.45 | 22/22 | 157800/228180 |
| DD | -92.26 | -57.95 | -2.39 | 20/20 | 492753/565800 |
| PD | -33.14 | -33.32 | +0.10 | 31/31 | 5547/6229 |

No stock waveform pass. The earlier 2 ps DD reference aborted, so
the refined DD comparison uses 3 ps as before. The final FD and DD
profiles still attribute 82.83/96.47 and 377.19/407.53 sampled Newton
milliseconds to devices. PD multi-analysis RAW lacks this profile.

After the full runs, six alternating pairs of --benchmark invocations
gave these median wall ns/evaluation (mean of four biases per run).

| Ring model | MSVC | Clang |
|---|---:|---:|
| FD | 1956 | 1977 |
| DD | 2792 | 2623 |
| PD | 2200 | 2259 |

The earlier concurrent six-nanosecond FD replays also varied (three
runs per compiler, median 7.91 vs 8.19 CPU seconds). The lower full-run
CPU totals do not establish a uniform compiler speedup. Keep both
paths and retest on the target host before choosing a default.

CTest -j1 passed 19/19 including malformed and fuzz stress. Pester
5.7.1 passed 2/2, covering 70/79 builder commands, without branch data.
The first outer wrapper mistook redirected output for a missing result.
The saved Pester report records zero failures. The benchmark executable
rejects an invalid option with exit 2. Both providers passed charge,
rollback and derivative tests (seed 0xDDA067). LLVM instrumentation of
the FD adapter measured 86.56% line and 71.67% branch coverage. A
scratch mutant replacing the captured dynamic matrix with zeros failed
all four FD biases. No coverage measurement for the vendor code, the
benchmark harness, other adapters or the complete CLI. StrictDoc 0.30.4
parsed all six documents.

## ARCH-QUAL-072 — ordered parallel SOI trials

Use the existing C++20 thread and semaphore facilities. Build the
qualification modules again with Build-SoiQualification.ps1. The private
SPICE_PARALLEL_INSTANCE_V1 export requires independent instance data,
thread-local active pointers and failure contexts, no shared writable
load state and no limiting state. The generated FD and DD source copies
localize the NaN diagnostic latch. Do not attach the export to a kernel
built without this change. It is a trusted declaration, not a sandbox.

Pass --parallel-soi to run for one transient with at least two eligible
devices. An accompanying DC sweep is serial. Prediction, checkpointing,
unmarked modules and mixed unsupported OSDI models are rejected.
Serial remains the default. A plan is used by one caller and its device
list must remain immutable after binding. A single helper evaluates the
second half of the SOI instances into private buffers after serial warmup.
The caller stamps the prefix, joins the helper and publishes the suffix
in circuit order. This preserves the order of floating-point additions,
including shared nodes. The JSON parallel_soi_passes counter records
split evaluations, including retries. No integration thresholds change.

Reproduce from the ARCH-QUAL-071 setup with a fresh directory per
measurement. Use the same CLI and modules for both modes. Keep the
provider directory on SPICE_V2_SOI_OSDI_DIR.

```powershell
foreach($dir in $run,$cor,$build,$env:SPICE_V2_SOI_OSDI_DIR){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
& "$build/spice_v2_soi_charge_tests.exe" $env:SPICE_V2_SOI_OSDI_DIR $cor --parallel
if($LASTEXITCODE){throw 'parallel SOI regression'}
foreach($k in 'fd','dd','pd'){
    $modes=if($k -eq 'dd'){'parallel','serial'}else{'serial','parallel'}
    foreach($mode in $modes){
        $flags=@('--autonomous-soi')
        if($mode -eq 'parallel'){$flags+='--parallel-soi'}
        & ./v2/scripts/Measure-Dynamic.ps1 -Corpus $cor -Engine "$build/spice_v2_cli.exe" -Ngspice $ng -Rspice $rsp -Output "$run/$mode-$k" -Cases $k -Tools native -TimeoutSeconds 3600 -Extra $flags
    }
    $ext=if($k -eq 'pd'){'raw'}else{'arrow'}
    $files=foreach($mode in 'serial','parallel'){
        $dir="$run/$mode-$k"
        if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
        (Get-FileHash -LiteralPath "$dir/$k-native.$ext").Hash
    }
    if($files[0] -ne $files[1]){throw "Changed waveform on $k"}
}
```

Evidence in Spice-Parallel-c632299 on the local artifact volume. Release
CLI SHA256 12cfa1b01b3a61317987af68dafa0521f90f843e9084c80317f38dfb4e12f38a,
Clang 23.1.6 modules FD cc5b500c82a6, DD 8383d33a70aa, PD 6607697d5697
(SHA256 prefixes). Same pinned deck hashes, analysis commands and
integration settings as ARCH-QUAL-071. Compare-Dynamic.ps1 uses the
retained ngspice and RSpice reference files from that run. Comparisons
are unshifted. Reference simulators were not retimed.

Single runs on a shared Windows host. FD and DD overlapped compilation
or other verification. Treat elapsed and process CPU seconds separately.
The measurements do not isolate synchronization from system contention.

| Ring | Serial wall / CPU s | Parallel wall / CPU s | Split passes | Steps / retries | Bypasses |
|---|---:|---:|---:|---:|---:|
| FD | 165.97 / 73.64 | 262.00 / 61.69 | 156083 | 20911 / 8505 | 2334818 |
| DD | 472.52 / 229.28 | 598.81 / 195.58 | 324136 | 44118 / 17764 | 4901299 |
| PD | 569.97 / 286.14 | 881.13 / 265.59 | 385690 | 49446 / 19825 | 5195952 |

The last pair includes DC and transient. Its 171 MB transient RAW
export took several minutes during the parallel run. No isolated timing
of that export was collected. Do not infer a kernel speedup from CPU
totals. The extra synchronization is frequent and no wall-time win was
observed. Keep this path experimental and disabled by default.

Serial, parallel and ARCH-QUAL-071 SHA256 hashes matched on each full
recording, including the time axis. Steps, retries and bypass counts
matched within each pair. WaveDiff against stock ngspice / RSpice
again measured drift in ps/cycle of -80.07 / -40.42 (FD), -92.26 /
-57.95 (DD) and -33.14 / -33.32 (PD). All six still fail waveform
bounds. The refined references were not rerun.

Release CTest -j1 passed 19/19. The --parallel provider test exercised
three shared devices per family, repeat solves, rejection, helper-only
NaN input and successful rollback/replay. Existing randomized checks
use seed 0xDDA067. Unmarked provider, prediction and checkpoint CLI
probes returned usage error 2. A scratch mutant dropping deferred
matrix publication failed check 81. Clang-cl coverage of osdi_loader.cpp
with this test was 56.23% lines and 43.55% branches. Other files and
thread interleavings were not measured. No race sanitizer or general
plugin safety claim. StrictDoc 0.30.4 parsed all six V2 documents.

## ARCH-QUAL-073 — active SOI matrices and initial work scheduling

Rebuild the ARCH-QUAL-072 modules and CLI together for measurement.
The ABI is unchanged. The qualification bridge still reserves space for
the maximum diagnostic dimension but indexes the active square at
stride n+1, including ground. SMPmakeElt checks both indices against
that stride. Clear the entire square before each new matrix, including
the second half of a fused transient load. Duplicated or grounded pins
still map to the original local rows. Real and imaginary values stay
adjacent. Active storage is 400, 576 or 784 bytes for n=4, 5 or 6.

SoiStamp.h batches independent G+rate*C minus G values in row order and
divides by the original 1e12 /s. Use existing SSE2 on x64 and a scalar
tail, preserving signed zero and avoiding an approximate reciprocal.
Clang 23.1.6 produced scalar division in the first plain-loop trial.
The final FD, DD and PD modules each contain DIVPD in dumpbin /disasm.
No claim of vectorizing the nonlinear transistor equations.

With --parallel-soi --autonomous-soi the caller handles iteration zero
after serial warmup. Every instance still checks all its own inputs.
The other split passes, matrix publication and rollback retain the
ARCH-QUAL-072 protocol. JSON counters report soi_initial_passes and
soi_initial_hits for caller-only passes. Every 256th split starting at
the first samples soi_split_ns (dispatch through join) and soi_join_ns
(time inside the caller wait). Both are sums over soi_split_samples,
excluding subsequent ordered publication. A wait includes outstanding
helper work and descheduling. It is not pure synchronization overhead.

Repeat ARCH-QUAL-072 using the same FD, DD and PD deck hashes and flags.
Local root Spice-Batch-dc0e19b, release CLI SHA256
e8ff99709dbc074239eadb623f610f1d7943f9301ba0820c1272777878eaf489,
Clang module prefixes a68313892573, bd7f7c7ddaa8 and 712bb478e2d6.
The earlier dc0e19b CLI SHA256 prefix 12cfa1b01b3a and its modules
remain separate. Full runs used serial then parallel for FD and PD,
the reverse order for DD. Times are elapsed / CPU seconds.

| Ring | Serial | Parallel | Local passes / hits | Split passes | Join / sampled split ms |
|---|---:|---:|---:|---:|---:|
| FD | 30.51 / 28.42 | 19.28 / 28.59 | 29415 / 2195550 | 126668 | 6.87 / 52.02 |
| DD | 80.27 / 79.61 | 60.36 / 88.31 | 61881 / 4632285 | 262255 | 13.42 / 148.77 |
| PD | 166.80 / 131.58 | 252.23 / 199.28 | 69270 / 5191725 | 316420 | 92.76 / 369.27 |

All six SHA256 recordings match the corresponding ARCH-QUAL-072
baseline. Step and bypass counts also match. PD executed both DC
and transient but only its transient RAW was compared. Single timings
under variable machine load cannot isolate changes to the kernel.
Keep serial as the default. The initial packed-layout experiment
failed test 55 because the dynamic capture still cleared old row
addresses. All four matrix clearing sites now use clear_stamp().

Additional full runs used the prior binary with its matching providers
and --parallel-soi, then Measure-Dynamic.ps1 -Tools ng,peer. Run
Compare-Dynamic.ps1 per case with the new parallel directory and the
fresh reference directory. Times below are elapsed / CPU seconds.

| Ring | Previous parallel | ngspice 47+ | RSpice | WaveDiff drift vs ng / peer (ps/cycle) |
|---|---:|---:|---:|---:|
| FD | 54.98 / 49.73 | 12.10 / 4.69 | 33.95 / 21.80 | -80.07 / -40.42 |
| DD | 213.52 / 184.22 | 105.14 / 61.56 | 111.19 / 30.92 | -92.26 / -57.95 |
| PD | 1004.74 / 234.48 | 109.89 / 26.86 | 122.26 / 42.89 | -33.14 / -33.32 |

The previous PD run spent several minutes exporting the 171 MB RAW,
and verification overlapped parts of this later measurement series.
All three previous recordings were byte-identical too. WaveDiff used
the same signals, reference grid and thresholds as ARCH-QUAL-071.
All six stock comparisons still fail, with unchanged phase, counts and
RMS. Refined references were not rerun.

A separate 6 ns FD comparison rotated the previous engine/providers,
previous engine with packed providers, and new engine/providers across
three rounds. Median elapsed / CPU seconds were 18.20 / 6.00,
25.83 / 6.41 and 21.12 / 6.38. The CSV files matched exactly.
The trial did not establish a repeatable SIMD speedup. Avoid using
these measurements as a basis for automatic dispatch.

Release CTest -j2 passed 19/19, including fuzz stress. Provider
--parallel passed with randomized replay seed 0xDDA067 and batch
seed 0xB3A073. Dimension 0 through 48 checks compare each result
bitwise to scalar arithmetic with guard elements and unaligned starts.
Removing the odd tail failed check 86 and removing local dispatch
failed 87. Clang-cl line / branch coverage in the targeted tests was
57.01% / 43.94% for osdi_loader.cpp and 100% / 100% for SoiStamp.h.
Separately instrumenting the FD module gave 85.95% / 69.83% for
SoiQualification.c and 92.31% / 75% for the in-module header. No CLI,
upstream kernel, non-SSE2 platform or thread schedule coverage.
StrictDoc 0.30.4 parsed all six documents.

## ARCH-QUAL-074 — PD transient streaming after a source sweep

The PD ring runs a single-axis source sweep followed by a transient.
Explicit --arrow now records the transient only. JSON reports both
analyses in order, including the sweep count but no DC sample values.
The same shape accepts --profile-transient. Mixed --waveform still
fails the CSV single-analysis check and a plain mixed JSON request
does not create an implicit recording. All other streaming restrictions
remain in force. No integration, device, bypass or timestep changes.

Repeat ARCH-QUAL-073 with its serial provider setup and fresh output
directories under an existing artifact parent. Set $refs to the matching
ng and peer Measure-Dynamic output. The two stock comparison commands
are expected to report disagreement. Run each independently.

~~~powershell
foreach ($path in $cor,$run,$refs) {
    if (!(Test-Path -LiteralPath $path -PathType Container)) { throw $path }
}
& ./v2/tests/ArrowStreaming.ps1 -Engine $exe -Provider $env:SPICE_WAVEFORMIO -Bridge $bridge -Output $run -ExpectedDelivery leased -ExpectPipeline
foreach ($mode in 'arrow','raw') {
    & ./v2/scripts/Measure-Dynamic.ps1 -Corpus $cor -Engine $exe -Ngspice $ng -Rspice $rsp -TimeoutSeconds 3600 -Output "$run/$mode" -Cases pd -Tools native -Extra '--autonomous-soi' -PdRaw:($mode -eq 'raw')
}
& $wd --spice "$run/arrow/pd-native.arrow" "$run/raw/pd-native.raw" --reference-grid --reference-signals --endpoint-ulp --rel 1e-4 --volts 1e-6 --amps 1e-9 --threads 2 --json
& ./v2/scripts/Compare-Dynamic.ps1 -WaveDiff $wd -Native "$run/arrow" -Reference $refs -Output "$run/check-arrow" -Cases pd
& ./v2/scripts/Compare-Dynamic.ps1 -WaveDiff $wd -Native "$run/raw" -Reference $refs -Output "$run/check-raw" -Cases pd
~~~

Windows x64 MSVC Release /O2 from beeae60 plus this change.
RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074, bsim3soipd/ring51.cir.
SHA256 identifiers for the local run Spice-PD-beeae60

~~~text
deck       02FAD30229AA1CD78BF9E02F758C21C28A9C566006F476C94B4712DCA7E8462B
CLI        9F66E7B4FA98998E76A2698B4C46AA651C9064C4BFA063481827E67BF74DE11E
WaveDiff   69627CCA34F5BD6EC7498BF302A83E4EAF0E45EF18C8E65682034EDAFDB99440
writer     160A97EA8A78732201A7E03FA6B8F4418637FFF0894F2B7B75875C1874C53168
Arrow      009413AE4D2029913F77AABD6399CBD962CB81A4CF04AD849D98F4BDE672AAF5
prior RAW  BAA86FC9CBA1CA6B4D066504FA0F3CE655D20D353B76B85DC5D1ADC7CBC176F7
~~~

Arrow delivered 49,447 rows in nine leased batches with zero buffer
waits, 1.006 s finish and 0.191 s reported file time. In 70 sampled
attempts of 69,271, device evaluation consumed 633.24 of 734.11 ms
and the linear solver 86.68 ms. These are sampled wall times, not
whole-run CPU attribution. The transient needed 316,420 Newton
iterations and factorizations. Both runs completed 201 DC points,
49,446 accepted steps and 19,825 rejected steps. Fresh RAW matched
the prior RAW hash exactly.

| Format | Bytes | Wall seconds | CPU seconds |
| --- | ---: | ---: | ---: |
| Arrow | 73,303,234 | 625.16 | 260.67 |
| ASCII RAW | 171,272,294 | 1357.49 | 280.22 |

One sequential pair on a busy machine, with verification overlapping
parts of both runs. RAW output grew from 16.4 to 103.4 MB over about
316 seconds with only 3.5 additional CPU seconds. Arrow reduced elapsed
time by 54% here. This is an I/O-sensitive result, not a solver speedup.

WaveDiff compared all 184 signals against the ARCH-QUAL-073 RAW.
At the above tolerances 0/9,098,248 values differed. Exact-grid mode
rejected the one-ULP endpoint difference. With the reference grid and
endpoint correction a diagnostic at 1e-13 relative and 1e-20 absolute
flagged 1,079,051 interpolated values (maximum 7.06e-12 V). An independent
row check via spice-wave csv at round-trip precision matched all
9,147,695 fields including time after rounding each field to RAW's
15 significant digits (invariant G15), without interpolation.

Reused the ARCH-QUAL-073 stock ngspice and RSpice recordings for the
same deck hash. The unshifted v(out) comparisons still fail at
5,547/6,229 and 9,972/11,134 respectively, with 31 versus 30 rising
edges and drift of -33.13563 and -33.32182 ps/cycle. No new agreement,
no refined reference rerun and no comparison of DC sample values.

Release CTest -j2 passed 19/19 including fuzz stress. ArrowStreaming
verified byte-identical 40,001-sample RC files with and without a
three-point sweep. Invalid prefixes, missing source and step exhaustion
failed without publishing. A targeted mutation admitting any two-command
prefix was killed. Clang-cl instrumented main.cpp with this script
covered 23.72% lines and 26.55% branches. No provider or script coverage
measurement or new randomized campaign. Four negative benchmark checks
rejected a stale RAW without Arrow, incorrect sweep count, inconsistent
writer rows and ambiguous flags. StrictDoc 0.30.4 parsed all six files.

## ARCH-QUAL-075 — SOI matrix storage by descriptor

RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074 separates the
device-specific terminal charge and transient companion work (see
rspice-core-devices/src/device/mosfet/b3soi/dd.rs and dd/eval.rs).
Our pinned ngspice kernel needs stable matrix element addresses for
its setup and load callbacks. Retain the existing OSDI allocation
and move both Jacobian pointer tables, G, C and the complex stamp
into a descriptor-sized tail. The normal layout covers six electrical
nodes and the stamp also covers ground. Diagnostics retain 48 plus
ground. Rebind local pointers before setup on first use or relocation.
Rebuild all three qualification modules together. No solver, model
equation, precision, ordering or grid changes.

Windows x64 clang-cl /O2 -O3 -ffp-contract=off -fno-math-errno,
ngspice e8285746c73a8229cf922487c8ccfcf6bea61bce. Use the MSVC
environment and artifact paths from ARCH-QUAL-073 and 074, with
a fresh existing output directory $run. From 9846e9d plus this change:

~~~powershell
foreach ($path in $src,$build,$run,$cor,$refs) {
    if (!(Test-Path -LiteralPath $path -PathType Container)) { throw $path }
}
& ./v2/scripts/Build-SoiQualification.ps1 -Source $src -Output $run -Compiler clang-cl
cmake --build $build -j2 --target spice_v2_soi_charge_tests
$test = "$build/spice_v2_soi_charge_tests.exe"
& $test $run --layout
& $test $run $cor --parallel
& $test $run $cor --benchmark
$env:SPICE_V2_SOI_OSDI_DIR = $run
& ./v2/scripts/Measure-Dynamic.ps1 -Corpus $cor -Engine $exe -Ngspice $ng -Rspice $rsp -TimeoutSeconds 2400 -Output "$run/run" -Cases fd,dd,pd -Tools native -Extra '--autonomous-soi'
foreach ($case in 'fd','dd','pd') {
    & ./v2/scripts/Compare-Dynamic.ps1 -WaveDiff $wd -Native "$run/run" -Reference $refs -Output "$run/check-$case" -Cases $case
}
~~~

Run each comparison independently since all stock references still
disagree. Reused ARCH-QUAL-073 ngspice and RSpice recordings with
matching deck hashes. The following are unshifted v(out) drifts in
ps/cycle. Native elapsed / CPU seconds are single runs under variable
contention, including concurrent tests. Different outputs and machine
load preclude inferring relative throughput from historical timings.

| Family | Ordinary bytes | Diagnostic bytes | Rows | Seconds | ngspice | RSpice |
|---|---:|---:|---:|---:|---:|---:|
| FD | 34344 | 144552 | 20912 | 172.00 / 65.80 | -80.07 | -40.42 |
| DD | 34472 | 144680 | 44119 | 429.03 / 208.66 | -92.26 | -57.95 |
| PD | 34000 | 144208 | 49447 | 496.50 / 254.98 | -33.14 | -33.32 |

Each ordinary allocation saved 110,168 bytes versus the previous
provider, while each diagnostic gained 40 bytes. These are advertised
instance sizes, not process memory measurements. All three Arrow
files matched the prior serial hashes (FD/DD ARCH-QUAL-073, PD
ARCH-QUAL-074). All six WaveDiff failures remain. No DC value or
refined-reference comparison. Local artifacts Spice-Compact-9846e9d,
provider SHA256:

~~~text
FD B8B525CD8297EDC5329FBA981CEEAE1989F1C35B386CD9B1BDCAAD3ED0AE93CB
DD A0ACE7CD9E4A4D8D4C717751E27FEB5498452EF4EBBD1934BEFB99E3038AC353
PD 28FA80998DB0DCD535B6C3E160E9643F1944F7DC612111F6DA43B680EBA3A4CE
~~~

Separate 3 ns diagnostics changed only the stop time, with local
copies of both model cards and lib.h. Same CLI and flags, old/new/new/old
providers from ARCH-QUAL-073 and this run. Identical Arrow hashes per
family. Mean CPU seconds old to new were FD 2.77 to 2.55, DD 7.69 to
7.38 and PD 7.25 to 7.02. In contrast, --benchmark over four biases
and three rounds (old/new/new/old/old/new, 50,000 loads per bias)
gave median elapsed microseconds/load FD 9.72 to 10.61, DD 20.48 to
16.19 and PD 13.20 to 15.34. Timing variance and small sample counts
do not establish a general speedup.

CTest -j2 passed 19/19 including fuzz stress. The layout check covered
13 descriptors and rejected the previous uniform allocation (91).
Aliasing the FD reactive pointer table with the resistive one failed
check 92. Parallel charge checks passed with seeds 0xDDA067 and
0xB3A073. LLVM coverage for SoiQualification.c with only FD instrumented
was 86.73% lines and 70.83% branches. No upstream kernel, DD, PD, test
harness or other-platform coverage measured. StrictDoc 0.30.4 parsed
all six requirements files.

## ARCH-QUAL-076 — geometry and narrow-width exponentials

RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074 computes the DD
body coefficient from just dvbd0, dvbd1, leff and litl in
rspice-core-devices/src/device/mosfet/b3soi/dd/eval.rs. The pinned
FD/DD C kernels use the same inputs. Compute it after kernel setup
and temperature processing and retain it in the instance frame.
Reinitializing or relocating an instance rebuilds it. Retain the
original two exp calls and their operation order. Leave the voltage
factor and derivatives inside the trial. PD has no such substitution.

Both narrow-width branches in each family retain their threshold
checks and derivative code. The generated local copy uses 1.0 only
when the computed exp argument equals positive or negative zero.
Do not infer a zero argument from model settings alone. Other
arguments still call exp, including tiny nonzero arguments. The
builder checks the pinned input tree and substitution counts.
No model file, timestep rule, tolerance or solver change.

Windows x64 8e19bda plus this change, same ngspice pin and clang-cl
flags as ARCH-QUAL-075. Artifacts Spice-Exp-8e19bda. Repeat its build,
parallel and native measurement commands, set $refs to a fresh child
of $run, and generate references before running comparisons:

~~~powershell
if (!(Test-Path -LiteralPath $run -PathType Container)) { throw $run }
& ./v2/tests/SoiQualification.ps1 -Corpus $cor -Engine $exe -Provider $run -Ngspice $ng -Output $run
& ./v2/scripts/Measure-Dynamic.ps1 -Corpus $cor -Engine $exe -Ngspice $ng -Rspice $rsp -TimeoutSeconds 2400 -Output $refs -Cases fd,dd,pd -Tools ng,peer
~~~

One 50 ns original-deck run per tool. Wall / process CPU seconds
under contention with concurrent jobs. The tools use their own
adaptive grids and export different signals and formats. No isolated
solver speed claim. Last columns show unshifted v(out) drift in ps/cycle.

| Ring | Native | ngspice | RSpice | vs ngspice | vs RSpice |
|---|---:|---:|---:|---:|---:|
| FD | 198.54 / 66.16 | 24.41 / 4.95 | 117.63 / 22.75 | -80.07 | -40.42 |
| DD | 515.69 / 202.80 | 139.82 / 63.59 | 157.01 / 32.58 | -92.26 | -57.95 |
| PD | 613.07 / 246.48 | 51.36 / 24.94 | 148.71 / 45.73 | -33.14 | -33.32 |

All native Arrow files matched the ARCH-QUAL-075 files byte for byte
(20,912 / 44,119 / 49,447 samples). WaveDiff on the reference grid
at 1e-4 relative, 1e-6 V and 1e-9 A still failed all six comparisons.
No refined comparison or PD DC value qualification. In the shorter
ARCH-QUAL-075 diagnostics, old/new/new/old with providers from
8e19bda and this change, all 12 outputs matched. Mean process CPU
seconds changed from 2.758 to 2.742 FD, 7.617 to 7.109 DD and
7.320 to 7.188 PD. Two measurements per version are insufficient
to establish a general improvement.

Provider SHA256

~~~text
FD CEB3F38CBF97B47D4D87F603F151AE0D2DA4D8FFD6E35065D21A017851A2076B
DD 1BDF0A5389E4D2C1EB6B2590BCB8F45ACC37BD5D2446B847CCDBCF4713B10E30
PD 4B00F580C98E397978DBEF5BC598AF91592B63352F5C5FD4786E9573B13863CE
~~~

Release CTest -j2 passed 19/19 including fuzz stress. Parallel
charge tests passed with seeds 0xDDA067 and 0xB3A073. The first
focused run failed to record three transient fixtures without an
Arrow provider. The suite now explicitly requests its CSV format.
All 12 ngspice comparisons passed (47,277 values), along with nine
invalid inputs and the DD ramp completion check. The three new
fixtures use DVT0W=0.15, DVT1W=10000, W=5 um and L=0.3 um.
Forcing both FD width exponentials to unity failed 14/112 values
against ngspice on width-fd.cir. LLVM targeted parallel test coverage
was 86.97% line / 71.25% branch in SoiQualification.c and 67.88% /
40.21% in the generated FD load. No DD/PD or PowerShell coverage
measured. StrictDoc 0.30.4 parsed all six requirement documents.

## ARCH-QUAL-077 — accepted-history SOI Newton starts

ngspice e8285746c73a8229cf922487c8ccfcf6bea61bce provides NIpred
in src/maths/ni/nipred.c and a conditional predictor call in
src/spicelib/analysis/dctran.c. NIiter checks device convergence and
updates, and the B3SOI load kernels have device-local bypass checks.
RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074 seeds the full
solution, including branch currents, when predict_solution returns
a value in crates/rspice-core/src/engine/transient.rs. These are
source observations, not a claim that either binary enabled every path.

Enable --soi-warm-start explicitly. It implies --autonomous-soi and
its exact-bypass and final-stamp reuse requirements. It only supports
an otherwise streamable stateless B3SOI trap transient, optionally with
a preceding source sweep. The ordinary solver remains the default.
Do not combine with tangent device prediction. The C++ caller sets
soi_warm_start, autonomous_soi, bypass_soi_devices and reuse_soi_stamps.

Use the existing quadratic LTE prediction as an initial guess after two
accepted intervals since restart. Seed all unknowns, preserving the
previous voltage on nodes changing by at most lte_abstol to allow exact
device hits. Do not overwrite x_pred. A breakpoint landing, BE restart,
growth above 2x, nonfinite prediction or node change above 0.25 V
disables this optimization. On solver failure roll back and retry from
the previous accepted state before the normal timestep cut. Neither
trial is accepted without the original residual, update, linear error
and integration checks. The accepted grid can change.

With --profile-transient, profile.osdi_calls counts actual descriptor
eval callbacks during Newton including line searches and rejected
trials, excluding startup and post-solve publication. The helper
partition uses a private counter reduced at join. Iteration totals
now include failed transient attempts. warm_starts and warm_fallbacks
are attempts, not accepted steps.

### Reproduction and results

MSVC Release /O2, 2ee9d6d plus this change, original 50 ns rings,
ARCH-QUAL-076 modules and WaveformIO. Use the environment above
and a fresh existing output parent. Local evidence Spice-Newton-2ee9d6d.
Run comparisons independently since all stock comparisons fail.

~~~powershell
foreach ($path in $run,$cor,$build,$env:SPICE_V2_SOI_OSDI_DIR) {
    if (!(Test-Path -LiteralPath $path -PathType Container)) { throw $path }
}
cmake --build $build -j3
ctest --test-dir $build -j2 --timeout 1800 --output-on-failure
& "$build/spice_v2_soi_charge_tests.exe" $env:SPICE_V2_SOI_OSDI_DIR $cor --parallel
$p = @{Corpus=$cor; Engine=$exe; Ngspice=$ng; Rspice=$rsp; Cases=@('fd','dd','pd'); TimeoutSeconds=3600}
& ./v2/scripts/Measure-Dynamic.ps1 @p -Output "$run/reference" -Tools ng,peer
& ./v2/scripts/Measure-Dynamic.ps1 @p -Output "$run/base" -Tools native -Extra '--autonomous-soi'
& ./v2/scripts/Measure-Dynamic.ps1 @p -Output "$run/warm" -Tools native -Extra '--soi-warm-start'
foreach ($tag in 'base','warm') {
    foreach ($case in 'fd','dd','pd') {
        & ./v2/scripts/Compare-Dynamic.ps1 -WaveDiff $wd -Native "$run/$tag" -Reference "$run/reference" -Output "$run/$tag-$case-check" -Cases $case
    }
}
~~~

Same CLI SHA256 3DB8165F2EAD7C23922A2A27FA2632178F1D153990D534C69228988BC0CEFA61
for both policies. Original deck hashes checked by Compare-Dynamic.
Timed processes overlapped each other and verification on a busy host.
One pair per case. Different tool grids and recording formats. Treat
wall / process CPU seconds as observations, not isolated speed ratios.

| Ring | Baseline | Warm | ngspice | RSpice |
|---|---:|---:|---:|---:|
| FD | 250.51 / 67.31 | 179.72 / 56.42 | 17.93 / 4.44 | 85.57 / 20.70 |
| DD | 600.49 / 222.70 | 580.74 / 194.22 | 136.34 / 56.58 | 144.40 / 31.70 |
| PD | 820.63 / 276.52 | 720.18 / 230.50 | 65.84 / 25.00 | 142.18 / 43.83 |

Baseline to warm results, including the initial sample in rows.

| Ring | Newton iterations | Device calls | Rows | Rejections |
|---|---:|---:|---:|---:|
| FD | 126668 → 103331 | 14054002 → 12282469 | 20912 → 20889 | 8505 → 8144 |
| DD | 261279 → 213585 | 29133086 → 25647818 | 44119 → 44179 | 17764 → 17909 |
| PD | 316420 → 245891 | 35301603 → 29673322 | 49447 → 49400 | 19825 → 19780 |

WaveDiff, unshifted v(out) drift in ps/cycle on each reference grid,
1e-4 relative, 1e-6 V and 1e-9 A. Negative drift means the candidate
runs faster. No new agreement. No refined-reference or DC value
comparison. Crossing counts refer to the paired rising edges.

| Ring | ngspice | RSpice | Paired ng / RSpice |
|---|---:|---:|---:|
| FD | -80.075 → -80.119 | -40.425 → -40.467 | 21 / 22 |
| DD | -92.264 → -92.276 | -57.947 → -57.958 | 19 / 20 |
| PD | -33.13563 → -33.13579 | -33.32182 → -33.32199 | 30 / 30 |

Parallel charge tests (seeds 0xDDA067 and 0xB3A073) verified serial
versus split replay with both Newton starting policies, including exact calls,
bypass hits, iteration counts, rejections and all recorded values.
Disabling warm starts in an instrumented copy failed check 81. CLI
rejected non-SOI, tangent prediction, adaptive, BE and DC-only cases
without publishing JSON or Arrow. Targeted LLVM line / branch coverage
was 56.87% / 47.72% in analyses.cpp, 53.16% / 35.26% in newton.cpp
and 57.13% / 45.39% in osdi_loader.cpp. No CLI or provider coverage
measurement. StrictDoc 0.30.4 parsed the six requirements documents.
Release CTest passed 19/19 including fuzz stress. The original rings
used 25,919 / 61,016 / 68,657 warm starts and no failed-seed fallback.
That recovery branch remains unverified. The six phase discrepancies
all grew slightly, by less than 0.044 ps/cycle. This is opt-in only.

### ARCH-QUAL-078 — SOI retry attribution and geometric growth damping

On 055b30d plus this change, profile the three original 50 ns ring51
decks from RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074. PD also
executed its 201-point DC sweep. The phase measurements below cover
the transient only. Use the marked OSDI modules from ARCH-QUAL-076.

#### Why the grids differ

ngspice (src/spicelib/analysis/cktterr.c and dctran.c) and RSpice
(crates/rspice-core/src/engine/transient/truncation.rs and the advanced
MOS state code) use device charge history for truncation control. The
V2 SOI path also compares converged node voltages with the predictor.
Every one of the 45,833 baseline rejections would have passed the
charge test. The voltage check accounts for all these retries, not
necessarily every difference in accepted intervals. Stock output rows
include the initial point and do not reveal the other solvers' retry
counts. DD already emitted fewer points than stock ngspice. Charge-only
stepping lost cycles in ARCH-QUAL-070.

The new opt-in --soi-recovery takes the geometric mean of the accepted
interval and any larger next proposal on ordinary trap steps. It does
not change LTE thresholds, reduce a corner restart, publish a rejected
state or override a tighter interval. Count adjustments in soi_recovery_caps.
The profile records charge_retries when charge alone would reject and
voltage_only_retries for remaining LTE rejections outside contact mode.
Other failures are not attributed to voltage. A one-shot geometric cap
after failure fired only five times on FD and increased attempts by 365.
An additional 10% cut on voltage retries also increased total attempts
on all three 3 ns screening runs. Neither variant shipped.

| Ring | Stock rows ng / RSpice | Accepted before → damped | Rejected | Attempts | Newton iterations | OSDI callbacks |
|---|---:|---:|---:|---:|---:|---:|
| FD | 19015 / 8909 | 20888 → 22102 | 8144 → 4749 | 29032 → 26851 | 103331 → 93623 | 12282469 → 11031578 |
| DD | 47150 / 7049 | 44178 → 46707 | 17909 → 13446 | 62087 → 60153 | 213585 → 202287 | 25647818 → 24101471 |
| PD | 6229 / 11134 | 49399 → 52214 | 19780 → 14136 | 69179 → 66350 | 245891 → 232522 | 29673322 → 27776133 |

Across these decks the accepted grid grew 5.73%, retries fell 29.46%
and total attempts fell 4.33%. Keep the default unchanged. Fewer solves
did not yield a uniformly more accurate or smaller accepted grid.

#### Unshifted WaveDiff phase

Drift in ps/cycle from first to last paired rising 1 V crossing of
v(out) after 3 ns. Positive means the candidate loses time. No alignment.
Candidate rises stayed at 22, 20 and 31. Stock ngspice had 21, 19 and 30,
RSpice had 22, 20 and 30. Every completed refined reference had the
candidate rise count. All strict waveform comparisons still disagree.

| Ring | Stock ngspice | Stock RSpice | Prior refined ngspice | Additional 1 ps ngspice |
|---|---:|---:|---:|---:|
| FD | -80.119 → -80.534 | -40.467 → -40.873 | +1.411 → +1.001 | +2.578 → +2.165 |
| DD | -92.276 → -92.604 | -57.958 → -58.232 | -2.399 → -2.674 | aborted |
| PD | -33.136 → -33.317 | -33.322 → -33.502 | +0.096 → -0.084 | +8.681 → +8.502 |

Use prior 2 ps FD and PD, 3 ps DD references from ARCH-QUAL-070.
Unshifted output RMS voltage changed from 0.13508 to 0.09860,
0.20456 to 0.21984 and 0.09860 to 0.12286 respectively. PD drift
improved slightly while RMS worsened. In additional diagnostics change
only TMAX of the saved refined decks, extract the transient plot from
PD's multi-plot ASCII RAW, and exclude incomplete runs. DD at 1, 1.5
and 2.5 ps stopped near 5.27 ns on ve#branch, as did the earlier
2 ps experiment. No DD improvement or converged reference is established.

#### Reproduction and checks

Run v2/scripts/Measure-Dynamic.ps1 with -Corpus, -Engine, -Ngspice,
-Rspice and fresh -Output paths, -Cases fd,dd,pd -Tools ng,peer.
Repeat with -Tools native -Extra @('--soi-warm-start') and again
adding '--soi-recovery' to that array. The script supplies --btf-amd-order,
--reuse-soi-stamps, --profile-transient and Arrow output. Use
Compare-Dynamic.ps1 -WaveDiff $wd -Native $native -Reference $reference
-Output $fresh -Cases fd,dd,pd for stock. For refined comparisons use
wavediff --spice candidate.arrow reference.raw --reference-grid
--reference-signals --endpoint-ulp --rel 1e-4 --volts 1e-6 --amps 1e-9
--threads 2 with --json and separately --plot 'v(out)' followed by
Measure-RingPhase from RingPhase.ps1.

Windows MSVC Release, cmake --build $build -j2, ctest --test-dir $build
-j2 --timeout 3000 --output-on-failure passed 19/19 including fuzz stress.
spice_v2_soi_charge_tests $modules $corpus --parallel passed including
seeds 0xB3A073 and 0xDDA067, deterministic grids, corners and invalid
controls. Clang-cl coverage of analyses.cpp from that test alone was
637/1111 lines (57.34%) and 483/994 branches (48.59%). No CLI coverage
measurement. Replacing the geometric update with a no-op while still
counting it failed test 94. One targeted mutation, no broad campaign.
StrictDoc 0.30.4 read all six requirement documents.

#### Timing and provenance

Single process runs, seconds of CPU (wall in parentheses). Native final
pairs ran sequentially, baseline then damped. All six release Arrow
hashes matched the recordings used for WaveDiff. Reference runs overlapped
other work. Output formats differ (native Arrow, reference ASCII RAW),
so elapsed times are not isolated solver comparisons. FD baseline also
overlapped the tail of CTest. No general speedup claim.

| Ring | V2 baseline | V2 damped | ngspice 47+ | RSpice |
|---|---:|---:|---:|---:|
| FD | 68.56 (104.01) | 57.88 (89.17) | 5.20 (26.47) | 24.33 (215.40) |
| DD | 201.30 (324.36) | 195.80 (359.44) | 64.48 (205.98) | 36.86 (267.55) |
| PD | 249.52 (393.64) | 208.06 (380.24) | 29.50 (74.88) | 53.30 (196.23) |

Local E:/Artifacts/Spice-Step-055b30d contains reference, base, smooth,
release-{base,smooth}-{fd,dd,pd}, per-run times.csv with arguments and
SHA-256 hashes, *-check, *-fine.phase.json, one, finaltests.log and
clean.coverage. Binary SHA-256 values follow.

- CLI BADC15069E77E60787D4198921E7B12331D543540E4CC64E0070DB0CCDC3BA8F
- WaveDiff 69627CCA34F5BD6EC7498BF302A83E4EAF0E45EF18C8E65682034EDAFDB99440
- ngspice 12BC57018AA5142D28065704D09BC6B06DA2A3886F7864CA042ED4824CCF910F
- RSpice C9C6AFF58144E68C09283AAF9770610F03BCC8B37670A4A1B1414C7340B34A6B

### ARCH-QUAL-079 — unequal-step SOI voltage error (9b37ed8 plus this change)

The optional --soi-recovery now replaces ARCH-QUAL-078's geometric damping.
It remains experimental. The no-option run reproduced the three prior
baseline Arrow SHA-256 hashes exactly. Keep the previous default because
DD has a small remaining drift regression and the strict comparisons fail.

The old quadratic predictor assumed exact past voltages. For accepted
trap intervals b, a and trial h, endpoint quadrature of a quadratic
derivative A t² + B t + C gives a residual A h (h+a)(h+b)/2 and an
integration error A h³/6. Their ratio agrees with the old scale at
equal intervals. Use it after two uninterrupted trap intervals. This
is a local estimate for the nonlinear DAE, not an exact error bound.
On a sign reversal, subtract half the smaller magnitude of the last
accepted error rescaled by (h/a)³ and the current error. This heuristic
may change acceptance. It cannot discount more than half the present
defect. Do not rescale the charge estimator or alter tolerances.
An accepted BE step or corner invalidates history. Never publish a rejected
trial. Limit ordinary proposed growth to 1.5x, counting actual caps only.

#### Original 50 ns ring51 runs

Use ARCH-QUAL-078's Measure-Dynamic and Compare-Dynamic commands,
modules, pinned corpus and reference executables. Baseline includes
--soi-warm-start, candidate adds --soi-recovery. PD retained 201 DC points.
Counts exclude the initial sample. Times are CPU seconds (wall seconds).
Single observations with overlapping work and different export formats.
FD took longer despite fewer steps. Do not infer a repeatable speedup.

| Ring | Accepted default → candidate | Rejected | Newton iterations | OSDI evaluations |
|---|---:|---:|---:|---:|
| FD | 20888 → 20419 | 8144 → 6815 | 103331 → 101681 | 12282469 → 11956754 |
| DD | 44178 → 42859 | 17909 → 17606 | 213585 → 209658 | 25647818 → 25298856 |
| PD | 49399 → 48676 | 19780 → 18564 | 245891 → 239966 | 29673322 → 28894049 |

| Ring | Default | Candidate | ngspice 47+ | RSpice |
|---|---:|---:|---:|---:|
| FD | 39.59 (43.64) | 53.56 (66.54) | 4.97 (17.15) | 23.61 (84.79) |
| DD | 148.47 (179.02) | 125.27 (141.56) | 68.59 (158.77) | 37.08 (68.48) |
| PD | 180.09 (245.41) | 173.39 (208.90) | 28.61 (35.95) | 48.28 (76.03) |

Total accepted 114465 → 111954, attempted 160298 → 154939.
Compared with the prior geometric option (121023 accepted, 153354
attempted), the new option accepted fewer but attempted more steps.

#### WaveDiff

Same unshifted 1 V rising crossings after 3 ns, no alignment, reference
grid, 1e-4 relative, 1e-6 V and 1e-9 A absolute. Signed drift in ps/cycle.
The refined v(out) files are the same saved references as ARCH-QUAL-078.
All refined rise counts matched (22, 20, 31). Stock ngspice counts
were 21, 19, 30 and RSpice counts were 22, 20, 30. No stock pass.

| Ring | Refined default → old recovery → new | Refined RMS V default → new | Stock ng / RSpice new | 1 ps ng default → new |
|---|---:|---:|---:|---:|
| FD (2 ps) | +1.41107 → +1.00127 → +1.36558 | 0.13508 → 0.13250 | -80.166 / -40.511 | +2.57807 → +2.53149 |
| DD (3 ps) | -2.39940 → -2.67444 → -2.42951 | 0.20456 → 0.20633 | -92.311 / -57.989 | unavailable |
| PD (2 ps) | +0.09628 → -0.08360 → +0.09316 | 0.09860 → 0.10016 | -33.137 / -33.324 | +8.68144 → +8.67833 |

DD accumulated 0.57 ps more absolute drift than default across 19
cycles. Its 1 ps ngspice reference previously aborted. No claim of
lossless phase. Screening used these same decks, so this is not held-out
validation. Restricting growth only on a controlling reversal improved DD
to -2.360 but worsened PD to +0.117. The two-interval growth limit gave
-2.465 on DD. Exclude the scratch history run that saw a mutated header
(use span2 for the corrected trial) and the interrupted cautious trial.

#### Verification

MSVC Release CLI SHA-256
A5BF641F440D2A91C0484B11BB0CC9AE24233A03B97AC9A987ED094F0241FB66.
Local E:/Artifacts/Spice-Estimator-9b37ed8 holds baseline, final,
reference and times.csv files with arguments and input hashes, final-*-check,
final-*-fine.phase.json, final-one-*, finaltests.log, finalboth.log and
clean.coverage. CMake build -j3 and CTest -j2 --timeout 3000 passed 19/19
including fuzz stress and public qualification. Parallel SOI tests passed,
including 1024 randomized interval triples (0xB3A079), seeds 0xB3A073
and 0xDDA067, replay, invalid modes and corners. Clang-cl instrumentation
of this test measured 9/9 lines and 2/2 branches in soi_voltage_lte.hpp,
655/1129 lines and 517/1028 branches in analyses.cpp. No CLI coverage.
Two targeted mutations (wrong scale denominator and omitted reversal
discount) each failed with exit 98. No broad mutation run. StrictDoc
0.30.4 parsed the six requirement documents.

### ARCH-QUAL-080 — SOI device cost at fixed integration settings

Windows x64, 3a9be92 plus the provider changes below. On this branch
the rings use optional qualification-only builds of the pinned ngspice
device kernels, not the Rust solver or an external ngspice transient.
Inspected RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074 under
crates/rspice-core-devices/src/device/mosfet/b3soi/{fd,dd,pd}/eval.rs.
RSpice's evaluator consumes sized parameters and bias and can compute
charge with the operating point. Its FD and DD paths factor out work
for inactive self-heating. V2 already evaluates the ordinary bias once
and replays the stamp without charge to separate G and C.

The builder now compiles a second load entry from each checked source.
Only the private single-instance transient path can select it, with
self-heating inactive, debug zero, no kernel bypass, MODETRAN plus
MODEINITFLOAT and the fixed 1e12 /s derivative probe. This rate is
independent of the integration grid. The generated copy folds those
conditions, retaining NaN checks, bias derivatives and both stamp
passes. Other calls still use the general entry. Source pin, clean
inputs and replacement counts guard the transformation. No kernel
sources or binaries are redistributed.

In the pinned layouts the mutable device outputs precede pParam.
Restore that prefix, leave setup-only pointers and Given bits bound,
and clear the 25 declared state slots instead of the 128-slot capacity.
Require the kernel's allocated state count to agree. Full restoration
and general loading remain available with -GenericLoad.

#### Where the evaluation time went

Single-thread diagnostics on 3 ns prefixes of the same decks, no timing
code in the shipped provider. Sample every 127th evaluation with fenced
RDTSC around setjmp, preparation, kernel entry to the xpart charge
branch, charge to the first capture, second stamp to the next capture
and export through capacitance extraction. Below are cumulative mean
timestamp-counter ticks from the last 512-sample reporting boundary.
Omit intervals at or above 30000 ticks to limit scheduler interruptions.
These are approximate section costs including probe overhead, not
CPU cycles or the basis for whole-run performance claims. The debug
load path does not always execute both captures. Local instrumented
sources and logs are in detail, optimizedDetail and *Detail-*.err.

| Ring | Preparation before → after | Bias | Charge + first stamp | Stamp replay | Export |
|---|---:|---:|---:|---:|---:|
| FD | 3458 → 2326 | 4543 → 3918 | 1978 → 1989 | 932 → 855 | 580 → 559 |
| DD | 4099 → 2943 | 6100 → 5497 | 3246 → 3050 | 1170 → 1091 | 760 → 775 |
| PD | 4087 → 2895 | 6359 → 5867 | 2335 → 2525 | 1186 → 1033 | 830 → 782 |

Preparation and bias fell in all three. PD charge plus first stamp rose
8%. Separate unpaired timings varied widely with machine load. The
paired test alternates order for 64 pairs of 512 evaluations at each
bias on one thread, including rollback but excluding allocation and
linear solves. Median specialized / freshly built generic time ratios
at 0.8, 1, 1.2 and 1.4 V follow. Many quartile ranges cross unity.

| FD | DD | PD |
|---:|---:|---:|
| 0.893 | 0.897 | 0.849 |
| 0.890 | 0.927 | 0.880 |
| 0.895 | 0.967 | 0.876 |
| 0.908 | 0.877 | 0.872 |

#### Replay

Use the paths and environment in ARCH-QUAL-076, with fresh E: output
directories for the two builds. The comparison CLI is unchanged.
Use clang-cl 23.1.6 with -O3, -ffp-contract=off and -fno-math-errno.
No added ISA flags or verified SIMD speedup. In a developer shell:

~~~powershell
foreach ($dir in $src,$cor,$build,$special,$generic) {
    if (!(Test-Path -LiteralPath $dir -PathType Container)) { throw $dir }
}
& ./v2/scripts/Build-SoiQualification.ps1 -Source $src -Output $special -Compiler clang-cl
& ./v2/scripts/Build-SoiQualification.ps1 -Source $src -Output $generic -Compiler clang-cl -GenericLoad
cmake --build $build -j2 --target spice_v2_soi_charge_tests
$test = "$build/spice_v2_soi_charge_tests.exe"
& $test $special $cor --against $generic
& $test $special $cor --benchmark-against $generic
& $test $special $cor --parallel
& $test $special --layout
~~~

Repeat ARCH-QUAL-078's Measure-Dynamic commands using -Extra
@('--soi-warm-start') for both providers, changing only
SPICE_V2_SOI_OSDI_DIR. Use BTF/AMD, stamp reuse and Arrow. No
--soi-recovery. Use Compare-Dynamic and Measure-RingPhase as there.
Baseline here is the actual ARCH-QUAL-076 build. Raw files including
command lines and hashes remain under E:/Artifacts/Spice-Eval-3a9be92,
old-*, new-*, reference, diff-*, *-fine.*, generic-test.log and paired.log.
CLI SHA-256 A5BF641F440D2A91C0484B11BB0CC9AE24233A03B97AC9A987ED094F0241FB66.
Specialized module SHA-256:

- FD 0DDFF85BA59D5B1F054F82FCE7AAABAE4EBA7E203624D95D19336EF74E16F31B
- DD B064734776164F9E43186D8DC1264625D19204F9B9FF2F4013B549199E0F59A3
- PD 9242C9FA3E69A6ECBE1B17F84D2C906DF7480D7954B10E140E77081DDAF33AB6

#### Full 50 ns original decks

Process CPU seconds (wall seconds), including output. Run order FD
old/new, DD new/old, PD old/new. Reference tools used their own grids
and ASCII RAW. Machine contention varied and runs overlapped other work.
Compare providers within a deck, not isolated solver throughput.

| Ring | Before | Specialized | ngspice 47+ | RSpice |
|---|---:|---:|---:|---:|
| FD | 48.80 (68.51) | 55.88 (81.25) | 4.80 (16.93) | 23.06 (113.59) |
| DD | 184.53 (445.96) | 170.19 (330.42) | 59.86 (145.24) | 32.81 (140.79) |
| PD | 219.19 (416.34) | 202.20 (277.82) | 25.36 (99.16) | 41.83 (84.17) |

Repeat FD in reverse order gave specialized 52.55 (86.23), before
60.72 (75.26). FD CPU inconclusive, elapsed worse both times. DD
and PD each used about 7.8% less CPU in one pair. No parity claim.

WaveDiff reference-grid thresholds 1e-4 relative, 1e-6 V and 1e-9 A
absolute with endpoint ULP handling. No phase alignment. All transient
Arrow SHA-256s were identical before and after including FD repeats.
PD also completed its 201-point DC sweep, not separately value-qualified.
Unshifted rising 1 V crossing drift in ps/cycle after 3 ns follows.
Use saved 2 ps FD/PD and 3 ps DD v(out) references from ARCH-QUAL-078.

| Ring | Samples | Newton OSDI calls | Stock ng | Stock RSpice | Refined ng | Refined rises |
|---|---:|---:|---:|---:|---:|---:|
| FD | 20889 | 12282469 | -80.119 | -40.467 | +1.411 | 22/22 |
| DD | 44179 | 25647818 | -92.276 | -57.958 | -2.399 | 20/20 |
| PD | 49400 | 29673322 | -33.136 | -33.322 | +0.096 | 31/31 |

Unchanged phase does not imply agreement. All six stock comparisons
failed (FD 157792/228180 ng, 71473/106908 peer, DD 492780/565800 and
57081/84588, PD 5547/6229 and 9972/11134). Refined pointwise checks
also fail.

#### Verification

Release CTest -j2 passed 19/19 including fuzz stress. Layout, parallel
replay and same-directory rejection (99) passed. 1536 differential
samples (seed 0xB3A080, 128 per bias including zero and reverse drain)
matched current, charge and both Jacobian arrays exactly. Changing
the specialized FD probe rate to 1e10 was caught on FD sample zero
(exit 101). One deliberate mutation, no broad campaign. Run
v2/tests/SoiQualification.ps1 as in ARCH-QUAL-076. All 12 focused
ngspice fixtures agreed on 47277 values, plus nine invalid inputs
and DD ramp completion. StrictDoc 0.30.4 parsed all six documents.

LLVM source coverage on the FD provider with --against measured
353/405 lines and 180/258 branches in SoiQualification.c, 1829/2858
lines and 230/605 branches in the specialized FD load. The separate
--benchmark-against test executable run covered 667/822 lines and
404/770 branches of soi_charge_tests.cpp. No DD/PD module, PowerShell,
Linux or MSVC C-provider coverage. See coverage/report.txt,
testcov/coverage.txt, mutant/test.log, suite.log and ct.log.

### ARCH-QUAL-081 — native terminal matrices

Base f2d9e58, same source pins, host, equation compiler settings, ring
inputs, saved refined references and WaveDiff options as ARCH-QUAL-080.
Rebuild the three qualification providers with clang-cl 23.1.6. The host
executable and timestep controls are unchanged. Local evidence is under
E:/Artifacts/Spice-Native-f2d9e58 (reference and final subdirectories).
The RSpice DD eval.rs operating point and optional charge result separate
physics from stamping. Here the equivalent optimization boundary is the
provider's local complex matrix. The native helpers specialize its stride
and active span, preserve the sequential G*v minus RHS reduction and
recover C before exporting charge. No upstream equation changes.

Rebuild spice_v2_soi_charge_tests and run it with candidate directory,
corpus and --benchmark-against followed by the f2d9e58 provider directory.
Windows QueryThreadCycleTime counts scheduled thread cycles. Each of
three runs on affinity mask 4 took 64 alternating pairs of 512 evaluations
per bias. Median of the 12 per-family median cycle ratios (four biases
per run), with range, from final/affinity{1,2,3}.log:

| Family | Candidate / previous | Range |
|---|---:|---:|
| FD | 1.0013 | 0.9848–1.0226 |
| DD | 0.9475 | 0.9163–0.9774 |
| PD | 0.9937 | 0.9657–1.0114 |

Only DD consistently improved in those repeats. Unpinned runs varied
even in sign. Wall-clock quartiles were wide under contention. Cycle
ratios describe isolated device evaluation including rollback.

All 1536 randomized stamps (0xB3A080) matched the previous provider.
Also compared F, Q, G and C at every sample on five six-node DD contact
trajectories (gate, contact, reversed, mixed and loaded). Same-directory
control rejected with exit 99. A deliberate FD finish_square rate change
from 1e12 to 1e10 failed at sample zero (101). No broad mutation run.
LLVM FD bridge coverage 375/438 lines and 192/280 branches, paired
test source 708/868 lines and 429/814 branches (coverage/report.txt
and finalcov/coverage.txt). DD and PD provider coverage, Linux and
MSVC-built C modules were unmeasured. StrictDoc 0.30.4 read all six
documents.

Release CTest -j2 passed 19/19. Repeated --parallel after extending
the contact checks. SoiQualification.ps1 agreed on all 47277 values
across 12 focused ngspice fixtures. Initial exploratory comparison
started before DD was built (exit 53), then repeated with all modules.

Full original ring51.cir runs via Measure-Dynamic.ps1 with --soi-warm-start.
Seconds below are CPU / wall, with prior CPU from ARCH-QUAL-080. These
are single runs with overlapping jobs and different output formats.
PD took 5.2% more CPU than before. No general end-to-end gain established.

| Ring | Prior CPU | Candidate | ngspice | RSpice |
|---|---:|---:|---:|---:|
| FD | 55.88 | 49.11 / 133.90 | 4.42 / 7.94 | 22.59 / 50.05 |
| DD | 170.19 | 166.59 / 441.37 | 62.48 / 134.75 | 34.97 / 105.26 |
| PD | 202.20 | 212.81 / 622.74 | 28.47 / 70.81 | 47.98 / 126.01 |

All three transient Arrow hashes matched the previous recordings.
WaveDiff (Compare-Dynamic.ps1 and saved refined v(out) grids) reproduced
the ARCH-QUAL-080 phase table and stock mismatch counts exactly. Refined
drift FD +1.411, DD -2.399 and PD +0.096 ps/cycle. All stock and refined
pointwise comparisons still disagree. No PD DC value comparison.

### ARCH-QUAL-082 — profile-guided isothermal loads (opt-in)

On Windows x64 use the same pinned ngspice tree, CMake Release test
binary and RSpice corpus as ARCH-QUAL-081. From an x64 developer shell
with clang-cl and llvm-profdata from the same LLVM installation, set
$src, $cor, $test and $out to absolute paths (fresh empty output on E:).
Run from the repository root:

```powershell
foreach ($dir in $src,$cor,$out,'v2/scripts') {
    if (!(Test-Path -LiteralPath $dir -PathType Container)) { throw $dir }
}
if (!(Test-Path -LiteralPath $test -PathType Leaf)) { throw $test }
& ./v2/scripts/Build-ProfiledSoi.ps1 -Source $src -Corpus $cor -ChargeTest $test -Output $out
$provider = Join-Path $out 'provider'
$control = Join-Path $out 'control'
foreach ($dir in $provider,$control) {
    if (!(Test-Path -LiteralPath $dir -PathType Container)) { throw $dir }
}
& $test $provider $cor --benchmark-against $control
if ($LASTEXITCODE) { throw 'Stamp verification failed' }
$env:SPICE_V2_SOI_OSDI_DIR = $provider
```

Use the provider only after the script reports verification. Keep
control, training, provider, counters and logs local. The ordinary
Build-SoiQualification path needs no training and remains the default.

RSpice 29c28a0 uses bias-dependent branches in b3soi/dd/eval.rs and
per-function release optimization without whole-program LTO (Cargo.toml).
Here Clang 23.1.6 IR instrumentation targets the private isothermal
load and bridge, with no new equation approximation, CPU ISA or solver
policy. Only the charge test executable supplies training data. Keep
the simulator and differential benchmark out of the profile. The
candidate uses the original generic load objects for other modes.

Local evidence under Spice-Bias-43dbad5 on E: (exploratory all-family
run at root, selective build in verified). Base 43dbad5. Three runs
of --benchmark-against on affinity mask 4, 64 alternating pairs of
512 evaluations per bias, four biases. Median of 12 per-family median
scheduled cycle ratios vs control and range (affinity1.log through
affinity3.log). First trial compared with the existing provider.
The selective build uses its own fresh control.

| Family | All-family PGO | Selective | Selective range |
|---|---:|---:|---:|
| FD | 0.9235 | 0.9517 | 0.9390–0.9771 |
| DD | 1.0806 | 0.9901 | 0.9525–1.0238 |
| PD | 0.9458 | 0.9542 | 0.9281–0.9745 |

DD regressed in all 12 exploratory comparisons. Its selective binary
is byte-identical to control, so that row estimates measurement noise.
No promise of transfer to other hardware or model distributions.

All 1536 random stamps (0xB3A080), five six-node DD drive trajectories
and the 12 focused ngspice fixtures (47277 values) agreed. Pester 5.7.1
passed 2/2 using SOI_TEST_SOURCE, SOI_TEST_CORPUS, SOI_TEST_EXE and
SOI_TEST_ROOT with v2/tests/ProfiledSoi.Tests.ps1. Pester XML reported
48/48 executable lines, 67/75 commands, no branch data. One deliberate
silent return for a missing ChargeTest was detected. No broad mutation
campaign, new native coverage instrumentation or Linux qualification.
StrictDoc 0.30.4 read all six v2 requirements documents.

Release CTest -j2 passed 19/19 including public qualification. Original
ring51 decks, Measure-Dynamic.ps1 -Extra @('--soi-warm-start'), same
binaries as ARCH-QUAL-081. CPU / elapsed seconds. The processes overlapped
under heavy contention. Output formats differ. These single runs cannot
resolve a few percent of speedup (even unchanged DD varied by 2.7%).

| Ring | Prior CPU | Selective | ngspice | RSpice |
|---|---:|---:|---:|---:|
| FD | 49.11 | 47.84 / 179.31 | 5.03 / 19.45 | 24.95 / 155.74 |
| DD | 166.59 | 162.16 / 687.22 | 67.28 / 194.55 | 36.36 / 290.81 |
| PD | 212.81 | 205.36 / 814.30 | 28.23 / 128.32 | 45.95 / 191.10 |

Each transient Arrow SHA-256 matched ARCH-QUAL-081. Compare-Dynamic.ps1
and the saved refined ngspice grids reproduced the ARCH-QUAL-080 WaveDiff
table and all six stock mismatch counts exactly. Refined phase drift
+1.411 / -2.399 / +0.096 ps per cycle (FD/DD/PD), all 22/20/31 rises
paired. Strict pointwise disagreement remains on all three rings, both
stock and refined. No separate PD DC value check. See verified/reference,
verified/new-*, verified/diff-* and verified/*-fine.phase.json.

### ARCH-QUAL-083 — exact response reuse after rollback

Base bb5ca91, MSVC Release, same selective provider from ARCH-QUAL-082
for both executables. Local evidence under E:/Artifacts/Spice-Retry-bb5ca91.
The RSpice 29c28a0 B3SOI common.rs exposes transient bypass tolerances.
For the existing autonomous path we require exactly matching local
voltage bits, including the sign of zero. There is no tolerance window.

The OSDI loader keeps one committed [x,F,Q,G,C] vector per participating
instance. Storage costs 3d + 2j doubles for local dimension d including
ground and j Jacobian entries. The vector is sized outside noexcept
commit. A rejected load can overwrite every ordinary scratch buffer.
After explicit rollback, only iteration zero advancing from accepted
time can use the snapshot. Reuse requires unchanged temperature, no
prediction, a stateless noise-free replayable provider and a successful
unlimited committed evaluation. Restoring values in place keeps the
bound Jacobian pointers valid. No timestep or tolerance changes.

Reproduction from the same x64 environment as ARCH-QUAL-082:

- cmake --build $build -j2 and ctest --test-dir $build -j2 --timeout 3000
  --output-on-failure (19/19 including public qualification and fuzz tests).
- spice_v2_soi_charge_tests.exe $provider $cor --parallel and --against
  $control passed. The latter checked 1536 randomized stamps (0xB3A080).
  Rollback seed 0xDDA067 exercises 16 rejected perturbations at each of
  12 device/bias pairs. Tests also cover earlier time, signed zero and
  history reset. Rebuilding without SPICE_REPLAYABLE_SCRATCH_V1 exercised
  the fallback on all families (unmarked/result.log).
- StrictDoc SDReader 0.30.4 parsed all six documents. clang-cl LLVM
  source coverage, --parallel only, measured 641/1101 lines and 366/764
  branches of osdi_loader.cpp, 686/892 lines and 423/844 branches of
  soi_charge_tests.cpp. See finalcov/coverage.txt. Comparing against the
  rejected bias instead of the committed key failed test 49 (finalmut).
  No broad mutation run, provider coverage or Linux checks.
- Measure-Dynamic.ps1 with --soi-warm-start and the original three
  ring51.cir inputs. Old CLI SHA-256 A5BF641F440D2A91C0484B11BB0CC9AE24233A03B97AC9A987ED094F0241FB66,
  new 19E4EB9DD6524A86FAA841960F3AAF998D6AF80F2482FBB4F650B78B936EAB0F.
  See old-*, new-* and reference times.csv for tool and deck hashes.

Four alternating pairs on logical processor mask 4 using separate 3 ns
diagnostic prefixes gave median old/new CPU seconds FD 1.016/0.945,
DD 2.750/2.383 and PD 3.719/3.352. All eight files per prefix shared
one Arrow hash. These shorter runs include startup and are separate
from the original deck comparisons.

Full 50 ns runs. CPU / elapsed seconds. Each reduction in descriptor
calls equals the increase in exact hits. Iterations, accepted steps,
retries and all transient Arrow bytes matched. Process times varied
with overlapping workloads and output formats. The callback counts
are more reproducible than the single-run speed differences.

| Ring | Old calls | New calls | Old | New | ngspice | RSpice |
|---|---:|---:|---:|---:|---:|---:|
| FD | 12282469 | 11731897 | 37.00 / 45.74 | 25.34 / 27.13 | 3.19 / 3.57 | 14.63 / 16.71 |
| DD | 25647818 | 24341223 | 133.08 / 169.61 | 80.47 / 83.18 | 55.98 / 64.98 | 32.03 / 48.99 |
| PD | 29673322 | 28291329 | 74.48 / 75.52 | 70.88 / 71.93 | 26.06 / 33.64 | 44.08 / 62.13 |

Compare-Dynamic.ps1 and the unchanged refined ngspice references
reproduced the ARCH-QUAL-080 WaveDiff mismatch counts and phase table.
Unshifted refined v(out) drift was +1.411, -2.399 and +0.096 ps/cycle
respectively, pairing 22/22, 20/20 and 31/31 rises. All stock and
refined pointwise comparisons still fail. No PD DC value comparison.

### ARCH-QUAL-084 — certify an evaluated SOI iterate (experimental)

Base d628c25, same optional ARCH-QUAL-082 provider for both runs.
The solver ordinarily applies the last small Newton correction and
evaluates all devices again. With --soi-certify it may instead return
the point already evaluated during the preceding accepted line-search
probe. Both the physical scaled residual (<= 1) and a newly solved,
unscaled correction (<= 0.01 in existing update units) must pass there.
The 1% bound is a conservative experimental choice. Check linear
backward error and voltage limiting before this decision. Never apply
the unevaluated correction. Keep F, Q and both Jacobians at the returned
point. This can change the integration grid.

The option implies autonomous SOI, exact bypass and converged stamp reuse.
The same restrictions apply (stateless B3SOI trapezoidal transients,
no adaptive mode or device predictions). The C++ caller enables
soi_certify in addition to autonomous_soi, bypass_soi_devices and
reuse_soi_stamps. Only the direct stage can use it. The JSON field
certified_iterates includes subsequently rejected attempts. Each hit
saves a probe and still costs a linear solve. RSpice 29c28a0 checks
device convergence by family in circuit/nonlinear.rs. This implementation
uses the existing DAE residual and correction tests at the same bias.

Reproduce with Measure-Dynamic.ps1 using the ARCH-QUAL-083 inputs.
Use -Extra @('--soi-warm-start') for the control and add '--soi-certify'
to the array for the candidate. CLI SHA-256
C3A1556E73D59E663158ED9519138B9F1772520EB1C0DEE9D8249BB153A5C00D.
Evidence under E:/Artifacts/Spice-Newton-d628c25, including per-run
times.csv, old-*, new-*, diff-* and reference directories. Compare
each case with Compare-Dynamic.ps1. Keep the original unaligned
reference grids and the same saved refined v(out) references as
ARCH-QUAL-080, relative 1e-4, absolute 1e-6 V and 1e-9 A.

#### Checks

- Release spice_v2_soi_charge_tests --parallel compared serial and
  ordered execution with both starting policies and certification on/off.
  Includes seeds 0xDDA067, 0xB3A073 and 0xB3A079. Disabling certification
  in a scratch build failed check 81. No broad mutant campaign.
- SoiQualification.ps1 agreed on 47277 values in 12 ordinary fixtures.
  Repeated the three charge-*.cir fixtures with Run-OriginalCorpus.ps1
  -LegacyCsv -SolverOptions @('--soi-warm-start','--soi-certify')
  and Compare-OriginalCorpus.ps1. All 4420 values agreed with ngspice.
  No output was published for five invalid CLI combinations (operating
  point only, RC, prediction, adaptive, backward Euler).
- StrictDoc 0.30.4 parsed six documents. Targeted clang-cl LLVM coverage
  from --parallel (cov2/coverage.txt) measured lines / branches
  54.24% / 39.25% in newton.cpp, 58.13% / 50.58% in analyses.cpp and
  77.11% / 50.23% in soi_charge_tests.cpp. No CLI, provider or Linux
  coverage measurement.
- Release cmake --build and ctest --test-dir $build -j2 passed 19/19
  including fuzz stress and public qualification.

#### Original 50 ns ring51 results

Control to candidate using the same executable. Each control Arrow hash
matched d628c25. Each candidate grid changed. PD also ran its original
DC sweep, without a separate DC value comparison.

| Ring | Newton iterations | Device callbacks | Probes skipped | Accepted | Rejected |
|---|---:|---:|---:|---:|---:|
| FD | 103331 → 101316 | 11731897 → 9998725 | 14459 | 20888 → 20853 | 8144 → 7242 |
| DD | 213585 → 210518 | 24341223 → 19679720 | 40963 | 44178 → 44187 | 17909 → 17842 |
| PD | 245891 → 246745 | 28291329 → 23553722 | 45977 | 49399 → 49394 | 19780 → 19748 |

Process CPU / elapsed seconds. Single overlapping runs under contention,
different recording formats and grids. The 14.6% aggregate CPU reduction
is a measurement on these decks, not an isolated speed guarantee.

| Ring | Control | Candidate | ngspice | RSpice |
|---|---:|---:|---:|---:|
| FD | 44.48 / 108.49 | 38.89 / 105.20 | 5.64 / 22.88 | 24.17 / 67.69 |
| DD | 145.20 / 412.78 | 123.61 / 383.61 | 66.34 / 156.85 | 36.56 / 256.86 |
| PD | 188.48 / 448.87 | 160.44 / 415.11 | 26.53 / 81.30 | 46.03 / 177.10 |

WaveDiff unshifted v(out) drift in ps/cycle after 3 ns. All refined
rise counts matched. FD and PD absolute drift increased slightly against
both stock simulators. Stock ngspice has one fewer rise on each ring,
RSpice one fewer on PD. All pointwise comparisons still fail.

| Ring | Refined control → candidate | Refined rises | Refined RMS V | Stock ng / peer | Stock misses ng / peer |
|---|---:|---:|---:|---:|---:|
| FD | +1.41107 → +1.26336 | 22/22 | 0.12435 | -80.282 / -40.612 | 157802/228180, 71502/106908 |
| DD | -2.39940 → -2.38743 | 20/20 | 0.20421 | -92.264 / -57.946 | 492770/565800, 57081/84588 |
| PD | +0.09628 → +0.09564 | 31/31 | 0.09855 | -33.137 / -33.323 | 5547/6229, 9972/11134 |

### ARCH-QUAL-085 — smoothing accepted voltage limits (experimental)

Base 25d4b79, same provider, references and original ring51 decks as
ARCH-QUAL-084. Its 44832 rejections were all voltage-only. As discussed
in ARCH-QUAL-078, the reference tools use charge truncation and have
different grids. The candidate retains the voltage check and the full
charge test. It changes only the next proposal after an accepted step.

Use --soi-filter for streamable trapezoidal SOI transients, or set
TransientOptions::soi_filter. Do not combine with adaptive stepping,
PI, other growth controls, recovery, charge-only or contact LTE.
The default remains off. At each accepted trap interval h with a
voltage estimate, save the voltage proposal in seconds, capped at 2h.
On a rising limit, cap growth by the geometric mean of this limit and
the preceding accepted voltage limit. Never lower the proposal below
h unless a tighter controller already did so. Do not feed the filtered
value back as an error measurement. Clear on BE, a corner or missing
estimate. Rejected trials do not update this state. JSON field
soi_filtered_steps counts actual reductions, not avoided retries.

Run Measure-Dynamic.ps1 -Extra @('--soi-warm-start','--soi-certify')
for the control and append '--soi-filter' for the candidate. Use the
ARCH-QUAL-082 provider directory for both. Run Compare-Dynamic.ps1
separately by case and the same unaligned WaveDiff refined v(out)
comparison as ARCH-QUAL-080 (relative 1e-4, absolute 1e-6 V, 1e-9 A).
Local evidence under E:/Artifacts/Spice-Filter-25d4b79 includes each
times.csv with input hashes and commands, diff-*, new-*-fine.json,
reference, certified, parallel.log, suite.log and ct.log.

#### Verification

- Release spice_v2_soi_charge_tests --parallel passed. Includes 1024
  time-scaling, bound and reset checks using seed 0xB3A079 plus exact
  replay and corner checks on each family. Replacing the stored estimate
  with zero failed check 112. No broad mutation campaign.
- The ordinary SoiQualification.ps1 suite agreed on 47277 values
  across 12 fixtures. Run-OriginalCorpus.ps1 -LegacyCsv -SolverOptions
  @('--soi-warm-start','--soi-certify','--soi-filter') on charge-*.cir
  plus Compare-OriginalCorpus.ps1 agreed on 4420 values. Each fixture
  counted 18 filtered proposals. The CLI rejected OP-only, RC, PI,
  adaptive and BE cases without publishing JSON or Arrow.
- StrictDoc 0.30.4 parsed all six v2 requirements documents. Targeted
  clang-cl LLVM coverage from --parallel (cov2/coverage.txt), lines /
  branches, measured 13/13 and 8/8 for soi_voltage_lte.hpp, 58.53% /
  51.23% for analyses.cpp and 77.77% / 50.44% for soi_charge_tests.cpp.
  No CLI, provider or Linux coverage measurement.
- Release CMake build and CTest -j2 passed 19/19 including public
  qualification and fuzz stress. CLI SHA-256
  DECB78FC57BDC8229EA4E41863651C70C33677AA2EB99C15A0F9562BBC301B0D.

#### Original 50 ns ring51 results

Both policies used the same executable. Each control Arrow hash matched
25d4b79. PD also ran the DC sweep without a separate DC value comparison.

| Ring | Accepted | Rejected | Newton iterations | Device calls | Filtered |
|---|---:|---:|---:|---:|---:|
| FD | 20853 → 21538 | 7242 → 6225 | 101316 → 101717 | 9998725 → 9965429 | 12678 |
| DD | 44187 → 45827 | 17842 → 15123 | 210518 → 206045 | 19679720 → 19203686 | 25244 |
| PD | 49394 → 51141 | 19748 → 16162 | 246745 → 236509 | 23553722 → 22479174 | 29063 |

The filter avoided 7322 rejected trials but added 4072 accepted steps.
Total attempts fell from 159266 to 156016. Device calls fell 2.98%.
CPU / elapsed seconds below are single overlapping measurements with
different tool grids and recording formats. The aggregate CPU change
from 323.06 to 316.38 seconds is too small for a general speed claim.

| Ring | Control | Filter | ngspice | RSpice |
|---|---:|---:|---:|---:|
| FD | 40.02 / 112.63 | 39.78 / 114.48 | 5.14 / 22.54 | 24.08 / 70.32 |
| DD | 124.00 / 404.29 | 121.36 / 396.71 | 68.53 / 193.49 | 34.59 / 245.83 |
| PD | 159.05 / 371.25 | 155.23 / 413.73 | 27.44 / 76.85 | 45.59 / 160.47 |

WaveDiff unshifted output drift in ps/cycle, 1 V rises after 3 ns.
All refined edges paired (22, 20, 31). No strict pointwise agreement.
The near-zero PD endpoint drift coexists with greater waveform error.
DD drift and RMS both worsened. Keep the filter experimental.

| Ring | Refined drift | Refined RMS V | Stock ng / peer drift | Stock misses ng / peer |
|---|---:|---:|---:|---:|
| FD | +1.26336 → +0.89426 | 0.12435 → 0.08953 | -80.634 / -40.982 | 157808/228180, 71576/106908 |
| DD | -2.38743 → -2.47889 | 0.20421 → 0.20907 | -92.367 / -58.039 | 492874/565800, 57080/84588 |
| PD | +0.09564 → -0.00402 | 0.09855 → 0.11326 | -33.235 / -33.426 | 5552/6229, 9970/11134 |

### ARCH-QUAL-086 — single-instance SOI evaluation

Base 65a4cfb, Windows x64. The model path dominates sampled Newton time.
RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074 evaluates a sized device
with model constants and a local bias in
`crates/rspice-core-devices/src/device/mosfet/b3soi/dd/eval.rs`
(`eval`, `eval_charges_capmod2_or_3`). Keep our existing Berkeley kernels
and generic OSDI contract. Specialize the private isothermal load only.
The bridge owns a single model and instance per frame. End each list after
one visit and pass the precomputed FD/DD body factor as an argument. Inline
the checked zero-history probe, retaining the general entry point. The
host still integrates actual terminal charge. No relaxed math, altered
bias equations, changed acceptance policy or phase alignment.

With clang-cl 23.1.6 at -O3, contraction off, no math errno and no extra
ISA flags, llvm-objdump -r on the unprofiled isothermal objects showed
6/6/5 combined NIintegrate and spice_body_factor relocations before,
zero after (FD/DD/PD). This counts static references, including cold
code. It does not measure dynamic calls or establish SIMD execution.

#### Reproduction and checks

Use the ARCH-QUAL-082 developer shell with a fresh empty profile output
and the previous ARCH-QUAL-082 selective PGO provider as the control.
Keep the DD module unprofiled in both builds. Raw output is under
E:/Artifacts/Spice-Semiconductor-65a4cfb (pass2, old-*, new-*, reference,
diff-*, *-fine.*, affinity*.log, compare.log, parallel.log and probe).
An initial build rejected an unexpected mode substitution count. Insert
the shared helper after matching the pinned source, so its validation is
independent of the substitutions.

~~~powershell
foreach ($dir in $src,$cor,$build,$profileOutput,$prior,$suite) {
    if (!(Test-Path -LiteralPath $dir -PathType Container)) { throw $dir }
}
$test = "$build/spice_v2_soi_charge_tests.exe"
& ./v2/scripts/Build-ProfiledSoi.ps1 -Source $src -Output $profileOutput -Corpus $cor -ChargeTest $test
$candidate = "$profileOutput/provider"
if (!(Test-Path -LiteralPath $candidate -PathType Container)) { throw $candidate }
& $test $candidate $cor --against $prior
& $test $candidate $cor --parallel
& ./v2/tests/SoiQualification.ps1 -Corpus $cor -Engine $exe -Provider $candidate -Ngspice $ng -Output $suite
# In a disposable PowerShell process on this host
[Diagnostics.Process]::GetCurrentProcess().ProcessorAffinity = 4
foreach ($i in 1..3) { & $test $candidate $cor --benchmark-against $prior }
~~~

All 1,536 stamp comparisons matched at four gate biases per family
(seed 0xB3A080). Parallel-mode test exited zero. All 12 small fixtures
agreed with ngspice (47,277 values). Median of 12 paired cycle ratios
per family across three launches, 64 alternating pairs of 512 evaluations
per bias, including rollback, candidate divided by prior:

| Ring | Median | Range of bias medians |
|---|---:|---:|
| FD | 0.9788 | 0.9332–0.9951 |
| DD | 0.9904 | 0.9709–1.0327 |
| PD | 0.9819 | 0.9661–1.0244 |

The isolated probe test exercised 127 valid state pairs and five
invalid requests. clang-cl /std:c11 /MD /W4 /WX with
/clang:-fprofile-instr-generate /clang:-fcoverage-mapping on
v2/tests/soi_probe_tests.c, llvm-profdata merge -sparse and llvm-cov
report measured 7/7 lines and 8/8 branches in SoiProbe.h only.
Four targeted source mutations were detected (wrong current slot,
weakened cap guard, omitted rate and early upper bound). No whole-provider
coverage or new long fuzz or mutation campaign. StrictDoc 0.30.4 parsed
all six V2 documents.

Repeat ARCH-QUAL-085 control commands with --soi-warm-start and
--soi-certify for both providers, no filter. Measure-Dynamic.ps1 times
the entire command including output. Use the original 50 ns decks,
BTF/AMD, stamp reuse and Arrow. Compare-Dynamic.ps1 and RingPhase.ps1
use the stock references and the pre-existing refined references from
ARCH-QUAL-078. The original ngspice source pin for the provider is
e8285746c73a8229cf922487c8ccfcf6bea61bce. SHA-256 identifiers:

- CLI DECB78FC57BDC8229EA4E41863651C70C33677AA2EB99C15A0F9562BBC301B0D
- FD C908728FCBD60103EEC4DD035DCC5FA604255E09402A7C0F7EF8A8D9EEDEEE4C
- DD DA3F8432E198755132AE7D0D36521A8DF82EB0B6745EED1CD4F6738CEB83E703
- PD 38F4AE56AE15B1628ABF4301AF6C810A4B5C3D47589D971C261FCAE4DDA0A502
- WaveDiff 69627CCA34F5BD6EC7498BF302A83E4EAF0E45EF18C8E65682034EDAFDB99440
- ngspice 12BC57018AA5142D28065704D09BC6B06DA2A3886F7864CA042ED4824CCF910F
- RSpice C9C6AFF58144E68C09283AAF9770610F03BCC8B37670A4A1B1414C7340B34A6B

The release CMake build and all 20 CTest tests passed, including the
new portable probe test, public qualification and fuzz stress test
(`cmake --build $build -j2` and `ctest --test-dir $build -j2 --timeout 3000 --output-on-failure`).
For separate FD-only bridge coverage, compile SoiQualification.c with the
builder flags plus /clang:-fprofile-instr-generate /clang:-fcoverage-mapping,
link the pass2 control objects and run --against the prior provider.
llvm-cov measured 369/434 lines and 188/272 branches in SoiQualification.c.
The generated kernel object was uninstrumented, so the standalone wrapper
probe recorded no calls there. A second FD build omitting the isothermal
object and SPICE_SOI_ISOTHERMAL definition exercised the general fallback
with the same differential test (356/408 lines and 168/236 branches
in the bridge, 6/7 lines and 4/8 branches in its probe). The scopes
differ. Neither measurement covers the generated kernels or DD/PD.

#### Original 50 ns ring51 results

Sampled device time as a share of baseline Newton time was 95.64%,
81.81% and 90.57% (29/63/70 samples). This is elapsed time inside
the device path, including host work and scheduling. Linear solves
accounted for 3.26%, 16.28% and 7.16%. Repeated device calls remain
the dominant cost. Both runs used the same CLI and controller flags.

| Ring | OSDI calls | Newton iterations | Accepted | Rejected |
|---|---:|---:|---:|---:|
| FD | 9,998,725 | 101,316 | 20,853 | 7,242 |
| DD | 19,679,720 | 210,518 | 44,187 | 17,842 |
| PD | 23,553,722 | 246,745 | 49,394 | 19,748 |

CPU / elapsed seconds. Single runs with overlapping jobs and different
output formats and sample counts. The elapsed times are particularly
sensitive to contention. Use the paired device measurements above for
the isolated change. No speed parity with either reference.

| Ring | Prior | Candidate | ngspice | RSpice |
|---|---:|---:|---:|---:|
| FD | 40.02 / 105.09 | 38.23 / 144.42 | 5.00 / 8.48 | 23.06 / 43.21 |
| DD | 127.19 / 330.59 | 122.92 / 291.26 | 67.86 / 154.13 | 36.48 / 119.06 |
| PD | 165.44 / 429.73 | 159.22 / 348.53 | 27.88 / 80.93 | 44.95 / 134.13 |

Total process CPU fell from 332.64 to 320.38 seconds in these runs.
All three full Arrow recordings were byte-identical to the fresh prior
runs. WaveDiff compared v(out) on the reference grid, endpoint ULP
handling, relative 1e-4, absolute 1e-6 V and 1e-9 A, without alignment.
Rising 1 V crossings after 3 ns paired 22/22, 20/20 and 31/31 against
refined ngspice. The stock ngspice traces had one fewer rise in every
case and the peer had one fewer on PD. Drift in ps/cycle uses paired
edges only. No strict waveform matches. The separate PD DC sweep is
outside this transient accuracy comparison.

| Ring | Refined drift | Refined RMS V | Refined misses | Stock ng / peer drift | Stock misses ng / peer |
|---|---:|---:|---:|---:|---:|
| FD | +1.26336 | 0.12435 | 14812/25014 | -80.282 / -40.612 | 157802/228180, 71502/106908 |
| DD | -2.38743 | 0.20421 | 10139/16685 | -92.264 / -57.946 | 492770/565800, 57081/84588 |
| PD | +0.09564 | 0.09855 | 14442/25014 | -33.137 / -33.323 | 5547/6229, 9972/11134 |

### ARCH-QUAL-087 — stationary-device bypass experiment

Base a171b77, same Windows x64 Release build tree, model modules,
unmodified ring51 inputs and reference files as ARCH-QUAL-086. The
default policy remains exact. Use `--soi-local-bypass` to opt in for
one serial streamable B3SOI trap transient. It implies autonomous SOI
with stamp reuse and exact bypass. It excludes parallel SOI, the earlier
fixed-bound predictor and checkpoint operations.

RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074 implements
`bypass_check` and update-time reuse in the FD, DD and PD modules under
`crates/rspice-core-devices/src/device/mosfet/b3soi/`. Its DD test
compares source-referenced branch voltages and body-drain bias, then
predicted drain and body currents. A hit keeps the previous operating
point for the companion stamp. Limiting and forced evaluations exclude
reuse. The V2 OSDI host sees terminal rows and derivatives instead of
private device variables. It uses the same local stationarity principle
with these differences:

- Only a first-iteration line-search probe with scaled full update above
  one may use a tangent. Keep the preceding successful, unlimited
  evaluation as the sole anchor. No prediction from another prediction.
- Require each terminal change within 10 nV plus 1 ppm of the larger
  absolute voltage. Also test every terminal pair against 10 nV plus
  1 ppm of the absolute proposed branch voltage.
- Restamp F + G delta and Q + C delta. Sum magnitudes of all corrections
  per terminal, including multiplicity. Limit the sums to 1 pA and
  1e-21 C plus 1 ppm of the respective predicted magnitude. These are
  eligibility bounds on linear corrections, not nonlinear error bounds.
- A miss reloads the full model. Count predictions separately from
  exact hits. Track prediction use on the accepted line-search candidate
  to exclude it from early certification. An exact convergence probe
  precedes publication of charge history. Keep solver tolerances fixed.

#### Reproduction

Use the setup in ARCH-QUAL-086 and its provider. In a developer shell
with fresh output paths under E:/Artifacts and the WaveformIO DLL selected:

~~~powershell
foreach ($dir in $cor,$build,$provider,$reference,$out) {
    if (!(Test-Path -LiteralPath $dir -PathType Container)) { throw $dir }
}
$env:SPICE_V2_SOI_OSDI_DIR = $provider
cmake --build $build -j2
ctest --test-dir $build -j2 --timeout 3000 --output-on-failure
& "$build/spice_v2_soi_charge_tests.exe" $provider $cor --parallel
foreach ($case in 'fd','dd','pd') {
    & ./v2/scripts/Measure-Dynamic.ps1 -Corpus $cor -Engine "$build/spice_v2_cli.exe" -Ngspice $ng -Rspice $rsp -TimeoutSeconds 3600 -Output "$out/guarded-$case" -Cases $case -Tools native -Extra @('--soi-warm-start','--soi-certify','--soi-local-bypass')
    # A strict waveform disagreement is a failing comparison. Inspect
    # the individual reports before proceeding to the next case.
    & ./v2/scripts/Compare-Dynamic.ps1 -WaveDiff $wd -Native "$out/guarded-$case" -Reference $reference -Output "$out/diff-guarded-$case" -Cases $case
}
~~~

Raw local evidence in E:/Artifacts/Spice-Reuse-a171b77. All-iteration trial CLI
SHA-256 9B2A73CFF2822EB84F13D9ECE55DC25B398FF4859F7D80AB216711A745EB8657.
Use the previous run's stock ngspice and RSpice raw files and timings in
Spice-Semiconductor-65a4cfb/reference. Repeat the refined reference-grid
check as in ARCH-QUAL-086 with no time shift, relative 1e-4, 1 uV,
1 nA and endpoint ULP handling. Only transient v(out) is compared.

#### Rejected all-iteration variant

The following guarded-* results allowed eligible probes at every Newton
iteration. This was superseded by the first-correction gate below.
The reproduction commands above run the final gate with the current CLI.

| Ring | Full model calls before / after | Predicted | Accepted / rejected | Prior / new CPU s | New elapsed s |
|---|---:|---:|---:|---:|---:|
| FD | 9,998,725 / 8,819,269 | 3,093,984 | 20,871 / 7,405 | 38.23 / 37.95 | 81.20 |
| DD | 19,679,720 / 18,258,617 | 7,263,663 | 44,168 / 17,800 | 122.92 / 128.38 | 375.38 |
| PD | 23,553,722 / 21,504,693 | 8,280,041 | 49,477 / 19,873 | 159.22 / 159.11 | 445.77 |

| Ring | Refined drift ps/cycle | Refined RMS V | Refined misses | Stock ng / peer drift ps/cycle | Stock misses ng / peer |
|---|---:|---:|---:|---:|---:|
| FD | +1.27999 | 0.12496 | 14810/25014 | -80.260 / -40.595 | 157821/228180, 71504/106908 |
| DD | -2.39462 | 0.20438 | 10139/16685 | -92.271 / -57.953 | 492765/565800, 57084/84588 |
| PD | +0.09510 | 0.09862 | 14437/25014 | -33.138 / -33.324 | 5547/6229, 9973/11134 |

All refined rising edges paired (22, 20, 31). No strict matches. The
single CPU runs overlap other work. The lower callback count yielded
no aggregate speedup. DD exact early exits dropped from 40,963 to zero,
and approximate probes consume anchors that previously served exact
hits. The first, looser FD trial (trial-fd) took 36.59 CPU seconds but
increased drift to +1.43462 ps/cycle and retries to 8,402.

#### Selected opt-in policy — first correction only

Permit this bypass only at iter == 0. Later iterations then restore
the exact stamps needed for early certification. The existing nonautonomous
predictor is unchanged. Same commands as above, first-* evidence. The
benchmark executable relinked the release CLI object and libraries with
the first-correction Newton object (/O2 /MD /std:c++latest). Its Newton
source matched the final tree after removing comments and whitespace.
SHA-256 ECE575A08296E18229932CF87EB4EF3E0924BAEB6B00B47636C72118CCE79CC4.
Normal CMake Release CLI SHA-256
D31F3B0ED60F92706774D181B5A09D461119D180C5D92272F545A6900B70BC39.

| Ring | Full calls | Predictions | Exact early exits | Accepted / rejected | CPU / elapsed s |
|---|---:|---:|---:|---:|---:|
| FD | 9,406,357 | 1,403,529 | 13,462 | 20,908 / 8,422 | 36.52 / 112.91 |
| DD | 17,575,980 | 3,421,324 | 40,687 | 44,131 / 17,785 | 108.80 / 286.49 |
| PD | 21,616,673 | 3,365,319 | 45,659 | 49,398 / 19,750 | 143.27 / 332.66 |

| Ring | Refined drift ps/cycle | Refined RMS V | Refined misses | Stock ng / peer drift ps/cycle | Stock misses ng / peer |
|---|---:|---:|---:|---:|---:|
| FD | +1.44394 | 0.13798 | 14826/25014 | -80.084 / -40.434 | 157797/228180, 71461/106908 |
| DD | -2.39091 | 0.20437 | 10139/16685 | -92.271 / -57.949 | 492762/565800, 57088/84588 |
| PD | +0.09680 | 0.09854 | 14438/25014 | -33.136 / -33.322 | 5546/6229, 9971/11134 |

Total process CPU 288.58 s compared with 320.38 s for the previous
control. Concurrent work varied. No repeatable speed ratio is established.
Stock references used 100.73 s and 104.49 s respectively. All refined
rises paired (22/20/31), zero strict matches. FD drift and RMS increased
from +1.26336 ps/cycle and 0.12435 V. Keep exact evaluation as default.

#### Verification scope

MSVC Release SOI --parallel passed, including rejected-step replay,
nonchaining, invalid combinations and an exact refresh against a cold
evaluation. CLI rejected conflicts with --parallel-soi and
--predict-soi-devices without an Arrow output. Two targeted clang-cl
mutants of the all-iteration loader were killed (disable prediction,
exit 113, and chain a predicted response, exit 114). The final gate
does not modify that loader. No broad mutation or long fuzz campaign.
StrictDoc 0.30.4 parsed six documents. Targeted clang-cl 23.1.6
/clang:-fprofile-instr-generate /clang:-fcoverage-mapping --parallel
coverage in cov/final-coverage.txt, lines / branches: analyses.cpp
672/1145 and 551/1068, osdi_loader.cpp 657/1120 and 393/792,
newton.cpp 219/397 and 97/226, soi_charge_tests.cpp 760/967 and 482/954.
CLI and generated provider coverage unmeasured. CTest passed 20/20
on the all-iteration build, including public qualification.
After restricting bypass to the first correction, 19/19 CTest tests
passed (-E spice_v2_public_qualification). Public qualification was
not repeated. Normal CMake Release replay of FD took 36.05 CPU seconds,
81.86 elapsed and reproduced the benchmark Arrow file byte for byte.

### ARCH-QUAL-088 — independent SOI charge control and FD phase

Base db78e38. For serial SOI qualification use `--soi-step-control` with
`--soi-warm-start --soi-certify --soi-local-bypass`. This is a selectable
policy. The ordinary exact path is unchanged. Adding `--soi-charge-lte`
turns off the extra voltage guard for diagnostic comparisons only.
The new controller excludes checkpointing, adaptive integration, PI,
filtering, recovery, contact LTE and alternative growth controllers.

RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074 in
`crates/rspice-core/src/engine/transient/truncation.rs` takes the minimum
of branch step limits across devices. For
each branch it uses the larger of the two error tolerances. Its SOI walk
uses Qb, Qg and Qd, with a twofold growth ceiling. Its order trial tests
the next trapezoidal order separately from the current solution.
`step_proposal.rs` splits a short interval approaching a physical event.

V2 keeps its existing 90% retry threshold, divided differences, twofold
growth ceiling and host-owned histories. For the new controller:

- Select Qd, Qg and Qb once the pinned provider layout is recognized.
  Recover the four-terminal body's charge from -Qs - (Qd + Qg + Qe)
  using the SoiQualification.c convention. Subtraction can lose precision.
  Five and six terminal layouts expose the body directly. Tied pins,
  grounded nodes and unfamiliar layouts retain every available local row.
  No changes to actual KCL, Jacobians or the displacement-current stamps.
- When a BE step has enough history, estimate the trapezoidal limit
  separately. Apply it to the next proposal, never to reject that BE
  solution. Promote above 1.05 h only. Keep two startup BE intervals.
  A source corner resets order. Split an event tail shorter than half
  a step if both halves fit above the minimum interval. Only accepted
  solutions advance the histories. Retain the existing stop-time rule.
- RSpice's charge control and our additional voltage guard serve different
  accuracy goals. For local bypass with reconstructed body storage, use
  a 0.78 voltage safety factor instead of 0.85, including when using
  the older all-row stepper. This is an empirical margin. Applying it
  universally increased DD drift to -2.6334 ps/cycle and PD RMS error
  to 0.1240 V in the initial step-* experiment. No family or deck name
  is used to choose the margin. The controller does not reproduce the
  entire RSpice transient engine, its model equations or its grids.

#### Reproduction

Windows x64 MSVC Release, ARCH-QUAL-086 provider and reference hashes,
CLI SHA-256 FA07F12AAB2B5A64A56C39C829CD9BC6B60319695CE1BFBBAC99A04455CC0254.
Evidence root E:/Artifacts/Spice-Step-db78e38. The prior executable is
the ARCH-QUAL-087 first-correction binary ECE575A0…79CC4. The new and
prior executables use the same provider. Original input SHA-256 prefixes
FD D1210B755C14, DD A6454F2A8E4B and PD 02FAD30229AA. The original PD
deck also executes DC. The accuracy assessment below covers transient
v(out) only. In the developer shell used for ARCH-QUAL-086:

~~~powershell
foreach ($dir in $build,$cor,$provider,$out,$fine,$gate) {
    if (!(Test-Path -LiteralPath $dir -PathType Container)) { throw $dir }
}
$env:SPICE_V2_SOI_OSDI_DIR = $provider
cmake --build $build -j3
ctest --test-dir $build -j2 --timeout 3000 --output-on-failure
& "$build/spice_v2_soi_charge_tests.exe" $provider $cor --parallel
$common = @('--soi-warm-start','--soi-certify','--soi-local-bypass')
foreach ($case in 'fd','dd','pd') {
    $argsBase = @{Corpus=$cor;Ngspice=$ng;Rspice=$rsp;TimeoutSeconds=3600;Cases=@($case)}
    & ./v2/scripts/Measure-Dynamic.ps1 @argsBase -Engine $exe -Output "$out/serial-$case" -Tools ng,native,peer -Extra ($common+'--soi-step-control')
    & ./v2/scripts/Measure-Dynamic.ps1 @argsBase -Engine $oldExe -Output "$out/control-$case" -Tools native -Extra $common
}
& ./v2/tests/SoiFdPhase.ps1 -WaveDiff $wd -Arrow "$out/serial-fd/fd-native.arrow" -Reference "$fine/fd.raw" -Output $gate
~~~

Use fresh output and gate directories. For the separate coarse-* runs,
use -Tools native and append --soi-charge-lte to the new options.
Run Compare-Dynamic.ps1 with the final-* recordings and reference/
stock outputs, expecting strict failures. For refined ngspice use
WaveDiff --spice with fd.raw, dd3.raw and pd-base.raw, --reference-grid
--reference-signals --endpoint-ulp --rel 1e-4 --volts 1e-6 --amps 1e-9
--threads 2 and both --json and --plot 'v(out)'. Use Measure-RingPhase
on the plots without alignment. Pair 1 V rises after 3 ns by ordinal.

#### Accuracy

| Ring | Refined drift ps/cycle | Refined RMS V | Refined misses | Stock ng / RSpice drift ps/cycle | Stock misses ng / RSpice |
|---|---:|---:|---:|---:|---:|
| FD | +1.07265 | 0.10507 | 14657/25014 | -80.469 / -40.803 | 157774/228180, 71537/106908 |
| DD | -2.39650 | 0.20460 | 10139/16685 | -92.279 / -57.955 | 492751/565800, 57084/84588 |
| PD | +0.09505 | 0.09858 | 14448/25014 | -33.137 / -33.324 | 5547/6229, 9971/11134 |

All 22, 20 and 31 refined rises paired. Strict matches 0/3. Stock
ngspice has one fewer rise in each case, RSpice one fewer for PD.
FD previously measured +1.44394 ps/cycle and 0.13798 V with bypass,
+1.26336 and 0.12435 before bypass. The additional voltage margin
accounts for the FD improvement. The margin alone with all-row
stepping yielded +1.06816 and 0.10451 V. DD drift magnitude increased
slightly from 2.39091, and PD RMS changed from 0.09854 V.

Charge-only accepted 3964/3785/5237 intervals, used 11.36/23.66/35.14
CPU seconds under concurrent load and missed one refined rise on every
ring. Drift was +73.16/+69.33/+54.61 ps/cycle. The lower runtime cannot
be claimed at the guarded accuracy.

#### Verification

All 20 CTest tests and the provider --parallel suite passed. The latter
checks charge selection, rollback replay, event landing, conflicts and
1024 estimator cases with seed 0xB3A079. Four targeted mutations of
the order threshold, corner reset, tail threshold and minimum step were
detected by the extracted estimator test (baseline 0, mutants 98).
StrictDoc 0.30.4 parsed all six V2 documents. The CLI rejected conflicting
filter and step policies before publishing Arrow. SoiFdPhase.ps1 passed
the final FD recording and rejected the prior bypass and coarse runs.
SoiRingPhase.ps1 exercised malformed and incomplete traces. Explicitly
using the reference grid fixed a 12 versus 6 sample union-grid mismatch
in the legacy CSV cross-check.

Targeted clang-cl LLVM source coverage, --parallel only, lines and branches:
soi_voltage_lte.hpp 19/19 and 22/22, analyses.cpp 704/1177 and 591/1118,
osdi_loader.cpp 677/1140 and 418/832, soi_charge_tests.cpp 800/1008
and 523/1022. See cov/coverage.txt. No CLI, PowerShell, generated model
or Linux coverage measurement. No long mutation or fuzz campaign.

#### Serial timing

After compilation and CTest finished, run one simulator at a time in
the order above. CPU / elapsed seconds per complete command, including
output. Native uses Arrow and the references use ASCII raw with different
signal and time grids. The host was shared. Compare workload counts
separately from speed.

| Ring | Prior bypass | Guarded independent step | ngspice | RSpice | Accepted / rejected |
|---|---:|---:|---:|---:|---:|
| FD | 17.00 / 18.38 | 31.89 / 44.50 | 4.70 / 6.44 | 15.00 / 18.12 | 23283 / 8143 |
| DD | 74.20 / 79.58 | 68.83 / 74.87 | 44.77 / 45.56 | 20.36 / 23.34 | 44194 / 17882 |
| PD | 94.36 / 122.02 | 98.25 / 109.73 | 22.27 / 25.80 | 28.17 / 29.32 | 49434 / 19785 |

Total CPU was 185.56 / 198.97 / 71.73 / 63.53 s respectively. The
guarded version accepted 116911 intervals versus 114437 previously.
Every serial native Arrow recording matched the corresponding accuracy
run byte for byte. A second serial FD pass measured 31.38 / 78.17 s
prior and 32.28 / 65.75 s guarded, ngspice 4.11 / 6.51 s and RSpice
21.44 / 44.95 s. Timing variance precludes a general speed claim.
The result supports FD phase protection and retaining the explicit
choice between the guarded and diagnostic grids.

### ARCH-QUAL-089 — voltage reversals with reconstructed body charge

Use the existing signed reversal estimate (ARCH-QUAL-079) with the
independent charge controller when local bypass reconstructs body storage.
Keep the ordinary Milne scaling and the original growth rules. For a
voltage defect d and the preceding accepted defect p, subtract
0.5 min(|d|, |p| (h/hprev)^3) from |d| only on opposite signs. This
heuristic limits the effect of alternating trapezoidal error. It cannot
distinguish every real reversal from numerical oscillation. Require two
preceding trap intervals to measure a defect, then an accepted estimate
to use it. Retries never publish history. Keep the independent charge
ceiling, order changes, safety margins and numerical tolerances.
The switch applies to the whole solve if any device requires the
inferred-body bypass margin. Mixed topologies remain unqualified.

#### Selection evidence

The unconditioned trial (rev1) took 23184 / 43110 / 48342 accepted
intervals. FD improved. DD and PD drift changed to -2.40794 and +0.10658
ps/cycle and RMS to 0.20509 and 0.09920 V. Limiting h/hprev to unity
(capped) gave 44776 / 48356 DD / PD intervals, -2.48620 / +0.10638
ps/cycle and 0.20947 / 0.09998 V. Both variants failed the refined
envelope for these directly observed body layouts. Keep their original
estimator. These decks were used for selection and are not held out.

#### Reproduction

Windows x64, baseline 2b2aac3, MSVC 14.44 Release /O2 /Ob2, final CLI
SHA-256 FB89BA3A73D60F8C585DDB75911F9032A09475BF0B445237349F87EE93CC7DBA.
Reuse the ARCH-QUAL-088 unchanged inputs and provider. Local evidence
E:/Artifacts/Spice-Voltage-2b2aac3. WaveDiff 69627CCA…99440, stock
ngspice 12BC5701…F910F and RSpice C9C6AFF5…34A6B. Use the same
developer environment, SPICE_WAVEFORMIO pointing to wave-transient.dll,
and the matching AMD, BTF, MinGW and Arrow runtime directories on PATH.
Run each tool group in its own fresh directories. The comparisons
throw on strict mismatches. Inspect every JSON and phase file.

~~~powershell
foreach ($dir in $build,$cor,$provider,$out,$fine) {
    if (!(Test-Path -LiteralPath $dir -PathType Container)) { throw $dir }
}
$env:SPICE_V2_SOI_OSDI_DIR=$provider
$extra='--soi-warm-start','--soi-certify','--soi-local-bypass','--soi-step-control'
foreach ($k in 'fd','dd','pd') {
    $params=@{Corpus=$cor;Engine="$build/spice_v2_cli.exe";Ngspice=$ng;Rspice=$rsp;Cases=$k;TimeoutSeconds=1200}
    & ./v2/scripts/Measure-Dynamic.ps1 @params -Tools ng,peer -Output "$out/refs-$k"
    & ./v2/scripts/Measure-Dynamic.ps1 @params -Tools native -Output "$out/final-$k" -Extra $extra
    $raw=@{fd='fd';dd='dd3';pd='pd-base'}[$k]
    $gate="$out/gate-final-$k"
    if (!(Test-Path -LiteralPath $gate -PathType Container)) { New-Item -ItemType Directory -Path $gate | Out-Null }
    & ./v2/tests/SoiFdPhase.ps1 -Ring $k -GuardedBaseline -WaveDiff $wd -Arrow "$out/final-$k/$k-native.arrow" -Reference "$fine/$raw.raw" -Output $gate
}
foreach ($k in 'fd','dd','pd') {
    try {
        & ./v2/scripts/Compare-Dynamic.ps1 -Native "$out/final-$k" -Reference "$out/refs-$k" -WaveDiff $wd -Output "$out/diff-final-$k" -Cases $k
    } catch { if ($_ -notmatch '^Waveform disagreement') { throw } else { Write-Warning $_ } }
}
~~~

#### Results

Unshifted WaveDiff on the reference grid, relative 1e-4, absolute 1 µV
and 1 nA. Drift in ps/cycle from paired rising 1 V crossings after 3 ns.
Original transient v(out) compared over 50 ns. PD also ran DC, outside
this comparison. Strict pointwise agreement remains 0/3 for each reference.

| Ring | Accepted / rejected | Refined pairs | Refined drift | RMS V | Refined misses | Stock ng / RSpice drift | Stock misses ng / RSpice |
|---|---:|---:|---:|---:|---:|---:|---:|
| FD | 23184 / 8092 | 22 | +0.52235 | 0.05344 | 14353/25014 | -81.025 / -41.355 | 157842/228180, 71669/106908 |
| DD | 44194 / 17882 | 20 | -2.39650 | 0.20460 | 10139/16685 | -92.279 / -57.955 | 492751/565800, 57084/84588 |
| PD | 49434 / 19785 | 31 | +0.09505 | 0.09858 | 14448/25014 | -33.137 / -33.324 | 5547/6229, 9971/11134 |

FD improved from +1.07265 ps/cycle and 0.10507 V refined RMS.
Its absolute drift versus both stock runs increased. DD and PD Arrow files
matched ARCH-QUAL-088 serial recordings byte for byte. Accepted intervals
fell from 116911 to 116812 and rejections from 45810 to 45759.

CPU / elapsed seconds for complete commands. Other work overlapped on
this machine, including screening, reference runs and test builds.
Native recorded Arrow, peers ASCII raw with different signals and grids.
Do not infer a speedup or compare timings to a previous idle session.

| Ring | Native | ngspice | RSpice |
|---|---:|---:|---:|
| FD | 40.86 / 80.08 | 4.86 / 22.10 | 23.27 / 73.39 |
| DD | 116.27 / 230.84 | 67.17 / 151.74 | 34.91 / 89.48 |
| PD | 142.92 / 249.18 | 25.34 / 46.28 | 48.38 / 88.61 |

#### Checks

Release cmake --build with -j3 followed by ctest --test-dir with -j2
--timeout 3000 --output-on-failure passed 20/20 including malformed
input fuzz stress (0x5EED2026). The SOI provider --parallel suite
passed, including 1024 estimator property cases (0xB3A079) and replay
under local bypass. The extracted estimator test killed four targeted
manual mutations (sign comparison, cubic exponent, both half bounds).
All three baseline phase checks passed and coarse FD failed as expected.
StrictDoc 0.30.4 parsed six documents.

Clang-cl --parallel LLVM source coverage (lines / branches) was 19/19
and 22/22 for soi_voltage_lte.hpp, 706/1179 and 599/1126 for analyses.cpp,
806/1014 and 531/1034 for soi_charge_tests.cpp. No measurement of CLI,
PowerShell, generated models or Linux, and no extended mutation campaign.

### ARCH-QUAL-090 — forecasting voltage error before the next step

For a guarded SOI transient, append --soi-forecast to --soi-step-control
to suppress growth when the same node shows increasing error of the
same sign. This is an experimental policy for DD. It is off by default.
Do not combine with charge-only estimation or reconstructed-body local
bypass. The latter is diagnosed after the initial model evaluation and
before committing the transient trial or sending time zero to the writer.

The reference implementation in RSpice 29c28a0, engine/transient/
truncation.rs and step_proposal.rs, uses charge divided differences
and limits the trap order to one or two. Retain that independent charge
bound. The last DD baseline had 17882 voltage-only rejections and no
charge rejections. Changing the charge controller alone would not remove
those cuts. This experiment uses the trend of the third-order voltage
defect. It does not change the second-order integration formula or claim
a higher convergence order.

For accepted interval h and previous interval k, put the prior signed
voltage defect on the current scale by multiplying by (h/k)^3. For
same-sign defects extrapolate one sample ahead as twice the current
magnitude minus the scaled prior magnitude, floored at zero. Take the
largest normalized result across nodes. Only when this exceeds the
current norm and growth is possible, cap the proposal at the larger of
h and the safety-scaled cubic-root limit. A retry therefore cannot
change acceptance or contaminate the previous estimate. Corners and BE
break the history. No extrapolation of voltages enters the accepted
solution. This is a heuristic under uneven sampling.

#### Screening and decision

Unshifted refined ngspice drift (ps/cycle) and output RMS (V).
All candidates used the same nominal tolerances and original decks.
Tests on these decks informed the choice, so they are not independent
validation of general applicability.

| Trial | DD accepted / rejected | DD drift / RMS | PD accepted / rejected | PD drift / RMS |
|---|---:|---:|---:|---:|
| Baseline | 44194 / 17882 | -2.39650 / 0.20460 | 49434 / 19785 | +0.09505 / 0.09858 |
| Same-sign trend | 44153 / 16197 | -2.37951 / 0.20320 | 50041 / 18102 | +0.06522 / 0.10406 |
| Alternating predictor gain | 43828 / 17992 | -2.37177 / 0.20315 | 48012 / 18804 | +0.10694 / 0.09974 |
| Only predicted retries | 44135 / 16628 | -2.42993 / 0.20603 | 49917 / 18657 | +0.07780 / 0.10207 |
| Half trend | 44302 / 17001 | -2.41687 / 0.20540 | 49739 / 19195 | +0.07683 / 0.10186 |

The same-sign forecast saved the most DD attempts. Every PD trial
exceeded the RMS ceiling. Use the forecast only for the DD measurement.
This choice is explicit in the command, with no model-name dispatch in
the solver. Keep FD on the reconstructed-body estimator.

#### Reproduction

Windows x64, 594449b plus this change, MSVC 14.44 Release /O2 /Ob2.
CLI SHA-256 04352C653C2511606F1B3C3818CFA730609330A9988675A8364FFC50345E1427.
Artifacts under E:/Artifacts/Spice-Trend-594449b. Reuse the provider,
pinned original decks, refined files, WaveDiff and runtime paths from
ARCH-QUAL-089. Run the same Measure-Dynamic.ps1 loop using refs-$k and
verified-$k as output directories. Pass the common flags to all three
and add --soi-forecast only to DD. Use verified-$k as the native input
to Compare-Dynamic.ps1. Replace the individual phase checks with:

~~~powershell
foreach ($dir in $out,$fine,$gate) {
    if (!(Test-Path -LiteralPath $dir -PathType Container)) { throw $dir }
}
& ./v2/tests/SoiRingWork.ps1 -NativeRoot $out -Prefix verified -Reference $fine -WaveDiff $wd -Output $gate
~~~

Use an empty gate directory. The script checks deck hashes, one common
CLI hash, required flags, recorded analyses and profile consistency,
then runs WaveDiff through SoiFdPhase.ps1. Deltas are relative to
594449b. A negative value means less work. The guarded FD drift and
RMS ceilings now use 594449b. The older standalone FD gate is unchanged.

#### Verification results

Single observations per command in CPU / elapsed seconds.
Jobs overlapped on a busy host. Native wrote Arrow, peers ASCII raw
with different grids and signal counts. Do not infer a repeatable
speedup from these observations.

| Ring | Native | ngspice | RSpice | Accepted / rejected | Newton iterations | Device calls |
|---|---:|---:|---:|---:|---:|---:|
| FD | 35.125 / 60.80 | 5.23 / 11.82 | 23.72 / 50.55 | 23184 / 8092 | 108327 | 9761198 |
| DD forecast | 95.375 / 285.98 | 62.53 / 100.34 | 34.08 / 58.17 | 44153 / 16197 | 204663 | 16968597 |
| PD | 155.75 / 321.01 | 25.72 / 80.06 | 44.86 / 72.33 | 49434 / 19785 | 246343 | 21528707 |

Repeat DD without --soi-forecast (control-dd). Same executable,
120.36 / 248.18 s. CPU time decreased with forecasting while elapsed
time increased. The forecast removed 41 accepted steps and 1685 retries,
saving 9091 Newton iterations and 991189 device calls. DD control,
FD and PD Arrow files matched their respective 594449b baselines byte
for byte. No improvement claimed on FD or PD.

WaveDiff used unshifted reference grids with 1e-4 relative, 1 µV
and 1 nA absolute. Refined comparisons cover v(out) only, 1 V rises
after 3 ns. Original PD executed all 201 DC points, not compared here.

| Ring | Refined rises | Drift ps/cycle | RMS V | Refined misses | Stock ng / RSpice drift | Stock mismatches ng / RSpice |
|---|---:|---:|---:|---:|---:|---:|
| FD | 22 | +0.52235 | 0.05344 | 14353/25014 | -81.025 / -41.355 | 157842/228180, 71669/106908 |
| DD | 20 | -2.37951 | 0.20320 | 10133/16685 | -92.254 / -57.938 | 492734/565800, 57095/84588 |
| PD | 31 | +0.09505 | 0.09858 | 14448/25014 | -33.137 / -33.324 | 5547/6229, 9971/11134 |

All refined phase and RMS ceilings held. Strict matches 0/3 per reference.
The older FD waveform from 2b2aac3 failed the tightened gate. Missing
attempts, iterations or callbacks were rejected. CLI rejected forecast
without step control, with charge-only, and with FD reconstructed-body
local bypass without publishing JSON or Arrow.

Release build with cmake --build -j3, ctest -j2 --timeout 3000
--output-on-failure passed 20/20 including malformed-input fuzz stress
(seed 0x5EED2026). The provider suite with --parallel passed, including
1024 randomized estimator cases (0xB3A079), incompatible modes and
rollback replay. Six targeted manual mutations of forecast polarity,
magnitude, rescaling, threshold, growth floor and exponent failed the
extracted estimator test with exit 98. Baseline exit 0. StrictDoc 0.30.4
parsed all six documents.

Targeted clang-cl LLVM coverage on the provider suite, lines / branches:
soi_voltage_lte.hpp 28/28 and 28/28, analyses.cpp 724/1197 and 625/1154,
soi_charge_tests.cpp 825/1033 and 557/1074. CLI, PowerShell, generated
models and Linux coverage unmeasured. No prolonged fuzz or mutation run.

### ARCH-QUAL-091 — variable-step Gear3 on contracting intervals

RSpice source inspection at 29c28a022625fd7cc2c56ead1cce2d3066663074
found BackwardEuler, Trapezoidal, Gear2 and TrapGear in
crates/rspice-core-base/src/numerics/integration/companion.rs.
Its variable-step Gear2 uses current and previous step widths, with
a backward Euler fallback for invalid history. In rspice-core/src/engine/
transient, truncation.rs clamps trapezoidal order to one or two and
step_proposal.rs separates event alignment from accepted state.
The pinned companion implementation has no Gear3 to select. Keep that
separation and extend the native DAE, using no RSpice runtime or source
dependency. No inference about other RSpice versions.

#### Solver contract

Add --soi-gear3 to --soi-step-control for the experimental SOI hybrid.
It requires voltage checks. It leaves the integration default unchanged.
The new JSON field soi_gear3_steps counts accepted third-order intervals,
excluding retries and lower-order restarts. After three uninterrupted
accepted non-BE intervals, use Gear3 only if the actual trial width is
at most half the last accepted width and the trial is not a breakpoint.
This contraction threshold is a heuristic. An order change clears the
trap defect trend. Re-enter trapezoidal integration using the accepted
Gear3 endpoint charge derivative, including per-terminal current history.
Never advance history on rejection. Retain the separate charge ceiling.

For trial h and preceding k, l, m in seconds, set a=h+k, b=a+l and
c=b+m. Differentiate the cubic through charges at relative times
0, -h, -a, -b. The Jacobian uses alpha=1/h+1/a+1/b in inverse seconds.
Evaluate historical terms as charge differences for offset cancellation.
The cubic voltage predictor extrapolates through -h, -a, -b, -c.
For quartic data with exact history, the predictor misses by habc
and the corrected endpoint misses by hab/alpha in the opposite direction.
Scale their difference by 1/(1+alpha*c) and use the fourth root for the
voltage step proposal. This is a local estimator, not a theorem about
nonlinear convergence or global third-order accuracy of the hybrid.

#### Screening

Original 50 ns rings. Figures below are accepted intervals and signed
drift in ps/cycle relative to the ARCH-QUAL-089 refined ngspice files.
The initial order3 trial omitted the correction term in the estimator
denominator. The milne trial included it. Each promoted to Gear3
continuously after restart, excluding source corners, with 1.5x growth.
The hybrid trial used the half-width rule with a 1.5x cap after a Gear3
step. These exploratory binaries used no forecast. The final controller
returns to normal trap growth on an increasing interval.

| Policy | FD | DD | PD |
|---|---:|---:|---:|
| 7b25ed0 with DD forecast | 23184 / +0.52235 | 44153 / -2.37951 | 49434 / +0.09505 |
| order3 | 30188 / -3.10760 | 60766 / -3.48352 | 68497 / -0.70851 |
| milne | 29001 / -3.44924 | 57620 / -3.43308 | 64787 / -0.68530 |
| hybrid | 23165 / +0.53079 | 43821 / -2.35398 | 51512 / +0.11792 |

These are development fixtures, not held-out validation. Rejected trials
and device calls matter alongside accepted steps. Fewer output rows
alone cannot establish improved speed.

#### Reproduction and tests

Windows x64 MSVC 14.44 Release /O2 /Ob2, base 7b25ed0 plus this change.
CLI SHA-256 8349B7D9E6F8D0D3A29B0FEF1679E70131BAB67BF2D1A944FAEAA52A1DFD686A.
Evidence under E:/Artifacts/Spice-Gear3-7b25ed0. Reuse the exact
ARCH-QUAL-089 provider, decks and WaveDiff, ngspice and RSpice tools.
Using that developer shell with a fresh output tree and empty gate:

~~~powershell
foreach ($dir in $build,$cor,$provider,$out,$fine,$gate) {
    if (!(Test-Path -LiteralPath $dir -PathType Container)) { throw $dir }
}
$env:SPICE_V2_SOI_OSDI_DIR=$provider
$common='--soi-warm-start','--soi-certify','--soi-local-bypass','--soi-step-control'
foreach ($k in 'fd','dd','pd') {
    $params=@{Corpus=$cor;Engine="$build/spice_v2_cli.exe";Ngspice=$ng;Rspice=$rsp;Cases=$k;TimeoutSeconds=1200}
    & ./v2/scripts/Measure-Dynamic.ps1 @params -Tools ng,peer -Output "$out/refs-$k"
    foreach ($policy in 'gear','solo') {
        $extra=$common
        if ($policy -eq 'gear' -or $k -eq 'dd') { $extra+='--soi-gear3' }
        if ($policy -eq 'gear' -and $k -eq 'dd') { $extra+='--soi-forecast' }
        $native="$out/$policy-$k"
        & ./v2/scripts/Measure-Dynamic.ps1 @params -Tools native -Output $native -Extra $extra
        try {
            & ./v2/scripts/Compare-Dynamic.ps1 -Native $native -Reference "$out/refs-$k" -WaveDiff $wd -Output "$out/diff-$policy-$k" -Cases $k
        } catch { if ($_ -notmatch '^Waveform disagreement') { throw } else { Write-Warning $_ } }
    }
}
& ./v2/tests/SoiRingWork.ps1 -NativeRoot $out -Prefix solo -ForecastBaseline -Reference $fine -WaveDiff $wd -Output $gate
~~~

Release cmake --build -j2, ctest -j2 --timeout 3000 --output-on-failure
passed 20/20 including malformed-input fuzz stress (0x5EED2026).
The SOI provider --parallel suite passed. It exercises rejected trials,
deterministic replay and corner landing. New Gear3 tests include 1024
random uneven stencils (0xBDF391), polynomial charge/current, quartic
error and normalized RC decay. With exact starting history, halving
the step from 1/64 to 1/128 reduced RC error by a factor between 7.5
and 8.5. Six targeted manual coefficient mutations were detected by
the extracted kernel test (exit 98 vs 0). Neither an absent step
controller nor a charge-only selection published JSON or Arrow with
Gear3. StrictDoc 0.30.4 parsed all six V2 documents.

LLVM source coverage, clang-cl provider --parallel only, lines / branches:
gear3.hpp 25/25 and 27/38, analyses.cpp 755/1229 and 667/1198,
soi_charge_tests.cpp 882/1093 and 593/1134. No measured CLI, PowerShell,
generated provider or Linux coverage. No extended fuzz or mutation run.

#### Final Gear3 comparison

All three original decks, CLI 8349B7D9, with the hybrid enabled and
the existing DD forecast retained (gear-*). No alignment. WaveDiff on
reference knots with relative 1e-4 and absolute 1 µV and 1 nA. Phase
is signed ps/cycle, pairing 1 V rising edges after 3 ns by ordinal.
All 22, 20 and 31 refined rises paired. PD ran the 201-point DC sweep
as well. Waveform evidence covers transients only.

| Ring | Gear3 steps | Accepted / retries | Refined drift | RMS V | Refined misses | Stock ng / RSpice drift | Stock mismatches ng / RSpice |
|---|---:|---:|---:|---:|---:|---:|---:|
| FD | 1 | 23165 / 8049 | +0.53079 | 0.05414 | 14366/25014 | -81.018 / -41.346 | 157859/228180, 71637/106908 |
| DD | 2296 | 44598 / 17256 | -2.34497 | 0.20163 | 10131/16685 | -92.216 / -57.903 | 492735/565800, 57062/84588 |
| PD | 1592 | 51543 / 22589 | +0.11965 | 0.09725 | 14394/25014 | -33.113 / -33.299 | 5546/6229, 9971/11134 |

Single observations, CPU / elapsed seconds including export. Runs
overlapped on a busy Windows machine. Native recorded Arrow, the
references ASCII raw with different signal counts and time grids.
These are command timings, not a controlled speedup estimate.

| Ring | Gear3 hybrid | ngspice | RSpice |
|---|---:|---:|---:|
| FD | 41.03 / 97.71 | 4.72 / 28.01 | 22.59 / 61.17 |
| DD | 127.59 / 354.76 | 66.00 / 139.00 | 35.06 / 104.02 |
| PD | 169.34 / 377.49 | 27.91 / 92.78 | 46.69 / 130.90 |

#### Selected policy

Use Gear3 on DD without forecasting and retain the previous controller
on FD and PD (solo-*). No automatic selection based on deck or model
names. DD used Gear3 on 2297 accepted intervals. It took 43836 accepted
steps versus 44153 previously. Refined drift improved from -2.37951
to -2.36656 ps/cycle and RMS from 0.20320 to 0.20264 V. There were
10138/16685 refined point misses. Stock ngspice and RSpice drift were
-92.240 and -57.925 ps/cycle, with 492728/565800 and 57057/84588
point mismatches. The smaller DD grid required 17778 retries versus
16197, 212283 Newton iterations versus 204663, and 18053241 device
callbacks versus 16968597. Retain forecasting without Gear3 for the
lower-work DD configuration. There is no general speed improvement.

Selected CPU / elapsed seconds were FD 48.25 / 112.85, DD 123.67 /
289.60 and PD 145.92 / 280.29. FD and PD Arrow files matched the
7b25ed0 recordings byte for byte. The selected run passed all three
refined phase and RMS gates. Strict pointwise passes remained 0/3
for each of refined ngspice, stock ngspice and RSpice.

### ARCH-QUAL-092 — second-order controller comparison

2027-01-01. RSpice 29c28a0, engine/transient.rs around 10676 and
11024, computes the SOI charge limit separately and can skip generic
voltage LTE when device truncation covers the circuit. In
engine/transient/truncation.rs the SOI walk takes Qg, Qb and Qd.
The coverage predicate checks other reactive families without a separate
SOI voltage test. This is source inspection. No peer retry counters
were inferred from recorded rows.

Compared all four candidates against the same per-ring refined ngspice
v(out) using WaveDiff 69627cca, reference grid, no alignment, 1e-4
relative and 1 microvolt absolute. Count ordinal rising 1 V crossings
from 3 ns. Drift is signed change of lag per paired cycle. A lost
crossing in this window remains visible even when drift can be computed.
Rows include initialization. CPU seconds are single recorded runs under
variable load, including PD's DC sweep. These are not speedup estimates.

| Ring | Solver | Rows | CPU s | Rises | ps/cycle | RMS V | Misses |
|---|---|---:|---:|---:|---:|---:|---:|
| FD | ngspice | 3803 | 4.72 | 21/22 | 81.55 | 1.356 | 21827/25014 |
| FD | RSpice | 8909 | 22.59 | 22/22 | 41.88 | 1.236 | 21241/25014 |
| FD | guarded | 23185 | 48.25 | 22/22 | 0.52 | 0.053 | 14353/25014 |
| FD | charge only | 3965 | 9.72 | 21/22 | 73.16 | 1.374 | 21967/25014 |
| DD | ngspice | 3450 | 66.00 | 19/20 | 89.96 | 1.363 | 14171/16685 |
| DD | RSpice | 7049 | 35.06 | 20/20 | 55.56 | 1.299 | 13991/16685 |
| DD | guarded | 44195 | 120.36 | 20/20 | -2.40 | 0.205 | 10139/16685 |
| DD | charge only | 3786 | 20.50 | 19/20 | 69.33 | 1.360 | 14111/16685 |
| PD | ngspice | 6229 | 27.91 | 30/31 | 33.17 | 1.444 | 22491/25014 |
| PD | RSpice | 11134 | 46.69 | 30/31 | 33.36 | 1.441 | 22508/25014 |
| PD | guarded | 49435 | 145.92 | 31/31 | 0.095 | 0.099 | 14448/25014 |
| PD | charge only | 5238 | 38.20 | 30/31 | 54.61 | 1.317 | 21938/25014 |

Guarded voltage-only retries were 8092, 17882 and 19785 in FD/DD/PD
order, with zero charge retries. Charge-only retries due to charge were
1516, 1497 and 1881. This isolates the cost of guarding in our solver.
It does not establish identical device currents or step proposals across
implementations. Keep the voltage guard. No pointwise pass or faster
qualified configuration resulted. Next measure which voltage rows
constrain accepted proposals before changing error weights.

Reproduce from the artifact root using the ARCH-QUAL-088 flags and
Measure-Dynamic.ps1 with -Tools native and extra --soi-charge-lte
for the new d656dd4 runs. Reuse stock and guarded recordings, excluding
forecast and Gear3. The DD control is the earlier 7b25ed0 build.
Per-run times.csv records exact invocations and input and binary hashes.
Use a fresh output name for each replay.

~~~powershell
$r=$env:CODEX_ARTIFACT_ROOT
if(!(Test-Path -LiteralPath $r -PathType Container)){throw $r}
$p="$r/Spice-Gear3-7b25ed0"
$n="$r/Spice-Charge-d656dd4"
$wd="$r/Spice-WaveDiff-native-9977cfa/build/wavediff.exe"
foreach($k in 'fd','dd','pd'){
    $raw=@{fd='fd';dd='dd3';pd='pd-base'}[$k]
    $guard=if($k -eq 'dd'){"$r/Spice-Trend-594449b/control-dd"}else{"$p/solo-$k"}
    $run=@{Ring=$k;ReferenceRuns="$p/refs-$k";Guarded=$guard;ChargeOnly="$n/charge-$k"
           Refined="$r/Spice-Phase-9b91d09/refined/$raw.raw";WaveDiff=$wd}
    & ./v2/scripts/Compare-RingControllers.ps1 @run -Output "$n/score-$k"
}
~~~

For RingControllers.Tests.ps1 pass New-PesterContainer a Data hashtable
with Run set to the FD arguments above and Scratch to a fresh existing
artifact directory. Pester 5.7.1 passed 3/3. Pester JaCoCo reported
59/60 lines and 94/104 commands for Compare-RingControllers.ps1 only.
No branch, embedded C# or solver coverage measured here. A manual
mutation removing the fresh-output check failed the stale-output test.
Malformed hash tested, no randomized or fuzz run. StrictDoc 0.30.4
parsed all six requirement files.

### ARCH-QUAL-093 — identify limiting voltage rows

Base ec6306f, 2027-01-01. With --profile-transient inspect the transient
profile.voltage_limits array. Each nonzero row identifies its zero-based
signals index and name. Count only strict reductions of the growth/charge
ceiling when charge would accept. The largest normalized defect wins
(first index on ties). A measured limit at or below 90% of the interval
increments retry, otherwise kept. close_second counts either outcome
with a runner-up at least 90% of the winning normalized defect. These
are local decisions before forecast, contact or later step adjustments.
They need not equal final decisions in other modes.

Reuse ARCH-QUAL-092 inputs and the guarded flags without forecast or
Gear3. Run Measure-Dynamic.ps1 once per ring with -Tools native and
-Extra @('--soi-warm-start','--soi-certify','--soi-local-bypass','--soi-step-control').
See Spice-Node-ec6306f/guard-{fd,dd,pd} under the artifact root for
times.csv (exact commands, input and executable hashes), native JSON,
Arrow and limits.csv. Release CLI SHA-256
0878C8092837E0D7B21E715EC0A0BA148924A9FFA0EB290314A065E311407762.

| Ring | Accepted | Kept limits | Retry limits | Close second | Winning rows | NMOS body retries | PMOS body retries |
|---|---:|---:|---:|---:|---:|---:|---:|
| FD | 23184 | 23093 | 8092 | 2338 | 52 | 0 | 0 |
| DD | 44194 | 42160 | 17882 | 2028 | 154 | 15210 | 1890 |
| PD | 49434 | 48825 | 19785 | 6845 | 156 | 11257 | 6565 |

All retry sums matched voltage_only_retries. Every reported signal
matched its index. SHA-256 matched the ARCH-QUAL-092 guarded Arrow files
byte for byte, so the earlier WaveDiff results still apply. No new peer
or WaveDiff run. Single CPU seconds were 37.23, 113.84 and 144.92
under concurrent build/test load. No speedup claim.

DD and PD body rows also set 39368 and 42437 kept limits respectively.
The FD leader v(xinv1.xinv1.1) accounts for only 230 retries. Investigate
predicting the next floating-body defect before committing to a trial
width for DD/PD. Retain charge and voltage rejection criteria until
refined phase, RMS and work improve. No per-node tolerance exceptions.

The isolated driven FD pulse correctly produces zero voltage limits,
unlike the DD/PD fixtures with independent body nodes. An initial test
requiring positive counts for all three failed at 143. The corrected
paired tests compare every knot and value with profiling disabled.
A scratch clang-cl mutation counting retry as kept was detected at 143.
LLVM source coverage for analyses.cpp in the provider --parallel suite
was 61.87% lines and 56.17% branches. CLI serialization was exercised
by the three replays but excluded from coverage. Provider properties
include seeds 0xBDF391 and 0xB3A079. StrictDoc 0.30.4 parsed six files.
Release cmake --build (two jobs), ctest -j2 --timeout 3000 (20/20) and spice_v2_soi_charge_tests.exe with provider and corpus paths and --parallel passed.

### ARCH-QUAL-094 — body-only growth forecast (experimental)

Base 6a24ee1, Windows x64, MSVC Release. The optional
--soi-body-forecast uses the same signed trend and cubic interval
normalization as ARCH-QUAL-090, but only on explicit Body unknowns
from validated OSDI five- and six-node layouts. The p contact is
excluded. The guard still measures all voltages and charges on the
actual trial. Only a future increase may be reduced. History resets
and rollback are shared with the general forecast. Do not combine
both forecasts or use charge-only control. Reconstructed FD storage
has no mapped body voltage and falls back to ordinary guarded control.

Reproduce with Measure-Dynamic.ps1 using ARCH-QUAL-093 inputs and
-Extra @('--soi-warm-start','--soi-certify','--soi-local-bypass','--soi-step-control','--soi-body-forecast').
Artifacts under Spice-Body-6a24ee1/body-{dd,pd,fd} on E include the
commands and deck hashes in times.csv, profile JSON, Arrow, unaligned
WaveDiff output and phase JSON. CLI SHA-256
59AD6EF70A88DFB5A6C4F3A8D3063F987B9640AA5922665ED1203CDA6C0230CA.
Use the ARCH-QUAL-092 refined v(out) files and WaveDiff 69627cca
--spice candidate.arrow reference.raw --reference-grid --reference-signals
--endpoint-ulp --rel 1e-4 --volts 1e-6 --amps 1e-9 --threads 2 with
--json and separately --plot 'v(out)' for Measure-RingPhase. Refined
rising counts FD/DD/PD were 22/20/31. All three preserved them.
PD also ran 201 DC points, not scored here.

| Ring | Accepted / rejected | Newton | Device calls | CPU / elapsed s | Drift ps/cycle | RMS V | Misses |
|---|---:|---:|---:|---:|---:|---:|---:|
| FD | 23184 / 8092 | 108327 | 9761198 | 38.59 / 116.63 | +0.52235 | 0.05344 | 14353/25014 |
| DD | 44303 / 16827 | 208094 | 17420187 | 115.25 / 284.76 | -2.43536 | 0.20639 | 10140/16685 |
| PD | 49836 / 18620 | 242767 | 21206958 | 149.78 / 378.38 | +0.08142 | 0.10200 | 14407/25014 |

Against the ARCH-QUAL-093 guard, DD saved 5660 Newton iterations and
PD saved 3576. Both required more accepted steps and failed the RMS
ceiling. DD also failed drift. FD matched the control Arrow SHA-256.
No strict pointwise pass. Timings include concurrent jobs. No speedup
or new peer timing claimed. Keep this switch for diagnostic replay only.

A separate scratch build (midpoint.exe, SHA-256 4487ae65 prefix)
extrapolated the defect trend with weight 2h/(h+k) instead of one
for current and previous widths h,k. DD took 44502/17212 accepted/rejected,
209946 iterations, drift -2.44050 ps/cycle and RMS 0.20677 V.
PD took 49800/18330, 241968 iterations, drift +0.08627 and RMS
0.10183 V. Both failed RMS again. This variant was discarded.
Keep general forecasting for DD and plain guarded control for PD/FD.

Release CTest -j2 passed 20/20. The SOI provider suite with --parallel
passed under MSVC and LLVM, including property seeds 0xB3A079 and
0xBDF391. LLVM coverage for analyses.cpp was 62.14% lines and 56.85%
branches. The shared soi_voltage_lte.hpp measured 100% of both.
No CLI, loader or PowerShell coverage measured in this run. Three
invalid CLI combinations failed without output and a forecast replay
mislabelled as the guard was rejected. A manual mutation removing the
exclusive forecast check was caught at test return 125. No separate
fuzz campaign. StrictDoc 0.30.4 parsed all six files.
