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