# V2 qualification record, 2026-12-12

See the [analog and pole-zero replay](analog-replay.md) for ARCH-QUAL-023/024.

See the [prioritized gaps and charge verification](qualification-priorities.md) and the [later bias-grid and adaptive refinement results](bsim-bias-grid.md)
for the revised BSIM profiles, RC scaling and measured body-bias discrepancies.
Both profiles pass the original 96 current checks and 80 zero-drain conductance
checks with one-sided refinement. Level 49 has a separate derivative discontinuity
at zero body bias. See the bias-grid record for the exact scope.

Windows x64, Core i5-10505. Base e8340148198d54a64c197354fc4c18314fb821c9.
Changes through cb765c5. The eleven ARCH-QUAL requirements remain Proposed.
This is the first measured pass across the six stages. No corpus-wide pass count is inferred.

## Follow-up on numerical and device qualification

Tested through 6d142f6, including ede933a. CLI SHA-256
7A22CE115F06C2258F3E2004D8CFE89364F7EF44153F53B09C026DB1B36DF26A.
The following results supersede the initial adaptive and MOS observations below.

### ARCH-QUAL-007 and 008 · Transient

The default fixed run remains unchanged. For adaptive linear circuits, start
inside each source segment and limit growth until a slope is available.
The quadratic through the previous, current and proposed samples estimates
the error of linearly interpolating the midpoint. Its magnitude is
|Δx_new − (h_new/h_old)Δx_old| h_new / [4(h_old + h_new)].
Use the larger of this estimate and the integration estimate. It is a local
smoothness estimate, with no guaranteed global bound. A trial that also used
it for nonlinear devices failed the SCR latch regression at its switching
edge. Preserve the prior nonlinear policy pending event localization.

On the unchanged RC fixture, over 86 reference times, all input voltages
passed. The peak of each signed error component is reported independently.

| Profile | Samples | Peak integration contribution | Peak interpolation contribution | Peak output difference vs ngspice | V/I failures |
|---|---:|---:|---:|---:|---:|
| Fixed | 71 | 755.1 µV | 11,288.7 µV | 10,851.1 µV | 40 / 85 |
| Adaptive | 160 | 112.9 µV | 281.2 µV | 413.4 µV | 39 / 73 |

The stock ngspice result deviates from the closed form by up to 241.6 µV.
Comparing the exact solution to that reference fails 45 voltage and 72 current
points under the original bounds. A diagnostic copy with RELTOL=1e-8,
ABSTOL=1e-13, VNTOL=1e-11 and .tran 0.1 7.0 0 0.001 gave 7,055 ngspice
points, zero voltage/current violations against the closed form and peak
voltage error 50 nV. No original-deck credit. The refined check evaluates
ngspice against the analytic solution only.

Reproduce with scripts/Measure-RampError.ps1 using -Engine, -Ngspice, -Deck
and -Output pointing to a fresh empty directory. The script reports
discrepancies as data. Its exit code alone cannot establish agreement.

### ARCH-QUAL-006 · Reduced native MOS

The coefficient multiplying drain bias now includes ETAB × Vbs. ETAB defaults
to zero to preserve the reduced profile. LETAB, WETAB and PETAB use existing
BINUNIT geometry. The body voltage retains its dual-number derivative.
RSpice 29c28a0 classic/current.rs was a guide to the body-bias term.
The native model retains its own length factor. The source inventory now flags
408 BSIM names for investigation, with 25 explicit comparisons and two rejections.

Compare the public tests' DC sweep at Vd=1 V, Vg=0.8 V, Vs=0, W=2 µm,
L=0.18 µm, oxide 4 nm, VTH0=0.4 V and ETA0=0.08. Change ETAB from 0 to
−0.07/V. At Vb=−0.4 V the magnitude of drain current increased by 6.899 µA
in V2 for both levels, versus 6.043 µA for ngspice level 49 and 0.755 µA
for level 54. All changes vanished at Vb=0. The reduced models share this
equation and lack quantitative agreement. ngspice selected default model
versions and warned about zero junction perimeters for level 49. Use TOX for
49 and TOXE for 54. Exclude the earlier level 54 TOX probe, which ngspice ignored.
The derivative check uses centered ±10 µV perturbations around −0.2 V and
the real part of the 1 Hz AC response. Full compact-model fidelity stays open.

