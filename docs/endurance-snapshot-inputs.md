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

## Clean pinned real-property bootstrap

The clean detached NTFS checkout C:/dev/spq-1130-b8b957c5 at
b8b957c5679595893acf831314f97ac9c5a19c6e bootstraps successfully through the
actual Run-VerifiedSoak/Endurance entrypoints with mutations explicitly skipped.
The run is20261130T102422Z-2a9248ef, under
E:/Artifacts/Spice-snapshot-bootstrap-b8b957c5-20261130T102400Z.
It finishes budget_exhausted with exit0, no error/pending seed,321 complete
batches and739584 requested Proptest cases (18 methods,128 cases/method/batch).
Initial seed426039755285065302 is retained. Replay/shrink extras are not counted.
Supervisor budget705.6357702 seconds and elapsed704.8182007 seconds sit inside
the requested12-minute outer window; this is not a five-hour qualification.

All1950 archived source hashes are independently rechecked. The native BSIM host
manifest AND its actual lib.rs, transitive local inputs, helper/runtime hashes
and compiled property executable are retained. The actual default debug test
profile has opt-level0, debug assertions and overflow checks enabled, no extra
features. Rust1.99.1/MSVC and SDK10.0.404 (the repository's latestPatch policy)
are recorded. Native working/build directories resolve physically to E:.
Executable SHA256:1aaeb72b89467d7533386c8548f737facad2a2e7f82f6173331994c4d3fa4b07.
The226947-byte summary fits the existing256KiB local-import cap.

Canonical work/nightly-property-qualified.json now binds the exact tested pin,
clean checkout/common-repository identity, launcher/helper/source/executable
hashes and complete bootstrap evidence. It admits only property-only execution,
not a new mutation epoch. The previous failed midnight run is preserved. An
initial local qualification-helper attempt expected src/lib.rs instead of this
crate's explicit lib.rs, then exposed a mixed-separator prefix check; both local
helper errors were corrected before any qualification record was promoted.

No original-deck gain, numerical change, Intel qualification, Linux execution,
full SPICE or five-hour nightly completion is implied. Windows is the executed
platform; file modes and other Linux-specific execution semantics are unqualified.
The frozen4411 mutation outcomes remain unchanged.

## Reproduce

From an existing checkout run scripts/Test-CampaignSnapshot.ps1 with a fresh
-ArtifactDirectory under a verified existing E: parent. It runs the isolated
managed suite with coverage and real synthetic supervisor/Pester contracts.
-UnitOnly omits Pester. Environment overrides are restored on completion.
Requirements: QUAL-SNAPSHOT-INPUTS-001/002; bounded evidence:
evidence/endurance-snapshot-inputs.json.

## Remote import compatibility

The real roundtrip first exposed another fixed source allowlist in the remote
importer: it rejected the newly complete native/root input inventory. That red
attempt is retained. The updated importer requires exact current Git inventory
membership for the explicit v1 contract, then verifies source hashes and Cargo
metadata bytes. Missing native paths, extra .git metadata, unknown contracts and
bad metadata hashes refuse. Legacy reports retain their original allowlist.
The actual report exports locally in no-publish mode within the unchanged cap:
229399 bytes, all1950 hashes and321 batches/739584 cases retained. No result
branch is uploaded by this smoke validation. Validator source/assembly hashes
and the three new snapshot provenance fields survive the bounded export.

Run scripts/Test-CampaignImport.ps1 with explicit -Checkout (dedicated clean
checkout at the tested revision), -RunDirectory (finished complete-inventory run)
and fresh -ArtifactDirectory on E:. The harness retains the generated bounded
manifest/checksums on E: before removing only the exact owned temporary export
files from that dedicated checkout. It performs no pushes. The tests exercise
one positive real import and four negative report contracts. The exported
checksum is checked separately. Importer line/branch and code-mutation coverage
are not measured by the helper's Coverlet/Stryker scopes; loaded validator
helper-assembly identity is not an independent attestation. QUAL-SNAPSHOT-INPUTS-003
remains Draft, as do the broader cross-platform requirements.
