# Native BSIM1 DC facade

## Current verified standalone checkpoint

The current uninstrumented Windows x64 artifact is
`E:/Artifacts/Spice-bsim1-20261202-concurrent-production/code/spice_bsim1_ngspice47.dll`,
SHA256 `7575975fef1b870f290a9936c573046880a23352693e0bedd5e9cde690738236`.
MSVC19.44.35229 `/O2` passed 5,016 C assertions, 30 authored stock-ngspice bias
comparisons and three Rust tests. The maximum authored current difference is
5.7655417383563464e-11 A. These checks do not execute the original 501-point deck.

Callback/task metadata now initializes statically. Four direct C threads exercise
32 distinct handles; each handle still requires serialized access. The safe Rust
owner already serializes DLL use globally, so this is not an observed Rust-race
fix. Finite concurrent stress and source inspection are not a race proof; TSAN
was unavailable. Native currents remain unchanged; the true-Jacobian correction
described below remains in force.

Separate LLVM23.1.6 instrumentation measured provider lines136/172 (79.07%) and
branches172/292 (58.90%). Reused glue has0/6 lines and0/12 branches: combined owned
C coverage is136/178 (76.40%) and172/304 (56.58%). Vendor code is excluded. Coverage
uses a separate compiler/build; the ordinary DLL has no coverage instrumentation.
See `evidence/bsim1-model-only-20261202.json` for bounded evidence and limitations.
Earlier sections retain historical attempts and superseded hashes. Product
integration and full original-deck agreement remain open.

This is a trusted, model-only Windows x64 provider using ngspice47+ BSIM1 level4
from source commit e8285746c73a8229cf922487c8ccfcf6bea61bce. No RSpice source is
copied. No foreign parser, sparse solver, Newton solver or analysis runtime is
linked. The small two-coordinate solve in proof.c is a standalone test fixture.

The ABI retains full native D/G/S/B plus drain/source prime coordinates. RSH35
and default NRD=NRS=1 require six nodes. W/L are metres; TOX/DL/DW are micrometres.
The native scalar catalog and exact REAL/INTEGER/FLAG kinds are exported; XPART is
a flag, TEMP is real. Seed all four bias states on every call, disable bypass,
and refuse native limiting that changes the supplied bias. Current is entering
each ordered local node; Jacobian is full row-major dF/dV. Caller serializes calls.
Only DC is advertised: charge, AC, transient and noise are unavailable.

Pinned B1 stores model TEMP but its equations do not read B1temp or CKTtemp.
Operating temperature is validated and retained at the boundary without inventing
new temperature scaling. CONSTvt0 and native junction Gmin conventions remain.

Build.ps1 verifies the pinned source and clean input files, stages upstream notices,
COPYING, sources and provenance under a fresh E: artifact directory, and compiles
with MSVC /O2 or clang-cl /O2 with LLVM instrumentation. /O2 is the MSVC speed
optimization setting, not a claim that SIMD or Linux qualification was measured.
Reuse existing HostTools.ps1 and the minimal Bsim482 ngspice headers/configuration.

Example on the verification machine, from the checkout root. Other machines must
provide their existing pinned source, corpus and oracle paths:

```powershell
$ErrorActionPreference='Stop'
$repo=(& git rev-parse --show-toplevel).Trim()
if($LASTEXITCODE){throw 'Run from the Spice checkout'}
$source='J:/dev/ngspice-ngspice'
$artifacts=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
$deck=Join-Path $artifacts 'RSpice-inspection-20261108T032637Z/source/tests/ngspice/bsim1/test.cir'
$oracle=Join-Path $artifacts 'Spice-RSpice-parity-20261108T054942Z/console-oracle/ngspice_con.exe'
foreach($path in @($repo,$source,$artifacts)) {
 if(!(Test-Path -LiteralPath $path -PathType Container)){throw "Missing $path"}
}
foreach($path in @($deck,$oracle)) {
 if(!(Test-Path -LiteralPath $path -PathType Leaf)){throw "Missing input $path"}
}
$build=Join-Path $artifacts ('Spice-bsim1-'+[guid]::NewGuid().ToString('N'))
& (Join-Path $repo 'evaluation/Bsim1.Kernel/Build.ps1') -SourceCheckout $source -Output $build
& (Join-Path $repo 'evaluation/Bsim1.Kernel/Test.ps1') -Build $build -Deck $deck -Oracle $oracle
# Optional coverage uses another fresh output and the explicit -Coverage switch.
```