### Follow-up verification

MSVC Release CTest 19/19, public checks 117/117 including a paired ramp,
seeded fuzz 0x5EED2026, managed tests 137/137 with the same coverage counts
as below. StrictDoc parsed six files, 85 unique IDs and 106 resolved links.
The CLI tests detected two targeted mutations, dropping ETAB and reversing
the linear-network condition. A separate constant-false mutant was rejected
by /WX for C4127 and earns no detection credit.

LLVM 23.1.6 clang-cl /Od /MD /DNDEBUG /std:c++latest with
/clang:-fprofile-instr-generate and /clang:-fcoverage-mapping compiled the
three changed translation units against the existing Release CLI object and
libraries. Run tests/Qualification.ps1 with LLVM_PROFILE_FILE set to a unique
directory plus %p.profraw. Merge with llvm-profdata merge -sparse and use
llvm-cov report on the three sources. 52 profiles, 117 passing assertions.
The earlier Microsoft collector emitted no results.

| CLI-only native coverage | Lines | Branches |
|---|---:|---:|
| analyses.cpp | 71.79% | 54.48% |
| semiconductor_devices.cpp | 24.36% | 17.65% |
| spice_parser.cpp | 18.16% | 10.59% |
| Combined | 2,202 / 9,758 | 1,097 / 8,196 |

Evidence under the existing E: run root includes transient-next/linear-tests.log,
ramp-verified, refined-rc, etab-ref, native-clang-rc/coverage.txt and results-rc-verified.
Next separate the compact-model profiles with independent DC and AC bias grids,
and measure adaptive refinement over multiple time constants. Avoid tuning
the controller to a particular ngspice time grid.

## Where the initial evidence stops

| Stage | Evidence and change | Open exit criteria |
|---|---|---|
| 0 · Trust the test · 003, 008, 009 | Fixed the dense matrix write for MSVC /WX. The public numeric CSV comparator checks names, shape, finite numbers and bounds. SDK compares axes and samples. Requested missing OP references fail verification. | A shared comparison implementation, explicit axis policies across formats, runtime checks for every missing-oracle path and KLU builds remain open. |
| 1 · Preserve intent · 001, 002 | Translate direct analysis commands in control blocks at the parser boundary. Reject unsupported commands and incomplete blocks. A control AC request now returns its three frequencies. Nested DC exports six rows with both axes and signed current. Reject a flat CSV for multiple requests or scenarios. | Ordered lossless result sets across CLI, ABI, SDK and UI. A JSON summary cannot replace complete repeated waveforms. Complex control flow stays unsupported. |
| 2A · Semantics · 004, 005 | Bind omitted pulse timing to the analysis for voltage and current sources. Parallel subcircuit M scales supported elements with a separate rule for declared parameters. Test 1/(1+M) for M of 1, 2, 5 and 10 and two levels of capacitor scaling. | Verify declared M, device scaling, explicit zero edges, changing live step sizes, other dialects and energy equivalence independently. |
| 2B · Numerics · 007, 008 | Separate node and branch absolute LTE scales. A 500 fs run reaches its final sample. An unsatisfied minimum step now rolls back and fails without publishing a partial result. The SCR latch rejects a 1 ns floor and resolves with 337 samples at 10 ps under unchanged error tolerances. | Establish typed scales for all internal states, startup accuracy, stiff ladder and RLC error budgets, and replay equivalence across solvers. |
| 3 · Device qualification · 006 | Reject nonzero native BSIM IGCMOD and IGBMOD. Retain the original card as a negative test and isolate geometry with leakage disabled. | No tunnelling equations added. Trace each physical parameter through DC derivatives, AC phase, stored charge, geometry and temperature. |
| 4 · Analyses and product · 002, 010 | Public CLI checks ten complex points against 1/(1+jωRC), both nested sweep axes and all sampled RC points against the ramp solution. Native live and managed integration suites ran. | Independent noise and sensitivity references, end-to-end waveform retention, locked learning workflows, browser, MCP and cross-client parity still need explicit qualification. |
| 5 · Performance · 011 | The ladder comparison below includes all node voltages and end-to-end process times. | Grids, transistor arrays, mixed and live workloads, peak memory, stage timings, KLU, RSpice and BetterSPICE comparisons remain open. DEV-GPU-001 remains gated. |

