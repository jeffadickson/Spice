# BSIM4 candidate evaluation

This is an assessment worker, separate from the native simulator and its model
providers. It references SpiceSharp3.2.3 and SpiceSharpBSIM3.2.0. It consumes
bounded JSON jobs produced from our existing generated SPICE syntax catalog;
it contains no SPICE lexer/parser or copied compact-model equations.

Build incrementally with an existing .NET10 SDK and explicit E: artifacts:

```powershell
if (!(Test-Path -LiteralPath $repo -PathType Container)) { throw 'Missing checkout' }
if (!(Test-Path -LiteralPath $artifacts -PathType Container)) { throw 'Missing E: artifacts' }
$env:TEMP=$artifacts; $env:TMP=$artifacts
$env:NUGET_PACKAGES=Join-Path $artifacts 'nuget'
dotnet build (Join-Path $repo 'evaluation/SpiceSharp.Bsim4Reuse/SpiceSharp.Bsim4Reuse.csproj') --artifacts-path (Join-Path $artifacts 'managed')
```

Run `scripts/Run-Bsim4ReuseScreen.ps1` with an existing completed requested-corpus
summary, corpus root, qualified assembly directory, pinned ANTLR runtime DLL,
compiled worker DLL, trusted ngspice and a fresh E: output. It verifies original,
expanded and resolved-source identities and bounds children to30seconds.
Outputs compare all root source/terminal voltages and source currents, with
1uV/1nA absolute plus1e-4relative bounds. No unknown column is replaced by zero.

Default mode uses the candidate framework's own DC grid. `-ReplayNativeGrid`
is a separately labeled diagnostic which sends each fresh native axis to the
candidate; it is not the candidate framework's original grid behavior and does
not earn native-product original-deck gains. The candidate iterates its last
axis fastest; the adapter explicitly reverses SPICE's inner-first axis list.
Whole supported operating-temperature options are transferred in Celsius.

`SpiceSharp.Bsim4Reuse.Tests` requires SPICE_BSIM4_TEST_ROOT to name an existing
E: artifact directory. It measures the worker with Coverlet and uses64FsCheck
clamped-source cases (seed7011,2026113007). The source hash, unknown parameter,
empty grid and existing-output boundaries have explicit negative contracts.
Provenance Pester tests additionally require SPICE_BSIM4_QUALIFICATION,
SPICE_BSIM4_CORPUS, SPICE_BSIM4_ANTLR and SPICE_BSIM4_ORACLE, plus the standard
worker/assembly paths beneath SPICE_BSIM4_TEST_ROOT. Their outputs remain local.

The candidate package declares MIT. Its checked source is tagged4.8.1, whereas
the decks declare4.82. Header/version acceptance is not proof of equation parity.
See docs/bsim4-reuse-assessment.md and bounded evidence for actual results and
model-specific licensing of alternate candidates. No third-party source or
binary is redistributed by this worker project. AC/transient/native integration
and optimized equal-work benchmarking remain outside this assessment.
