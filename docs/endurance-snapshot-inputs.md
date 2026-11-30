# Complete Endurance snapshot inputs

The fixed directory allowlist omitted native/bsim330-host and other build inputs.
The original supervisor reproduces a missing native manifest in a tiny real Cargo
path-dependency fixture. The failed midnight property campaign remains preserved;
its zero completed cases are not passing evidence.

The supervisor now reuses Git's NUL-delimited tracked/nonignored-untracked inventory
and Cargo format-version-1 metadata. Working-tree bytes include dirty changes and
new nonignored files; deleted tracked optional files remain deleted. All resolved
local manifest/target paths must lie inside the inventoried source root. Registry
packages remain the responsibility of pinned Cargo caches. Native path crates,
root build.rs, build-script data and .cargo configuration are copied without a
language-directory whitelist. Links/submodules and required ignored/external
inputs fail explicitly. Per-command safe.directory does not change global Git.

## Reuse decision

Git archive of HEAD would lose dirty and untracked source; Cargo package-only
listing does not cover the managed supervisor and arbitrary root build inputs.
Another handwritten list would repeat the defect. The chosen BCL-only helper
combines existing Git/Cargo tools without adding parser/numerical dependencies.
The documented semantics are in [git ls-files](https://git-scm.com/docs/git-ls-files)
and [cargo metadata](https://doc.rust-lang.org/cargo/commands/cargo-metadata.html).
Metadata stdout is separate from diagnostic stderr, with independent retained
logs; its actual current JSON is about752KiB, within the supervisor's1MiB bound.

## Safety and provenance

Fresh empty destinations, bounded input/file inventories, canonical relative
paths and copy/source hash rechecks prevent silent omission or overwriting of
user files. Failed captures retain partial output and intended-source hashes;
only a returned final manifest is verified. Cancellation reaches Git and file
boundaries through the remaining campaign budget. Hash rechecks detect observed
races; this is not an OS-atomic transaction or a malicious-writer security proof.
The complete working-tree hash map currently fits the existing256KiB remote
manifest cap; remote workflow qualification remains separate.

## Observed verification

25 unit/property tests pass, including64 FsCheck cases with replay20261130,13.
Negative paths, duplicate/NUL corruption, missing and ignored targets, external
local dependencies, deleted files, occupied outputs, copy/source races, partial
second-destination writes and cancellation are exercised. Coverlet helper scope:
90/90 lines and105/126 branches. This excludes Endurance's orchestration/native
build/provider behavior and is not proof of completeness.

Seven Pester contracts pass. The actual supervisor fixture builds a transitive
native path dependency, root build.rs/data and configuration, retains a successful
Cargo warning on stderr, invokes the framework stub, then completes seeded batches.
Its stub/tool categories and assertion-only fixture counters are orchestration
evidence, not real mutation-tool or simulator/Proptest counts. A separate small
property-only fixture completes28544 requested synthetic cases with seed42.

Stryker5.0.0 tests three inventory-guard character spans: three killed, no selected
survivors. The whole instrumentation report also contains16 compile-invalid and208
ignored candidates; those are not kills or measured coverage of other guards.
No long fuzz campaign or numerical mutation epoch was started. Earlier fixture
cleanup errors, even-gamma FsCheck crash and legacy Pester assertion failure are
retained separately. All builds, fixtures, coverage and logs reside under
E:/Artifacts/Spice-snapshot-qualified-20261130T100800Z.

The source change is ready for a clean pinned property-only bootstrap; that real
bootstrap has not yet been claimed successful. No original-deck gain, numerical
change, Intel qualification or full nightly-duration completion is implied.

## Reproduce

From an existing checkout run scripts/Test-CampaignSnapshot.ps1 with a fresh
-ArtifactDirectory under a verified existing E: parent. It runs the isolated
managed suite with coverage and real synthetic supervisor/Pester contracts.
-UnitOnly omits Pester. Environment overrides are restored on completion.
Requirements: QUAL-SNAPSHOT-INPUTS-001/002; bounded evidence:
evidence/endurance-snapshot-inputs.json.