The source inventory scans the literal MOS fallback lists and earlier key comparisons.
Of 60 unique L123 keys, 55 appeared only in the list and 5 had a matching comparison.
Of 435 BSIM keys, 409 appeared only in the list, 24 had a comparison and two
have explicit nonzero rejection. These are triage counts. The scan cannot establish
whether aliases, bins or downstream equations implement a parameter.

## Transient discrepancy to resolve first

RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074, tests/ngspice/general/rc.cir,
SHA-256 5B2301EB21382BFE972AAD0959661352F9FAED1B2C933378F2FF9E5C104872CE.
Previously the short PULSE stayed at zero. At 7 s V2 now reports 0.999045715587466 V
and ngspice 47+ reports 0.9990462599012182 V. V2 produced 71 samples.
Linear interpolation at the 86 ngspice times, using 1 µV or 1 nA plus
0.0001 times the absolute reference, failed 0 input, 40 output and 85 signed
source-current points. Peak absolute differences were about 0.01085 V and 0.01085 A.
The adaptive flag gave byte-identical CSV with zero rejections. This remains a failed
original-default comparison. Separate early integration error from interpolation
error with independent ramp solutions at internal and requested times before
changing controller policy. Keep original inputs and bounds frozen.

## HeapForge decision

Retain the standard mixed-event queue and the sorted analog breakpoint cursor.
The indexed HeapForge queue supports updates and erasure that the current push/pop
path does not use. Reopen the decision with actual cancellation and rescheduling
traces if that changes. No production dependency added.

The optional benchmarks/queue_screen.cpp ran against local HeapForge fdfd52f
with unrelated working changes. Header SHA-256 B83410C6796CEB6C70D6D4C4A4C520312EC98B86F12E3E2460A37AB2B1A0109D.
One warmup and five alternating trials of 100 batches of 4,096 inserts and removals.
Every checksum was 1325462707664977921. Indexed four-way median 61.488 ms,
standard median 19.017 ms. An earlier screen measured 53.667 and 17.393 ms.
This tests packed integer keys, without the full event payload or arbitrary deletion.

## Ladder timings

Series 1 Ω ladder with 1 mA injection. Check every V(k) against 0.001 k V
within 1 µV. Three warmups and 20 alternating measured pairs per size.
All 138 processes passed. Wall times include startup and format-specific output
(V2 CSV and JSON, ngspice ASCII RAW and log). Verification runs outside the timer.
The bracket gives the sixth and fifteenth ordered paired ratios, a nominal 95.86%
sign interval for the median assuming independent continuous pairs. Shared machine
activity and different output formats limit interpretation.

| Nodes | V2 median ms | ngspice median ms | Median V2/ng paired ratio [interval] | Peak V2 error V |
|---:|---:|---:|---:|---:|
| 1,000 | 327.87 | 322.84 | 0.983 [0.881, 1.197] | 1.03e-12 |
| 3,000 | 327.27 | 366.10 | 0.910 [0.803, 0.983] | 2.48e-11 |
| 10,000 | 355.86 | 439.68 | 0.805 [0.728, 0.991] | 1.53e-10 |

Benchmarked V2 SHA-256 FFEB6E104A1304D9076ED5BFAB5E5185CBC6E482B302EA965E5F6078794A80CD
before the final transient-only changes. Final CLI 737F8297516E6EC39637588A2512EA207D6602DEBA62D30FBAD6E14FDA6F2621.
ngspice 12BC57018AA5142D28065704D09BC6B06DA2A3886F7864CA042ED4824CCF910F.

## Verification and reproduction

