# Larger bounded circuit preparation

The generated parser accepts the original xpressn and bxpressn regression decks,
but circuit preparation rejects their >128 total nodes before any equation is
assembled. Existing Faer/nalgebra providers and compiler use dynamically sized
indices and matrices. Reusing those providers is preferable to another solver.
This change expands only the declared circuit-node envelope to 512 including
ground; it does not expand source override, AC phasor, element or timestep limits.
The unchanged1024element envelope bounds worst-case MNA size at1535 unknowns
(511non-ground plus1024branch unknowns), about18MiB per dense binary64 matrix.
This is an allocation estimate, not a memory admission policy or performance claim.

Producer/consumer trace: generated frontend/instance expansion allocates root,
hierarchical and synthetic nodes under BridgeLimits; serialized Circuit validates
again; legacy native text parser has an early cardinality check; compiler,
providers, audits and manifest identities consume the same validated indices.
Update all three cardinality checks together. Caller-specified lower managed
limits still apply; reject513nodes before compile and do not publish a partial
request. Native request schema and independent model/source limits are unchanged.

Verification plan: observe128-limit failures first; check inclusive512 and513
rejection separately from element/source cardinality; run analytical512node
resistor ladders onLU/Faer plus16Proptest cases seed2026120102. Execute unchanged
original regressions against stock ngspice with all mapped signals; record
unimplemented control reporting independently. Run full frozen50cohort, routine
Intel and low-levelFP64, relevant negative/mutation checks, actual coverage and
StrictDoc parsing. Artifacts go to a uniqueE:root. No large-circuit transient,
nonlinear universal convergence or performance qualification is implied.

The first executed large-ladder test exposed a second independent256-unknown
CSC/matrix envelope (minimal Proptest witness257nodes). CPU matrix, sparse
accumulator/pattern, dense conversion, complex validation and provider capability
descriptors therefore move together to1535unknowns. No Intel DLL changes:
its existing256-unknown real/complex managed profile stays explicit, with
structured Unsupported before host dispatch above that limit; doubled complex
real blocks remain within the native512bound. Large originals need CPU evidence;
GPU availability must not be inferred from admitting more circuit nodes.

After the first complete replay, xpressn-1 actually solved but its reporting
context exceeded256input vectors; its118checks also exceeded the64-item loop
profile. The reporting context now admits1024input vectors and256foreach items,
while vector/program/executed-command/plot/cell bounds remain unchanged. This is
a generic cardinality expansion, not a deck-name exception. Tests cover inclusive
boundaries, over-limit refusal, borrowed-input ownership and32FsCheck cases
(replay8131,2026120103). The immutable original is re-executed; skipping its checks
would not establish an original-deck gain.
