# Exact BSIM4 4.8.2 kernel evaluation

This directory contains our small compatibility shell and fixed-bias probe.
It is **not linked by the simulator**. No original blocked deck is counted as
executing or agreeing through this probe.

Acquire the [official archive](https://www.bsim.berkeley.edu/BSIM4/BSIM4_4.8.2_20200101.tar.gz)
on E:. SHA256 is
`04878dcfa5ef22ce50798011cc76d31aa97bcbaaab1e8c52dc1cc5078fe872c2`.
Its C model and support routines carry Educational Community License2.0,
copyright2020University of California. The build retains LICENSE.txt/NOTICE.txt
beside extracted source. Upstream equations are unchanged. No downloaded model
source, binary or compatibility-header checkout is redistributed in this folder.

Compatibility headers come from the separately pinned ngspice source checkout
`e8285746c73a8229cf922487c8ccfcf6bea61bce`. Its newer BSIM4 equations are **not**
used. The minimal config disables optional runtime subsystems. Only the explicit
model files and official devsup.c are linked. The private matrix callback stores
entries; it never solves them. NIintegrate returns an error if called. There is
no foreign analysis loop. `ft_curckt` is an empty private task shell used only by
upstream setup's noise-request test.

Build from PowerShell with `scripts/Build-Bsim482KernelProbe.ps1 -Archive <file>
-HeaderCheckout <pinned source> -Output <fresh E:/Artifacts child>`. Add `-Coverage`
for the installed LLVM compiler. The script verifies inputs, routes compiler
scratch and all outputs to the child and records hashes/imports. Source stays
on NTFS. See the bounded evidence for exact commands used on this machine.

Executable arguments: `parameters.txt vd vg vb fresh-result.json`. Voltages are
in volts with source0; temperature27C, nominal27C, Gmin1pS. The typed parameter
transport has one `model|instance lowercase-upstream-keyword numeric-value` per
line, e.g. `model version 4.82`; it is **not another SPICE parser**. It uses the
upstream parameter metadata/setters. NQS states and non4.82 versions refuse.
Process ownership is intentionally one-shot: one model per child, bounded by the
caller. Internal nodes stay separate; initial internal voltages equal associated
external terminal biases. This does not establish that parasitic internal nodes
are at their circuit operating point.

Output F is current entering each local node, reconstructed from DC stamps.
G/C are the real/imaginary matrix at angular frequency1rad/s. `statesQ` contains
physical gate/drain/bulk charge including storage contributions; `intrinsicQ` is
the upstream normalized gate/drain/bulk/source charge exposed by device queries.
These observables differ by polarity convention, overlap and depletion charge.
Defaults and finite-difference contracts qualify only the stated bias profile.
General topology, temperature sweeps, full Q mapping, native ABI, history/rollback,
AC/transient analyses and hardware qualification remain open.

Tests require existing E: directories and explicit `SPICE_BSIM482_KERNEL`,
`SPICE_BSIM482_ORACLE` and `SPICE_BSIM482_TEST_ROOT`. Run the sibling test project
with `dotnet test --artifacts-path <E: build> --results-directory <E: results>`.
FsCheck replay is `7091,2026113011`. LLVM profiles must use a fresh E: directory,
e.g. `LLVM_PROFILE_FILE=<directory>/%p.profraw`. No tests clean unrelated artifacts.
