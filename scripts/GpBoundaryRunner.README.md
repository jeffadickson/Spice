GP boundary runner (Windows x64, pinned local tools)
=================================================

This tooling builds test-only malformed GP DLLs and runs the existing owner and
core contracts. It does not change provider/model code, physical controls, or
qualification counts. No downloads or general RAM caps are used. Run one helper
at a time in a PowerShell process because developer-shell and test environments
are process-scoped. Use a private source snapshot during concurrent development.

The fixtures are `bad-abi.dll`, `bad-profile.dll`, `bad-intrinsic.dll`, and
`legacy-abi-only.dll`. Forwarding fixtures use one same selected real module for
all lifecycle and evaluation operations. The legacy stub exports ONLY ABI0x10000;
it cannot demonstrate historical temperature/model behavior, despite the existing
owner test's historical name. Supply an actual retained module with LegacyModule
when available; that contract still exercises only version refusal.

Example from the repository root (select your trusted actual module first):

```powershell
$repo=(Get-Location).Path
$artifact=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
foreach($p in @($repo,$artifact)){if(!(Test-Path -LiteralPath $p -PathType Container)){throw "Missing $p"}}
$module=$env:SPICE_GP_HOST
if(!$module-or!(Test-Path -LiteralPath $module -PathType Leaf)){throw 'Select trusted SPICE_GP_HOST'}
$output=Join-Path $artifact ('Spice-gp-boundary-'+[DateTimeOffset]::UtcNow.ToString('yyyyMMddTHHmmssZ'))
& (Join-Path $repo 'scripts/Run-GpBoundaryTests.ps1') -Repository $repo -Output $output -Module $module
```

Pass `-OwnerOnly` for the standalone std-only owner boundary. The default also
runs named CPU `gp` contracts with explicit ignored admission. The known owner
inventory must execute all eight tests; each named core contract must execute
exactly one test, so a renamed filter cannot silently report a zero-test pass. Actual Intel is
opt-in with `-IntelModule <trusted DLL>` and the existing intel-opencl feature;
no inherited Intel environment silently enables a hardware claim. All Cargo
output stays under the run output unless CargoTarget explicitly selects another
existing Cargo-owned artifact-root cache. Unknown target directories refuse. A fresh output is required and is never
silently cleared. A build/test failure leaves its diagnostic artifacts intact.

`SPICE_GP_TEST_MODULE_ROOT`, `SPICE_GP_LEGACY_HOST`, `SPICE_GP_REFERENCE`, and
`SPICE_GP_HOST` are explicitly set. These are the Rust owner inputs;
`SPICE_GP_OLD_ABI_HOST` belongs to managed tests and is not a substitute. Internal
child flags are truly removed, not created as empty environment strings. The
helper restores the caller's environment and working directory on success/failure.

Fixture caching
---------------

The default cache is beside run output; FixtureCache may explicitly select a
cache below the artifact root. Content keys include owned fixture/source/header,
HostTools, builder, compiler, flags, and imported include/library configuration.
Reuse validates all DLL hashes and compiler-reported header hashes. Changed,
missing or incomplete cache records refuse and remain untouched; select another
cache root for recovery. Cache evidence is not a signed or hermetic build proof,
and does not inventory hypothetical new include-shadow files in SDK directories.
Compiler warnings from existing owned forwarding source remain visible in logs.

Existing owner coverage helper
-----------------------------

Measure-GpOwnerCoverage.ps1 can be called with the exact fixture paths returned
by Build-GpBoundaryFixtures.ps1, after setting SPICE_GP_TEST_MODULE_ROOT,
SPICE_GP_REFERENCE, and SPICE_GP_LEGACY_HOST in a saved/restored process environment.
Its Module parameter sets SPICE_GP_HOST. Use a fresh artifact-root Output.
The runner itself collects no Rust/native coverage. Pester coverage measures the
PowerShell helper scope separately; unavailable branch coverage is not invented.
Original/model numerical qualification and platform/concurrency claims remain
separate from this verification-tool setup.

