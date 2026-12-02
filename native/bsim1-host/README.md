# BSIM1 full-node DC owner

This std-only crate owns a trusted model-only native BSIM1 ABI1.1. It loads only
an explicit absolute SPICE_BSIM1_HOST DLL; SPICE_BSIM1_LOG_ROOT must select an
existing diagnostic directory. Circuit input cannot choose either executable or
log paths. Model handles are serialized, failed native evaluations invalidate
the handle, and later evaluations reprepare the same immutable configuration.
The trusted library remains mapped for process lifetime so pointers cannot dangle.

The ABI exposes every ordered local node and F/current Jacobian in SI amperes and
siemens. External order is D/G/S/B; RSH and NRD/NRS can create drain/source prime
nodes. The runtime must retain every such voltage unknown. Native TOX/DL/DW use
micrometres and instance W/L use metres. Catalog number setters preserve real,
integer and flag distinctions. TEMP is stored but unused by pinned BSIM1 physics;
this adapter introduces no temperature law. Only DC is supported.

Source reuse and model build: evaluation/Bsim1.Kernel/README.md and Build.ps1.
Pinned model source is ngspice e8285746c73a8229cf922487c8ccfcf6bea61bce under
its retained Modified BSD notices. No foreign parser, Newton solver, integration
controller, or restricted RSpice code is linked. Product model evaluations are
called by the independent Rust Newton/MNA solver. The published true derivative
retains native F and adds the analytic M*Gmin body-prime junction derivative.

The unchanged original501-coordinate CPU runtime comparison passes all24 mapped
observables (12024 scalar checks). The full original Intel run remains incomplete
after a30second per-child timeout; a separate exact coordinate1 replay succeeds
in36.24seconds. Standalone native checks alone are not an original-deck gain. The thermal-production DLL uses the exact pinned CONSTvt0
expression; older rounded-constant modules are historical. Dynamic analysis is
refused explicitly. See docs/bsim1-runtime.sdoc for stable draft requirements.
