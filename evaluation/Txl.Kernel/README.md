# Private TXL model-only review packet

No production frontend/Rust capability or original-deck gain. Requirements remain Draft. The current ABI is0x00010001; historical ABI1.0 is NONCONFORMANT to the all-amperes DC promise and is included only as a raw native-equation/bitwise baseline. Never adopt its DLL as the corrected provider.

Source allowlist: facade.c, txl_experiment.h, proof.c, Build.ps1, Measure-Coverage.ps1, Test-ManualFaults.ps1; optional reference-regeneration helpers Read-Terminated17.cs and Read-Shared.cs; fixtures/; historical-abi1.0/; this README and evidence/. No vendor source or native binary is included. This repository checkpoint contains model-only evaluation files; it changes no product device admission.

Reuse pinned ngspice e8285746c73a8229cf922487c8ccfcf6bea61bce and installed MSVC. Build copies only four selected kernel files, root COPYING and an existing project config into fresh E output, retaining notices. No foreign parser, numerical circuit solver or analysis runtime is linked. All model allocations live inside one serialized process-private arena; every trial replays complete immutable history. The caller must retain valid, immutable input spans for the duration of the call and keep output buffers nonoverlapping. No deep clone/cache or pointer retention.

Topology native IDs1-based with ground0, local COO/RHS0-based. Both line-current unknowns are retained. Native DC second branch row is VOLTS and is explicitly divided by positive finite represented R*length. All resulting facade rows are A, but physical node KCL and constitutive ENDPOINT rows have separate typed roles; they must not all be TR-averaged. External voltage-source endpoint rows are not owned here. Nonzero subnormal or nonfinite normalization is refused, not erased. Catalog records transformation and nativeLclamp rejection (inputL<1e-12H), source hashes, clock profile, resource ceiling and unit roles.

Current model-only ceiling:6nodes/3lines/200001accepted samples (one initial record plus two per existing100000-step budget; other API work budgets remain independent), not a claim about original adaptive histories. Topology sizing and role queries publish no partial data. Full native state is destroyed before return; optional maxStep and clock flags distinguish unavailable metadata from knownzero. Trialdelta is reconstructed from exact binary64 timestamps; actual internal ngspice CKTdelta remains unobserved. Integerpicosecond casts use original order; never round the user grid.

## Reproduce using existing directories and fresh E outputs

