# V2 qualification record, 2026-12-12

Windows x64, Core i5-10505. Base e8340148198d54a64c197354fc4c18314fb821c9.
Changes through cb765c5. The eleven ARCH-QUAL requirements remain Proposed.
This is the first measured pass across the six stages. No corpus-wide pass count is inferred.

## Where the evidence stops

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
