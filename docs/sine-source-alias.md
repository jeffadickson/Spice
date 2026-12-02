# Ordinary SIN/SINE source alias

Independent V/I source preparation recognizes `SIN` and `SINE` case
insensitively through the existing generated source-profile grammar. It keeps
explicit DC, AC magnitude/phase and waveform fields separate in supported
orders, including `AC 1 DC 0 Sine(0 10m 10Meg 0 0)`. All aliases use the
existing sinusoidal metadata and numerical law. The default source policy is
unchanged; the separately bounded Xyce710 EXP profile still does not admit
sinusoids.

The change coordinates the generated waveform/reserved predicates with
`SourceProfileExtraction`'s kind mapping. Adding only the grammar spelling
would incorrectly reach that adapter's exponential fallback. Exact aliases
are admitted; names such as `SINEX` and duplicate `SIN`/`SINE` clauses remain
refused.

Primary attribution is the pinned ngspice source, commit
`e8285746c73a8229cf922487c8ccfcf6bea61bce`: `vsrc/vsrc.c` and `isrc/isrc.c`
map both spellings to the sine family; `parser/inpdpar.c` processes named
source parameters without a fixed DC/AC order. These sources retain their
upstream notices and license; no source files were copied by this alias
change. RSpice pin `29c28a022625fd7cc2c56ead1cce2d3066663074` was inspected
only for corroborating parser semantics.

The bounded corpus search found one matching original, `tests/ngspice/vbic/diffamp.cir`.
Its exact source card now prepares, preserving full native VBIC models. The
runtime's VBIC AC/transient refusal remains a separate barrier. This is not an
alias-only original-deck qualification gain.

`SineAliasTests` covers aliases, independent fields, supported clause orders,
malformed/duplicate/near-miss refusals, and 32 FsCheck cases with replay
`984,2026120201`. `SineAliasNativeTests` reuses `OriginalProjection`, `AsciiRaw`,
`ReferenceGridReplay` and `RequestedComparison` for authored RC/RLC cases. The
replay retains every native coordinate and is explicitly a physics replay,
not an adaptive-controller comparison. Separate analytical source and RC
capacitor/current laws challenge the values; Intel checks validate actual
backend identity rather than accepting CPU fallback.

Numerical scope is narrow: the authored nonzero-offset RC replay qualifies
CPU/Intel and RLC qualifies CPU. Actual Intel RLC failed the unchanged physical
KCL bound and remains open. Ordinary zero-DC SIN and SINE RC both failed the
same sparse residual guard on the pre-RC and current recorded engines, in
normal requested and native-grid modes. Their resolved requests are identical
between aliases. Changing an authored fixture to a slow offset waveform did
not repair or qualify those failed inputs; all failures remain in the evidence.
This metadata alias checkpoint makes no general sine/RC numerical claim.

For a focused replay, use existing trusted executables/modules and the pinned
ANTLR generator. The following assumes their environment variables have been
set explicitly; missing inputs are unavailable evidence.

```powershell
$repo = 'J:/dev/spice-deck-next'
$root = if ($env:CODEX_ARTIFACT_ROOT) { $env:CODEX_ARTIFACT_ROOT } else { 'E:/Artifacts' }
foreach ($path in @($repo, $root)) {
    if (!(Test-Path -LiteralPath $path -PathType Container)) { throw "Missing directory: $path" }
}
foreach ($name in @('SPICE_CORPUS_ENGINE','SPICE_CORPUS_NGSPICE','SPICE_INTEL_HOST','SPICE_VBIC_HOST','SPICE_SINE_ORIGINAL')) {
    $path = [Environment]::GetEnvironmentVariable($name)
    if (!$path -or !(Test-Path -LiteralPath $path -PathType Leaf)) { throw "Missing trusted input: $name" }
}
$antlr = 'E:/Artifacts/Spice-model-binning-20261130T193912Z/mutation-source/.tools/antlr/antlr-4.13.1-complete.jar'
if (!(Test-Path -LiteralPath $antlr -PathType Leaf)) { throw 'Set the existing pinned ANTLR path.' }
$out = Join-Path $root ('Spice-sine-alias-replay-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $out | Out-Null
$env:TEMP = $out; $env:TMP = $out
$env:SPICE_CORPUS_TEST_ROOT = $out; $env:SPICE_VBIC_LOG_ROOT = $out
$env:SPICE_TEST_ROOT = $repo
dotnet test (Join-Path $repo 'dotnet/Simulator.Frontend.Tests/Simulator.Frontend.Tests.csproj') --artifacts-path (Join-Path $out 'managed') "-p:GrammarOutput=$out/grammar" "-p:AntlrJar=$antlr" --filter 'FullyQualifiedName~SineAlias' --collect 'XPlat Code Coverage' --results-directory (Join-Path $out 'coverage')
```

Requirement: Draft `FRONTEND-SOURCE-SINE-ALIAS-001` in `sine-source-alias.sdoc`.
Bounded evidence and limitations belong to the accompanying verification
record; passing alias tests do not establish complete parser/model conformance.