MSVC 19.44.35229 Release /O2 /W4 /WX /std:c++latest, Ninja, built-in SparseLu.
CTest passed 19/19 groups including 84 public checks. The bounded malformed-input
suite uses 0x5EED2026 and its XOR with 0xA5A5A5A5. One targeted C++ mutant
replaced header equality with equal header counts. The renamed-signal control killed it.
No broad mutation campaign, native coverage, dedicated libFuzzer run or Linux run.
.NET SDK 11.0.100 passed 137/137 with zero reported skips after copying two
co-simulation fixtures into external output. Coverlet 6.0.4 measured 17,611/19,990
lines and 5,864/8,580 branches across Spice.Cameo, Spice.Ir, Spice.Schematic and
Spice.Sdk. Spice.App is outside this report. StrictDoc 0.30.4 SDReader parsed
six files with 85 unique UIDs and 106 resolved parent references.

Use a developer PowerShell with the V2 submodules initialized, pwsh and SDK 11.
Set V2_ROOT, NGSPICE_EXE and HEAPFORGE_ROOT to existing local paths. Use
a new output directory outside the source tree. These commands reproduce the
main checks with independent installation paths.

~~~powershell
$v=$env:V2_ROOT
$root=$env:CODEX_ARTIFACT_ROOT
foreach($d in $v,$root,$env:HEAPFORGE_ROOT){
    if(!(Test-Path -LiteralPath $d -PathType Container)){throw $d}
}
if(!(Test-Path -LiteralPath $env:NGSPICE_EXE -PathType Leaf)){throw 'ngspice'}
$o=Join-Path $root ("Spice-check-"+[guid]::NewGuid().ToString('N'))
if(Test-Path -LiteralPath $o){throw $o}
New-Item -ItemType Directory -Path $o | Out-Null
if(!(Test-Path -LiteralPath $o -PathType Container)){throw $o}
Set-Location -LiteralPath $o
$env:TEMP=$env:TMP=$env:DOTNET_CLI_HOME=$o
$env:NUGET_PACKAGES="$o/packages"
$env:NUGET_HTTP_CACHE_PATH="$o/http"
$ErrorActionPreference='Stop'
$PSNativeCommandUseErrorActionPreference=$true
cmake -S $v -B "$o/b" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$o/b" -j 3
ctest --test-dir "$o/b" -j 2 --output-on-failure --timeout 120
$env:PATH="$o/b;"+$env:PATH
dotnet test "$v/dotnet/Spice.Tests/Spice.Tests.csproj" --artifacts-path "$o/net" --results-directory "$o/results" --collect:"XPlat Code Coverage" -m:3 -- DataCollectionRunSettings.DataCollectors.DataCollector.Configuration.Include="[Spice.*]*"
& "$v/scripts/Inventory-MosParameters.ps1" -Output $o
cl /nologo /O2 /EHsc /std:c++latest /W4 /WX "/I$env:HEAPFORGE_ROOT/cpp/include" "$v/benchmarks/queue_screen.cpp"
& ./queue_screen.exe
& "$v/scripts/Measure-Ladder.ps1" -Engine "$o/b/spice_v2_cli.exe" -Ngspice $env:NGSPICE_EXE -Output $o
~~~

Local evidence directory Spice-gates-1797101399296 on E: contains ctest5.log,
final-dot.log, results-final, model, rc, rc2, ladder, mutant and queue-final.
Raw data stays outside Git.

## Nonlinear deck iteration limits and nominal diode voltage

ARCH-QUAL-020 and 021, base 4ef2267, Windows x64, MSVC 19.44 Release,
built-in solver (KLU unavailable). Tests in Qualification.ps1,
m2b_parser_lte_cli_tests.cpp and m2i_live_engine_tests.cpp exercise parsed
limits via CLI, checkpoint and C API. Each omitted deck limit defaults to
100 per Newton attempt. Direct C++ clients without a separate step limit
keep their existing common limit. A live session takes options on creation.
This evidence does not cover replacing options during a hot swap, RF,
mixed signal, device-wide GMIN or full temperature behavior.

Use the diode-ramp fixture from Qualification.ps1, with title "Diode ramp",
and run spice_v2_cli run ramp.cir --csv final.csv --json final.json.
For ngspice-47+ set SPICE_ASCIIRAWFILE=1 and run
ngspice_con -n -b -r ramp.raw -o ramp.log ramp.cir. No spinit was found.
The previous CLI failed at ITL1=1 ITL4=100 despite UIC, and passed with
limits reversed. The fix reverses those outcomes. A single manual mutant
routing ITL1 to both phases failed the positive ramp with exit 4.
Once runnable, the old nominal diode voltage gave 0.629146654 V at 1 us.
Resolving kT/q at 300.15 K gives 0.629440911 V against 0.629440736 V
from ngspice. Endpoint acceptance is 2 uV plus a separate 100 pA KCL test.

