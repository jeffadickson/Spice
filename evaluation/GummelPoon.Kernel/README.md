# Classic Gummel–Poon model-only DC kernel

This package reuses pinned ngspice e8285746c73a8229cf922487c8ccfcf6bea61bce BJT device sources under the selected files' UC notices and default Modified BSD terms. Build.ps1 verifies clean pinned inputs, retains COPYING/notices and records actual compiler/source/config/transitive-header hashes. It links no circuit parser, Newton, linear solver or analysis runtime. Rust owns the circuit and solver.

Experimental ABI1.1 (exact 0x00010001): complete local C/B/E/S followed by actual setup-created voltage nodes; F entering each node in A, true G in S. Native ground0 is reserved; arrays are local0-based. Intrinsic-node metadata retains aliases. Only post-temperature effectiveRB==RBM is qualified as trueG. Presence of RCO (even0), variableRB and dynamic charge are unsupported. Scalar inactive DC parameters are preserved, not treated as dynamic capability. Q is unavailable, never zero-filled.

The original E proof had8636 assertions/955 FD comparisons/3 intrinsic-offdiagonal fault discriminators; independent NPN/PNP temperature fixtures128current checks at1e-9A+1e-4relative max3.44e-15A. CanonicalLF package rebuilt from this directory and repeats8636/955/3 and128checks. Evidence/source identities remain separate from the original295326... DLL epoch. Detailed raw data and historical variableRB negative are under E:/Artifacts/Spice-gp-kernel-20261203T052528Z; runtime/canonical package epoch E:/Artifacts/Spice-gp-runtime-20261203T061333Z. No whole-circuit gain follows merely from these model tests.

Build using installed MSVC/PowerShell7 and a fresh E output:

    ./Build.ps1 -SourceCheckout <existing-clean-pinned-ngspice> -HostCheckout <existing-simulator-checkout> -Output <existing-E-parent>/fresh-build
    ./Test.ps1 -Root <existing-E-parent> -Build fresh-build -HostCheckout <existing-simulator-checkout> -Output <existing-E-parent>/fresh-proof

Both scripts check directories; Test.ps1 uses a30-second owned child deadline and preserves evidence before throwing on timeout/nonzero exit. Its historical failure-propagation defect has separate real-child RED/GREEN evidence. No ordinary RAM cap is imposed. Compile ./CompareNative.cs with the repository's pinned SDK10 and explicit E artifacts/GrammarOutput/AntlrJar; its four native children each have30-second tree cleanup and8MiB RAW bounds. This helper is managed, not NativeAOT.

Scope limits: no variableRB trueJacobian, RCO/quasisaturation, charge/AC/TR/noise/PZ/sensitivity, Linux or general physical-law proof. Separate Clang whole-file coverage is not MSVC binary coverage. Framework fuzz/property, source mutation and allocation-fault injection were not part of the original C proof. New Rust/core qualification and its own coverage/negative/property/mutation evidence are separate.

The effective-temperature metadata correction has a separate epoch: profile temperature is actual native instance TEMP in kelvin (explicit TEMP wins; otherwise circuit ambient plus DTEMP), while nominal temperature is model TNOM. Historical ABI1.0 returned ambient and is now explicitly refused; no native equation or layout changed. The corrected proof has8706 checks/955 FD comparisons/3 fault discriminators plus128 unchanged independent native current checks. Historical8636/FB9 evidence remains retained, not rewritten.
