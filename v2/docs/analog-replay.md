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