Linear interpolation of 61 original ngspice samples onto 11 batch times
in range (10 live checkpoint times, excluding t=0 outside reference)
gave peak output and source-current differences of 209.096 uV and
209.096 nA at 600 ns. In a separate diagnostic changing only reference
TMAX to 1 ns, 1,007 reference rows gave 0.631 uV and 0.631 nA peak
batch differences. The tighter result does not replace the original.
A separate System.Random(20261214) screen used 16 successive triples
Next(-40,126) for equal TEMP/TNOM in Celsius, Next(1,4) for emission
factor and Next(35,60)/100.0 V DC drive with the same resistor and IS.
All satisfied Shockley KCL within 100 pA, worst 2.32e-14 A.

Evidence under E:/Artifacts/Spice-V2-itl-4ef2267-a. SHA-256 values:

- CLI 659667659B3925B025822A589DC178787459721F5B25A18B136B9DE486C8EE8E
- ngspice 12BC57018AA5142D28065704D09BC6B06DA2A3886F7864CA042ED4824CCF910F
- ramp.cir CF11E6BF57492846CDF0C9167E2AEFEEB3389DC9CF7BFACB5049268E5B50BB12

LLVM 23 clang-cl /Od /MD /DNDEBUG /std:c++latest with
/clang:-fprofile-instr-generate /clang:-fcoverage-mapping, linked to
Release libraries (LNK4098 runtime library warning). llvm-profdata merge
-sparse and llvm-cov report on 192 CLI profiles from Qualification.ps1
plus startup and checkpoint probes measured analyses.hpp/cpp,
live_session.cpp, main.cpp and spice_parser.cpp only. Lines 3265/11460
(28.49%), branches 1897/9642 (19.67%). C API and other libraries unmeasured.

CMake Ninja Release build with four jobs (three on incremental rebuild),
ctest --test-dir b -j 2 --timeout 300 --output-on-failure passed 19/19
including 2,081 public CLI assertions, 3,000 mutated decks and 1,500
SPEF/expression cases with C ABI checks (base seed 0x5EED2026).
StrictDoc 0.30.4 SDReader parsed all six V2 documents.

## Explicit junction GMIN and original corpus replay

ARCH-QUAL-022, baseline 21c120c. Windows x64 MSVC 19.44 Release, built-in
SparseLu available, KLU absent. Bind explicit nonnegative GMIN in siemens
once after deck expansion. It stays in junction current and slope through
final convergence. The artificial Newton diagonal conductance still goes
to zero. No extra path goes to ground. Omitted GMIN preserves the prior
native defaults (including 0 S for a parsed diode). An explicit model
GMIN on a diode wins, including zero. Area does not multiply the shunt.
The ngspice probes distinguish M=2 on level 1 MOS and standalone diode
from M=2 on bipolar, JFET, MESFET and reduced BSIM3/4 junctions. No claim
for power devices, OSDI, SOI, VBIC or arbitrary compact model revisions.

At -1 V and 1 µS, a reverse-biased JFET gate with M=2 went from
2.00000012 pA to 4 µA, including both junctions. On the combined test,
36 signed real source currents (OP and 1 Hz AC, six sources at each of
MOS levels 1, 49, 54) matched ngspice-47+ within 1 pA, maximum 40.1 fA.
AC imaginary components were not compared. Standalone tests check
unchanged resistor current, hierarchical scaling, overrides, batch/live
transient current, scalar and batched arrays and malformed input.
A manual mutant removing the base-collector shunt was caught at 2 µA
instead of 4 µA. StrictDoc 0.30.4 parsed all six V2 documents. CTest
passed 19/19 (2,081 public assertions, 64 junction checks plus a rejection,
3,000 mutated decks and 1,500 SPEF/expression cases with C ABI checks,
base seed 0x5EED2026). The final standalone rerun added three size checks
(3, 4 and 9 parallel devices), passing 67 checks and one rejection.

