# ABI3 accepted-prefix cache verification

This is model-boundary and bounded authored-runtime evidence, not complete
original-deck agreement. ABI1/ABI2 reports retain their historical scope.

The production module is
`E:/Artifacts/Spice-ltra-cache-abi3-freeze-20261202T085050Z/code/spice_ltra_history.dll`,
SHA-256 `223ff64dba9984dd2413934d31764bb4f3ab6d953503c5a15832b68612daab19`.
Its build manifest binds exact ABI`0x00030000`, owned C/headers and unmodified
ngspice source pin`e8285746c73a8229cf922487c8ccfcf6bea61bce`. Modified BSD notices
and copying terms remain in the build and repository. No RSpice code is reused.

The C proof checks17408 bitwise/status comparisons against the same module's
stateless full replay,17408 exact retained-capacity/sample/peak identities and
2657 lifecycle assertions. Cases include LC/RLC/control profiles, repeats,
rejected candidates, temporary midpoint branches, shorter/changed prefixes,
malformed input and800 matched-line physical points. This is a finite campaign.
Raw manifests and commands are in the module build directory's HANDOFF.md and
native-freeze-evidence.json.

Five current Rust owner tests pass with explicitly selected ABI3 and historical
ABI2 modules. They check cached/reference matrices/RHS, rejected-trial stability,
malformed-history allocation stability, current allocation reporting, delayed
events, biased history,300 samples and actual old-major refusal. The default
suite explicitly ignores provider-dependent tests. Reproduction from the
checkout uses a fresh trusted build and explicit environments:

```powershell
$repo='J:/dev/spice-deck-next'
if(!(Test-Path -LiteralPath $repo -PathType Container)){throw 'Missing checkout'}
Set-Location -LiteralPath $repo
$env:CARGO_TARGET_DIR='E:/Artifacts/Spice-expression-next-20261201T034456Z/target'
if(!(Test-Path -LiteralPath $env:CARGO_TARGET_DIR -PathType Container)){throw 'Select an existing owned E: target'}
$env:SPICE_LTRA_HOST='E:/Artifacts/Spice-ltra-cache-abi3-freeze-20261202T085050Z/code/spice_ltra_history.dll'
$env:SPICE_LTRA_ABI2_REFERENCE='E:/Artifacts/Spice-ltra-transient-20261202T071718Z/abi2/build-v5/code/spice_ltra_history.dll'
foreach($module in @($env:SPICE_LTRA_HOST,$env:SPICE_LTRA_ABI2_REFERENCE)) {
    if(!(Test-Path -LiteralPath $module -PathType Leaf)){throw 'Provide the existing trusted module before qualification'}
}
# The historical module is a rejection witness, never a runtime fallback.
cargo test --manifest-path native/ltra-host/Cargo.toml -j 1 -- --include-ignored
```

`scripts/Measure-LtraOwnerCoverage.ps1` accepts Repository, fresh Output, Module
and HistoricalAbi2Module paths and runs those actual tests. Rust1.99.1 with
matching LLVM measured214/232 explicitly numbered annotated owner-line counters (92.24%). This historical subset is not the canonical llvm-cov whole-file line metric; do not compare it directly with canonical file-summary coverage. Test code is
excluded at its explicit cfg(test) boundary. Rust branch coverage is unmeasured.
Raw output is
`E:/Artifacts/Spice-ltra-transient-20261202T071718Z/coverage-abi3-rust-owner`.
Separate Clang23.1.6 instrumentation of the exact frozen owned C sources measures
cache.c79/79 lines and108/126 branches, provider.c43/44 lines and112/174 branches:
combined122/123 lines (99.19%) and220/300 branches (73.33%). This is not MSVC
product-binary or upstream/vendor coverage; do not merge these scopes.
Raw C coverage is
`E:/Artifacts/Spice-ltra-cache-coverage-20261202T085327Z`.

The maintained independent C# model-only harness against stock ngspice reports
zero failures across1284 native-grid scalar checks. Its fixed-grid interpolation
retains6 disagreements. Current ABI3 evidence is
`E:/Artifacts/Spice-ltra-history-ABI3-qualification-20261202T085800Z/summary.json`.
Native-grid replay is diagnostic; neither grid earns an original runtime gain.

The product authored history gate passes7 cases, including an actual Intel TR
delayed short-circuit source-current check and CPU comparison, with a separately
qualified Intel provider. The full original adaptive request remains resource
exhausted. A saved actual-prefix diagnostic reproduces a17.5367386524uA current
jump across a delayed historical knot while all terminal voltages are fixed;
cached and stateless matrices/RHS agree bitwise. Constant and collinear-voltage
subdivision and ordinary scalar/global TR checks at a different point pass.
These do not erase the counterexample. See docs/ltra-runtime-plan.md and its
test-only reproductions; no kernel repair or tolerance change is included.

Allocation bytes count requested Context/State, coefficient, history, time,
sample and full event-queue capacities, including simultaneously live temporary
states before eviction/destruction. Allocator overhead and the whole process
heap are outside this API. Calls sharing one handle require serialization;
Rust enforces it with a mutex and destroys the context before unloading code.
OOM retains upstream abort semantics. Linux, arbitrary concurrent C callers,
allocation-failure injection and a broad fuzz campaign remain unmeasured.
