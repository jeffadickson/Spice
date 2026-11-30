# Exact zero implications in reactive MNA

The strong-inversion Meyer AC failure has a concrete adapter-level cause:
the previous projection restored only original singleton-zero rows. It did
not propagate their exact zero voltages into the real gate KCL row. GPU GMRES
and its corrections left a real gate current around 2.97e-67. That is tiny but
has componentwise backward error one in this homogeneous row; relaxing the
gate would conceal the failure.

A diagnostic-only DLL dumped the original matrices without changing the
numerical code. For the final 16-by-16 real embedding, homogeneous rows 12--15
force the imaginary terminal voltages to zero. Row 1 then forces column 5,
the real gate current, to zero. The prior singleton pass could not make that
second inference. The captured original matrix and explicit derivation are in
the raw diagnostic directory. A particular ViennaCL source defect remains
unproved; this identifies the owned adapter's incomplete restoration policy.

The replacement computes exact zero implications once using an adjacency queue.
Each nonzero homogeneous coefficient is retained, including tiny coefficients.
Each column enters the queue once; nonhomogeneous rows supply no implications.
Cycles without a singleton supply none. The projection supplies no nonzero
solution and performs no CPU factorization. Both GPU formulations and the
native 1e-12 / Rust 1e-10 gates remain unchanged, with no additional retries.
Every original row is verified after projection, including contradictory rows.

The new header reuses the established exact-constraint approach already present
in the CPU adapter but does not call that solver or copy its union/find or
dominant-coefficient polish. No dependency or device equations were changed.

Verification results and measured coverage are recorded in
`../evidence/intel-homogeneous-zero.json` after execution. Native unit tests
exercise four deterministic contracts and 256 permuted known-solution cases,
seed 2026113002. Their execution is now part of the normal provider build.
Four authored body-biased NMOS/PMOS, forward/reverse requests are regression
fixtures in the existing routine Intel test target. Independent ngspice checks
remain separate from comparisons between our own CPU and GPU implementations.

This is not an original corpus-deck gain, global charge/energy qualification,
Linux qualification, formal proof, general GPU qualification or speed claim.

## Verified checkpoint

The final module passed all sixteen routine Intel tests. All eight authored
Meyer profiles now agree on LU, Faer and Intel: 192 physical comparisons and
24 separate channel checks per backend, plus 96 independently extracted native
capacitance checks. The four previously refused strong-inversion requests pass.
Fresh RSpice upstream comparisons pass all eight; that comparator has a
different contract. Three prior accumulation analysis profiles also retain
all 208 physical comparisons per backend, including all twenty native transient
coordinates. The separate UHD 630 / driver 31.0.101.2141 FP64 probe passes its
validation checks and six matrix cases.

Focused Rust coverage measures backend_intel.rs at 72/87 lines (82.76%) and
mos1.rs at 117/141 (82.98%). These are a different test scope from the previous
partition-only measurement. Branches, native C++ (including the new helper),
PowerShell/CMake and main/vendor/test sources remain unmeasured. The installed
deprecated native coverage CLI was inspected only. No new native mutation
framework or long fuzz campaign ran. Real StrictDoc parsed 158 documents with
717 unique UIDs. Ordinary owned Cargo artifacts were cleaned after coverage;
unmutated binaries and hashes were captured beforehand.

The initial two-session Rust arrangement was stopped and excluded after
reopening a process-scoped context. Its stall cause is unproved. The final
regression uses the documented single lifetime and one shutdown; repeated
close/reinitialize in one process remains unqualified.

Three measured warm-cache process samples after warmup on the body-triode case
have medians LU 17.64 ms, Faer 18.30 ms and Intel 1760.65 ms. Native ngspice
SPICE/RAW is 99.15 ms; the cached debug RSpice runner with its oracle/comparator
is 281.34 ms. Typed JSON excludes SPICE preparation/reporting; the reference
boundaries differ. These numbers neither rank pure solvers nor demonstrate
frontend superiority. Intel has no speed advantage on this tiny case.

Raw source, matrix derivation, commands, hashes, negative attempts, logs and
reference outputs: E:/Artifacts/Spice-intel-row-diagnostic-20261130T030306Z.
The frozen mutation review index stays 475 indexed / 209 outside; this native
fix adds no original Rust mutant disposition or original corpus-deck gain.
