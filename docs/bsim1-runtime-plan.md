# BSIM1 runtime qualification scope

The runtime reuses the existing permissively licensed model-only BSIM1 boundary,
retaining independent Rust compilation, Newton/MNA and replaceable linear solvers.
It does not link a foreign parser, circuit solver or analysis controller. The reuse
assessment and native source notices remain authoritative; no RSpice code is copied.

Generated level4 model preparation preserves native scalar kinds and units.
TOX/DL/DW are micrometres while instance W/L are metres. Native TEMP is stored but
unused by the pinned model. RSH35/default NRD=NRS1 creates independent drain/source
prime coordinates: ten private voltages across the five original MOS devices.
The model's native F is unchanged and its published true derivative includes the
analytic M*Gmin body-junction correction. Current and power audits include every
local node. AC and time-domain entry points refuse the DC-only model explicitly.

The unchanged original tests/ngspice/bsim1/test.cir passes on Faer with all501
coordinates and all24 mapped observables:12024 scalar checks, zero failures,
maximum current difference4.121e-13A. The source and all267 qualification inputs
were independently rehashed without mismatch. This is one CPU original gain.
It is not a new full50 result or general compact-model conformance claim.

The full original Intel run completed its first coordinate, then coordinate1
exceeded the existing30second child deadline. The remaining499 points were left
unattempted atomically. A separate exact coordinate1 replay completed in36.2376531s
with two actual GPU solves, final residual2.1684e-19 and47 physical audit checks.
Its44 states agree with the CPU coordinate within the existing bounds. No CPU
fallback or numerical tolerance change was used. Full-original Intel remains
unqualified; the measured small-matrix GPU solve cost is not a useful speedup.

Seven authored runtime checks, three owner-boundary checks and the managed whole
original preparation witness test different boundaries. The32-case Proptest seed
is2026120211; managed FsCheck uses64 cases and Replay2033,2026120201. Provider tests
are explicitly ignored by default and executed with trusted Windows x64 DLL paths
for qualification. Missing providers never silently count as passing tests.

Canonical LLVM owner coverage is107/124 lines (86.29%), branches unmeasured.
The runtime integration focus covers src/bsim1.rs70/86 lines (81.40%); shared
Newton/audit/compiler coverage from that fixture is deliberately partial. Managed
Coverlet and selected mutation results are recorded separately in the bounded
runtime evidence. Native C coverage belongs to its separate model-only campaign.
Neither coverage nor selected mutations establish universal numerical correctness.

Raw runtime root: E:/Artifacts/Spice-bsim1-runtime-20261202T114438Z.
Requirements: BSIM1-DC-001 through BSIM1-DC-004. Current measured evidence and
remaining platform, dynamic-analysis, GPU and fuzz limits are in
[evidence/bsim1-runtime-20261202.json](../evidence/bsim1-runtime-20261202.json).