## Historical initial evidence, superseded by review correction below

Raw: E:/Artifacts/Spice-bsim1-20261202-evidence. Final source correspondence was
rechecked against build-manifest.json (provider.c, provider.h, ngspice_glue.c).
Final provider SHA256 ABEFDBADE7824090B9CAAE6CEC813FE43E03BFC5866967A0E78B989AED0C3D65.
provider.c SHA256 be0a0c58f58ae34eacae18c3c627614af1a21f2bf4389de52b7e45fb5abc8326.
Compiler clang-cl23.1.6; C /O2. MSVC /O2 also built the preceding physical probe.

- proof.c: 1091 assertions pass, full six-node topology/resistor current, all36
  finite-difference derivatives, KCL, invalid scalars, nonfinite bias, capacities,
  PMOS reflected polarity, temperature input80C and64 seeded repeatability/KCL
  samples (LCG seed20261202, not an established-framework fuzz qualification).
- Thirty actual independent stock ngspice currents, six gate by five body biases,
  agree within authored absolute1e-9 A bound. Maximum absolute error
  5.7655417383563464e-11 A; stock stopping differences retained in raw tables.
  This is NOT the unchanged501-coordinate original or a frozen-cohort gain.
- LLVM owned provider.c line127/163=77.91%, branch160/284=56.34%. Reused glue0/6
  lines and0/12branches; combined127/169=75.15%,160/296=54.05%. Model/vendor,
  other runtime, Linux, and solver integration excluded.
- Two explicit scoped C source faults compiled and caught on intended assertions:
  flipped published-current sign fails external resistor-current check; removed
  voltage finiteness guard fails exact INPUT-status check. This is a bounded fault
  campaign, not exhaustive mutation qualification. First fault-build attempt had
  missing intermediate objects; retained as infrastructure failure, then full
  source rebuild retry executed successfully and caught the fault.
- E-only Rust safe owner adaptation builds offline and passes1 malformed-unit and2
  actual-module integration tests. Full catalog, XPART numeric1.0, six-nodeDF,
  polarity, bad geometry/unknown fields, and4threads x16 serialized clone calls.
  Rust1.99.1, LLVM23.1.1; instrumented owner112/130lines=86.15%. Rust branch coverage
  unavailable (0 instrumented branches); C and Rust scopes are separate.
- Real StrictDoc0.30.4 parsed docs/bsim1-runtime.sdoc:1new document,4new Draft IDs
  BSIM1-DC-001..004. Global identity/parent gate and acceptance closure are separate.

The safe owner remains E-only until the concurrent product source freeze ends.
See raw integration-delta.md for complete source-inspected integration recipe.
No production runtime, original501point deck, GPU, Linux, dynamic-model,
performance improvement, full fuzzing or complete model qualification claim.

## Historical first review correction

The initial physical-Jacobian claim was incomplete: default Gmin1e-12 and the old
absolute1e-7 derivative tolerance masked a native historical Newton approximation.
Pinned b1ld.c:669-670 forms ceqbs/ceqbd using (gb?-Gmin)*vb? although cb? already
contains Gmin*vb?. Therefore F=rawY*V-rhs contains TWO M*Gmin junction contributions,
while rawY contains ONE. F remains byte-for-byte reconstructed from the unmodified
native stamp. Only after computing F, the facade adds the missing analytic
M*Gmin symmetric body-to-drain-prime and body-to-source-prime derivatives to G.
The ABI promises true dF/dV, not the historical upstream Newton approximation.
This changes the published Jacobian, not native model equations or native F.