### Original corpus

RSpice 29c28a022625fd7cc2c56ead1cce2d3066663074, all 113 .cir files in
tests/ngspice. Native exit status, 26 JSON files and 14 single-analysis
CSVs were unchanged across builds. No gains and no observed regressions.
The 26 successful processes include implicit OP and control decks. Do
not infer complete analysis coverage from that number.

| Outcome | Baseline | With GMIN |
|---|---:|---:|
| Compared and agreed | 2 | 2 |
| At least one mapped signal mismatched | 11 | 11 |
| No single CSV for a multi-analysis result | 10 | 10 |
| Native success without a usable oracle | 3 | 3 |
| Parse or validation error | 83 | 83 |
| Solver error | 4 | 4 |

The two complete real plots are mes/subth.cir (366 DC values) and
resistance/res_simple.cir (118 transient values). Check every reference
point on the native axis by linear interpolation at 1 µV or 1 nA plus
1e-4 times reference magnitude. Mismatches include partial maps with
unmatched internal vectors. Only a complete reference map earns agreement.
The oracle had 106 zero exits, three errors and four 30-second timeouts.
A zero exit without RAW is unavailable. External ngspice ran once on
the same inputs. The native rerun reused those references by input hash.
A launch during linking hit a sharing violation and was excluded entirely.

All 19 explicit global GMIN decks fail before stamping: 18 require SOI
levels 55–57 and vbic/FG.cir requires an unsupported BJT level. Separate
execution failures remain in general/mosmem.cir, both fourbitadder paths
(Newton) and polezero/simplepz.cir (source selection).

### Reproduction

Use a reviewed disposable corpus copy on the artifact drive since ngspice
executes control scripts and can create files alongside inputs. Supply
absolute paths in PowerShell from the repository root, with an existing
writable run directory, original and rebuilt CLI paths and ngspice console.
The runner uses two workers and a 30-second timeout per invocation.
Only use fresh output children. Run the build to completion before replay.

~~~powershell
foreach($dir in $run,$corpus,'v2/scripts','v2/tests'){
    if(!(Test-Path -LiteralPath $dir -PathType Container)){throw $dir}
}
$env:TEMP=$env:TMP=$run
& ./v2/scripts/Run-OriginalCorpus.ps1 -Corpus $corpus -Engine $oldCli -Output "$run/before" -Ngspice $ng
& ./v2/scripts/Run-OriginalCorpus.ps1 -Corpus $corpus -Engine $cli -Output "$run/final"
foreach($phase in 'before','final'){
    & ./v2/scripts/Compare-OriginalCorpus.ps1 -Run "$run/$phase" -Reference "$run/before"
}
& ./v2/tests/JunctionGmin.ps1 -Engine $cli -Output $run -Ngspice $ng
~~~

Build with CMake Ninja Release -j 4, ctest --test-dir b -j 2 --timeout 600
--output-on-failure. Local E:/Artifacts/Spice-V2-gmin-21c120c SHA-256:

- baseline 659667659B3925B025822A589DC178787459721F5B25A18B136B9DE486C8EE8E
- CLI 2313B7D548223F76094B0898D62B32A97FBF3DFDF5D52B8905F92BE63F2F64BC
- ngspice 12BC57018AA5142D28065704D09BC6B06DA2A3886F7864CA042ED4824CCF910F
- final/comparison.csv A4F0E9CE0709F8B4E1CCF0C06C4F6E863E21DE4294DF3F9DC09A213CE0C824AB

Coverage from 19 JunctionGmin CLI profiles using LLVM 23 clang-cl /Od
/MD /DNDEBUG /std:c++latest /clang:-fprofile-instr-generate
/clang:-fcoverage-mapping, llvm-profdata merge -sparse and llvm-cov
report on circuit.cpp, semiconductor_devices.cpp, simd_device_banks.cpp,
live_session.cpp, physical_audit.cpp and spice_parser.cpp. Lines 3743/13228
(28.30%), branches 1626/10588 (15.36%). The mixed Release library link
warned LNK4098. No coverage measurement of headers, scripts or other targets.