Explicit owner-coverage invocation (after the repository/artifact/module checks
above; snapshots all imported developer-shell and fixture environment state):

```powershell
$saved=@{};Get-ChildItem Env:|ForEach-Object{$saved[$_.Name]=$_.Value}
try {
 . (Join-Path $repo 'scripts/HostTools.ps1')
 Import-SpiceTools -Root $repo;Import-SpiceMsvc
 $fixtures=& (Join-Path $repo 'scripts/Build-GpBoundaryFixtures.ps1') -Repository $repo -Cache (Join-Path $artifact 'Spice-gp-fixture-cache')
 $env:SPICE_GP_TEST_MODULE_ROOT=$fixtures.Root
 $env:SPICE_GP_REFERENCE=$module
 $env:SPICE_GP_LEGACY_HOST=Join-Path $fixtures.Root 'legacy-abi-only.dll'
 foreach($name in @('GP_MISSING_CHILD','GP_BAD_METADATA_CHILD','GP_LEGACY_ABI_CHILD')){Remove-Item -LiteralPath ('Env:'+$name) -ErrorAction SilentlyContinue}
 $coverage=Join-Path $artifact ('Spice-gp-owner-coverage-'+[DateTimeOffset]::UtcNow.ToString('yyyyMMddTHHmmssZ'))
 & (Join-Path $repo 'scripts/Measure-GpOwnerCoverage.ps1') -Repository $repo -Output $coverage -Module $module
} finally {
 Get-ChildItem Env:|Where-Object{!$saved.ContainsKey($_.Name)}|ForEach-Object{Remove-Item -LiteralPath ('Env:'+$_.Name) -ErrorAction SilentlyContinue}
 foreach($name in $saved.Keys){[Environment]::SetEnvironmentVariable($name,$saved[$name],'Process')}
}
```

Pester uses a data container: pass Stage (helper repository root), Repository
(the complete private source), Cache, RunRoot (artifact test workspace), and
Module. An optional CargoTarget may explicitly reuse an existing Cargo-owned artifact
cache; otherwise the tests build a fresh target under their own scratch output.
The test setup builds its own fixtures and stub-label proof; no previous run
or historical artifact filenames are required. Always fail the caller when Pester's
Result is not Passed; FailedCount alone omits discovery/container failures.

Build-input census includes root rust-toolchain.toml, all native Cargo manifests,
owned Rust sources, and root build.rs/.cargo/config/.cargo/config.toml when present.
Membership and hashes are rechecked after execution. Optional Intel module hashes
are captured before tests and compared afterward. CL and _CL_ are retained and
bound in fixture cache identity. External user Cargo configuration, toolchain
installation/cache contents and registry sources remain outside this census;
this is not a hermetic build claim.

Cargo target layout validation
------------------------------

CACHEDIR.TAG is optional on the observed Rust1.99 Windows/exFAT layout and is not
used as an ownership shortcut. Existing targets require bounded, parseable
.rustc_info.json compiler identity/fingerprint metadata plus a debug or release
profile containing .cargo-lock, deps artifacts and Cargo fingerprint records.
This protects accidentally selected unknown/incomplete directories; it is not
authentication or qualification of previously compiled artifacts. Cargo still
validates/rebuilds its own fingerprints. No cache marker is written by the runner.
OwnerOnly validates a selected target without invoking Cargo or modifying it.
The optional PlatformCargoTarget Pester input exercises an actual existing cache;
unknown, marker-only, malformed and incomplete directories have isolated negatives.

When IntelModule is selected, a fresh Output/opencl-cache directory is created
before optional tests. NEO_CACHE_DIR points there and VIENNACL_CACHE_PATH has
the required trailing directory separator, matching Test-IntelCircuits.ps1.
Caller cache variables are restored (or removed if originally absent), including
on failure. Native SPICE_INTEL_TRACE emits stderr; existing per-contract log
redirection already keeps that diagnostic stream under Output. Cache-environment
tests use OwnerOnly and an inert DLL input and do not qualify hardware.
