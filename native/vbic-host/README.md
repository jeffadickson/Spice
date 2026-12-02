# VBIC model-only ownership candidate

This standalone evaluation crate is deliberately absent from the simulator's
dependency graph. It does not make LEVEL4 decks executable. The module provides
full-node DC residuals/Jacobians, not a foreign circuit solver. See
`docs/vbic-reuse-plan.md` and `docs/vbic-provider.sdoc` in the repository root.

The host currently supports Windows x64 only. Configure `SPICE_VBIC_HOST` with
the trusted absolute provider DLL path and `SPICE_VBIC_LOG_ROOT` with an existing
directory under the artifact root. Run `cargo test -- --include-ignored` with that
configuration to exercise native ownership; ordinary tests report it ignored.
All mutable Cargo output must
use a run-specific E: `--target-dir` and E: TEMP/TMP. No Linux, dynamic analysis,
active thermal-port or original-corpus qualification is claimed.
