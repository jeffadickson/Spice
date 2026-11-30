# Exact BSIM4 4.8.2 kernel evaluation

This directory contains our small compatibility shell and fixed-bias probe.
The standalone probe remains reference-only. The separately built DC provider
is now consumed by native/bsim482-host and the Rust circuit engine; see
evidence/bsim4-lineage-20261130.json. No original blocked deck is counted as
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

## Opaque DC interface

`-Provider` selects `provider.c` instead of the one-shot executable and produces
`spice_bsim482.dll`. The build manifest hashes both implementation and public
`provider.h`, exact upstream inputs and compatibility configuration. The eleven
exported functions use ABI version `0x00010000`; private simulator headers and
objects are not exported. This is still an isolated evaluation consumer, **not
connected to the Rust circuit compiler or simulator**.

The host serializes calls, selects the trusted module and supplies a fresh absolute
model-diagnostic path. Parameter/model data never chooses executable paths. ASCII
diagnostic paths on Windows x64 are qualified; Unicode paths, Linux packaging,
concurrent calls and loader security beyond trusted process configuration remain
unqualified. Upstream input units are preserved: geometry in meters, model-specific
density conventions and Celsius nominal-temperature setters must not be converted
twice. `prepare` takes Celsius operating temperature and Gmin in siemens; nominal
temperature defaults to27C unless the model's `tnom` parameter is explicitly set.

Create a handle with polarity1 or-1, enumerate scalar metadata (scope0model,
scope1instance; real1/integer2/flag3), set typed parameters, then prepare once.
Query every local node: D/G/S/B first, followed by upstream-created series, gate
and body nodes. Supply **all** their voltages to `evaluate_dc`. F is amperes entering
each local node, and the row-major G matrix is siemens. Each call reconstructs
normalized branch histories from the complete vector, rejects overflowed voltage
differences before touching upstream cached fields, checks that upstream limiting
did not change the point, and publishes only complete finite outputs. Native tests
poison outputs with NaN so missing writes cannot look like legitimate zeros.

Parameters/topology freeze at setup. Admission failures leave the handle usable;
upstream setup/evaluation failures fault it. Destroy releases model, instance and
all geometry knots, including knots omitted by upstream destroy. This ownership
was inspected and exercised with repeated/interleaved handles; no LeakSanitizer
or general native-memory-safety proof is claimed. Calls after destroy, arbitrary
pointers, overlapping output buffers and concurrent calls violate the ABI contract.

The ABI has **no charge, AC, transient or rollback entry point**. Its tests include
complete five-node and eleven-node current Jacobians, seeded differences, common
mode/conservation, malformed data, immutable error outputs and independent
ngspice terminal currents at27/100/-55C including an authored five-finger case.
These are local-device checks; they do not solve the supplied internal voltages
or qualify the nine original deck grids. `scripts/Test-Bsim482AbiFaults.ps1`
checks two authored topology faults, separately from maintained mutation tools.

The next consumer must bind this ABI in Rust, allocate all internal graph nodes,
carry them through MNA, independent audits and Newton, and refuse dynamic analyses
until Q/C and accepted/trial history are independently qualified. The additional
fifty-deck cohort remains5executing/45refused/0stock-default agreeing/50open.
