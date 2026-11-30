# Exact BSIM4 4.8.2 DC ownership boundary

This std-only crate hosts the separately built model-only C ABI. It does not run
ngspice analyses or select a circuit solver. The Rust engine owns Newton, graph
unknowns, full-node residual/Jacobian assembly and the selected linear provider.

Windows x64 is the qualified platform. Other platforms return unavailable.
Build the exact vendor kernel with scripts/Build-Bsim482KernelProbe.ps1 and its
explicit Provider flag; preserve the existing archive/header hashes and notices.
Trusted process configuration supplies SPICE_BSIM482_HOST (absolute DLL path)
and SPICE_BSIM482_LOG_ROOT (existing ASCII diagnostic directory physically under
CODEX_ARTIFACT_ROOT, or E:/Artifacts by default). Decks cannot choose code paths.

Scalar metadata determines real/integer/flag admission. Model configuration is
immutable. All module calls use one process mutex; clones additionally share
serialized per-model trial ownership. A native evaluation failure is returned
unchanged and its one-shot handle destroyed. A later trial recreates the context
from the immutable parameters; it never retries or accepts the failed trial.
The module remains loaded for process lifetime, preserving live function pointers.

Tests explicitly include the ignored native cases only when the real provider
and diagnostic directory are configured. They cover complete independent gate
bias/Jacobian differences, cross-thread calls, lifecycle refusals, and a real
MODEL5 failure followed by valid replay through a clone. No fake provider is used.
The scoped mutation evidence and platform/coverage limits are recorded in
../../evidence/bsim482-rust-20261130.json. AC, charge, transient and NQS are absent
from this ABI and must not be approximated as zero charge.
## Explicit source lineages (ABI1.1)

The same DC ownership boundary admits two checked source identities:
0x00000482 is the exact Berkeley4.8.2 archive;0x00470483 is the pinned ngspice47+
BSIM4 4.8.3 compatibility kernel with upstream VERSION=4.82 dispatch preserved.
Old ABI1.0 and unknown lineage values refuse before model execution. The selected
trusted DLL remains fixed for the process lifetime. Successful engine manifests
report actual source identity separately from the model-card VERSION number.

Build the compatibility module using scripts/Build-Bsim4NgspiceProvider.ps1 with
an existing pinned SourceCheckout and a fresh Output under the artifact root.
The builder validates directories, source pin and pristine inputs, retaining
headers, compiler/binary hashes and notices. Configure SPICE_BSIM482_HOST to
that returned DLL; retain the existing diagnostic-root configuration. The exact
archive builder remains separate. Native tests require the independently chosen
SPICE_BSIM482_EXPECTED_LINEAGE value ngspice47 or berkeley482.