Choose the paths on this machine; do not install tools or overwrite an output:

    $Packet = '<existing review-packet>'
    $Native = '<existing pinned ngspice checkout>'
    $Repo = '<existing simulator checkout with scripts/HostTools.ps1>'
    $Artifacts = if ($env:CODEX_ARTIFACT_ROOT) { $env:CODEX_ARTIFACT_ROOT } else { 'E:/Artifacts' }
    foreach ($Directory in @($Packet,$Native,$Repo,$Artifacts)) {
        if (!(Test-Path -LiteralPath $Directory -PathType Container)) { throw "Missing $Directory" }
    }
    $Run = Join-Path $Artifacts ('Spice-txl-repro-' + [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssZ'))
    if (Test-Path -LiteralPath $Run) { throw 'Fresh output required' }
    New-Item -ItemType Directory -Path $Run | Out-Null
    $Fixture = Join-Path $Packet 'fixtures'
    $Baseline = Join-Path $Run 'historical-abi1'
    & (Join-Path $Packet 'historical-abi1.0/Build.ps1') -SourceCheckout $Native -HostCheckout $Repo -ProofInputs $Fixture -Output $Baseline -Run
    $BaselineDll = Join-Path $Baseline 'code/spice_txl_experiment.dll'
    & (Join-Path $Packet 'Build.ps1') -SourceCheckout $Native -HostCheckout $Repo -ProofInputs $Fixture -BaselineModule $BaselineDll -Output (Join-Path $Run 'current') -Run

Historical Build.ps1 builds by invocation and -Run enables its child proof. Current Build.ps1 builds production WITHOUT fault exports and a separate same-source proof-hook DLL. Children use explicit DLL paths and30s tree cleanup. The baseline exists solely to challenge normalization/unchanged TRAN bytes. Source-equivalent rebuilds need not reproduce PE binary hashes; record actual producer/source/tool hashes.

Coverage: invoke Measure-Coverage.ps1 with -FrozenBuild <current output> -HostCheckout $Repo -Output <fresh E path> -BaselineModule $BaselineDll -SourceCheckout $Native and optional -LlvmDirectory <existing LLVM bin>. Use production-only/proof-hook-only profiles: merged common-function counters cannot attribute production execution. No installs. Two selected manual faults use Test-ManualFaults.ps1 with -Source $Packet -Output <fresh E path> -Checkout $Repo -SourceCheckout $Native -ProofInputs $Fixture -BaselineModule $BaselineDll; it acquires the actual canonical endurance/triage leases. This is a two-fault causal check, not an automated mutation score.

Fixture histories retain17-digit native free-grid observations from authored physical circuits, all branch columns explicitly aliased; missing columns refuse. Regeneration helper arguments are explicit paths. Read-Shared reuses existing Simulator.RequestedQualification.AsciiRaw through its built assembly; these helpers are managed .NET file apps, not NativeAOT. Native launch must use an owned30s child/tree cleanup and bounded RAW output as in retained diagnostic evidence; no workload is launched by reading this packet.

## Results and limits

MSVC proof9162checks,540constitutive observations; terminated max6.245e-17A, shared max1.908e-17A. Production and proof-hook TRAN COO/RHS are bitwise equal to historical baseline on all240positive retained prefixes. Wide DC Rlength .1992/199.2/1.992e82 has independent current/KCL and raw-row scaling witnesses. OOM/fatal/invalid/capacity failures preserve outputs. Permuted nodes/instances and interleaved parameter contexts preserve mapped matrices. Concurrency guard and declared resource ceiling exercised.

Module-scoped LLVM coverage and exact binaries/source/tools are in evidence/qualification.json. This is separate Clang coverage, not MSVC binary coverage. Two selected implementation faults were caught; no general fuzz/property campaign. The native zero-current5V drift remains a known negative. RAW15 time serialization crossed integerclock boundaries and failed;17-digit time-only correction resolved the fixture without altered physics or tolerances. This is finite compatibility evidence, not broad physical validity, global numerical proof, original agreement or speedup.

Postqualification script-only adjustments parameterize machine paths and add existing-directory/baseline/E-output guards. Numerical C/header/proof bytes are unchanged; no numerical rerun was needed. Script coverage is not measured. Independent source-only boundary review reported no material C finding under the documented caller-buffer contract; E:/Artifacts/Spice-txl-independent-c-review-20261203/review.md (no reviewer execution).

## Repository checkpoint

This is a model-only evaluation, not a selectable circuit device. The safe Rust
owner, typed frontend lowering and original-deck comparisons are separate gates.
The frozen cohort remains 23 agreeing / 32 executing of 50 originals.

`execution-files.json` preserves the original measured artifact hashes (including
CRLF where present). `transport-manifest.json` binds the canonical LF repository
copies (terminal blank lines in the two text logs and authored terminated card are trimmed). Differences in those byte hashes are not numerical reruns. The coverage
script's postqualification parameterization lost its LLVM assignment; repository
promotion restores `$llvm=$LlvmDirectory` and parses all four PowerShell scripts.
The original parse failure and missing-baseline guard attempt are retained in the
promotion record. Numerical coverage above describes the frozen original C
bytes; it does not measure this script correction or the Rust integration.

Native files are obtained only from the pinned ngspice checkout at build time.
Keep their per-file notices and the generated NGSPICE-COPYING.txt with any
redistribution. See ../../third-party/ATTRIBUTION.md and
../../third-party/NGSPICE-COPYING.txt. Fixtures are authored physical test cards;
observation headers retain the exact selected native output values and full
precision timestamps. No restricted RSpice code or assets are included.

## History-capacity checkpoint

The historical qualification.json/execution-files.json above retain the original
1024-record epoch. The current C changes only the declared history-count bound.
Fresh proof checks both normal and hook builds at200001 zero-history records,
one-over refusal with untouched outputs, and subsequent context reuse; all540
retained native constitutive observations remain bitwise-equivalent. This is
9170 assertions, not200001 new numerical-accuracy tests. See
../../evidence/txl-history-capacity-20261203.json. Production include closure is
now recorded from actual MSVC /showIncludes, with compiler/config hashes.

The private complete-circuit integration still fails a source-corner adaptive
trial: native integer-clock subdivision has a finite current discontinuity.
This model boundary does not advertise a qualified product TXL runtime.