The old DLL fails the new M2/Gmin1e-4 finite-difference test before the correction.
Earlier instrumented evidence: E:/Artifacts/Spice-bsim1-20261202-reviewfix.
Its DLL SHA256 is BAE108BA2E0BBBE76A6A80FE46C781E25CB3B3E458754E4720B47F64BDD0E46D.
That module superseded the initial attempt; the current uninstrumented artifact
is identified at the top of this document.

- 1664 C assertions pass, including all36 M2/Gmin1e-4 derivatives at tighter
  1e-9+1e-5*abs(df) bounds, M2 external series-resistor law,4/5/6node profiles and
  entire F/G sentinel-array preservation after INPUT, BUFFER and native MODEL
  failures. A finite body1e200 actually enters the native model and faults its
  diode exponential; malformed length/NaN are separately rejected before entry.
- All30 stock authored bias comparisons retain maximum5.7655417383563464e-11 A.
- Corrected owned provider137/173lines79.19%,170/292branches58.22%; reused glue
  0/6lines and0/12branches. Combined137/179lines76.54%,170/304branches55.92%.
  LLVM23.1.6 /O2, final C/H source matches copied compiled build manifest.
- The missing-analytic-Gmin fault (extra=0) compiles and is caught specifically by
  the new nontrivialGmin/M2 derivative assertion. Initial two fault results above
  remain historical, not reruns on this corrected source.
- Current E-only Rust tests pass1unit+2integration tests with the corrected DLL.
  The recovery test now requires Error::Native{code:5} from finite body1e200, then
  a clone and original reproduce the previous valid currents through handle
  recreation. It no longer equates pre-native validation with native recovery.

No original501point/product/GPU/Linux qualification is implied by this correction.

## Pinned thermal convention correction (current)

The earlier rounded CONSTvt0=.02586419V was not the pinned ngspice convention.
Current provider initialization uses the exact pinned const.h macros, matching
src/main.c:491 and src/sharedspice.c:218: CONSTboltz*REFTEMP/CHARGE, namely
1.38064852e-23*(27+273.15)/1.6021766208e-19 = .025864917007157463V. CONSTroot2
likewise uses pinned CONSTsqrt2. This retains historical constants; it introduces
neither modern NIST values nor a new temperature scaling law. B1ld.c uses vt0 in
both junction current/derivative laws and limiters (lines361-393).

The old7575module fails the new independent forward-body0.6V/RSH0/Gmin0/M1
regression. At D=S=0, both native saturation currents floor at1e-15A, giving the
independent body current2e-15*(exp(.6/vt0)-1). The old rounded convention changes
this nonzero current by about0.065%, which existing reverse-body bias checks with
an absolute1e-9A bound could mask. The new check also tests body conductance.

Current production: E:/Artifacts/Spice-bsim1-20261202-thermal-production.
Uninstrumented MSVC/O2 module SHA256
D22C2CA320D878E38C10ABE7DAF8FD86C473727F74C044A20CD54AC0AE8C7790.
5114C assertions pass (including direct4thread32context stress). Actual30stock
bias comparisons pass with max8.347623234875512e-12A. Separate actualstock thermal
probe body2.374392579174149e-5A versus native2.3743925791741343e-5A differs by
1.4568966692773966e-19A within authored1e-17A bound; RAW/probe retained. Three
existing Rust owner tests reran against this new DLL from their recorded binaries;
no Rust source was changed. Existing Rust global lock already serialized creation;
static C frontend/task initialization separately avoids concurrent shared writes
for direct distinct-handle C callers. Finite stress/source review is not a TSAN proof.

Separate fresh LLVM23.1.6 coverage: E:/Artifacts/Spice-bsim1-20261202-thermal-coverage.
Provider136/172lines79.07%,175/292branches59.93%. Reused glue0/6lines and0/12branches;
combined owned136/178lines76.40%,175/304branches57.57%. Vendor and product excluded.
The fixed-fixture comparator remains separately qualified by27Pester contracts,
40/40executablelines and110/110commands; Pester branch coverage is unavailable.

All earlier DLL hashes in this document are historical. The current result still
does not qualify the unchanged501point original, a frozen-cohort gain, GPU,
Linux, dynamics, generalized model behavior or complete race freedom.