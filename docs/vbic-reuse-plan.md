Current checkpoint: bounded typed LEVEL4 DC integration now uses the safe owner through the ordinary compiler, Newton and selected sparse provider. Original FO executes all707 points but stock-default current comparison still fails; tighter-oracle diagnostics do not earn a gain. The implementation plan below records the initial reuse decision and staged gates; dynamic/thermal/wider analysis gates remain open.

# VBIC model-only reuse and integration plan

The frozen fifty contain six VBIC decks. They need a real level-4 compact model,
not another grammar alias or a Gummel-Poon approximation. Preserve the current
twenty agreements and all original parameters, analyses and observables.

## Reuse decision

Use the already installed ngspice source checkout J:/dev/ngspice-ngspice at
e8285746c73a8229cf922487c8ccfcf6bea61bce. Its VBIC setup, temperature, parameter
catalog and model-load functions form a model-only candidate. COPYING assigns
Modified BSD unless a listed exception applies; inspect/retain exact file
headers, COPYRIGHT/COPYING and modified-facade attribution. No foreign circuit
analysis, Newton, sparse solver or integration loop may be linked into production.
Primary sources:
https://github.com/imr/ngspice/tree/e8285746c73a8229cf922487c8ccfcf6bea61bce/src/spicelib/devices/vbic
https://github.com/imr/ngspice/blob/e8285746c73a8229cf922487c8ccfcf6bea61bce/COPYING
https://designers-guide.org/vbic/

The existing local SpiceSharp3.2.3 / SpiceSharpBSIM3.2.0 assessment is useful as
an independent simulator alternative, but its verified BSIM/Gummel-Poon subset
is not evidence of VBIC support. Do not claim that candidate has a model without
executing it. Whole ngspice wrapping would supply these decks immediately but is
an architectural migration, not authorized by a model-provider addition.
OpenVAF/VA-Models is another candidate; the current OSDI0.4 BSIM3 host rejects
uncollapsed internal unknowns, so renaming its descriptor cannot handle the
VBIC series network. Its exact model/compiler/license combination would need
separate execution evidence. The pinned model-only C candidate reuses our
already-qualified full-internal-node DC provider design with fewer new interfaces.

## End-to-end boundary

The model has four electrical terminals C/B/E/S, internal series nodes, and
optional excess-phase coordinates. A four-current black-box reduction would
lose internal RC/NQS dynamics and must not be presented as full AC/transient.
The optional fifth thermal terminal is tied to ambient only in the bounded
four-terminal profile; active thermal-port semantics need explicit units.
Return the complete ordered node layout, role metadata, residual and Jacobian.
Do not label excess-phase states as ordinary physical port voltages or zero
unavailable charge. The existing BSIM4 DC ABI already handles complete internal
nodes and immutable cloned model ownership, but is explicitly DC-only.

First build a private model-only proof with exact lineage/catalog/topology,
fixed-bias evaluation, unchanged-input limiting refusal, finite-difference
Jacobian checks, NPN/PNP polarity and electrical gauge tests. Include malformed,
buffer, ordering and lifecycle failures. Output/compile/temp/coverage stay on E:.
Keep this evaluation distinct from a runtime-integrated or passing original deck.

After that proof, introduce a typed model family in the shared safe ownership
boundary, separate trusted module configuration and terminal-role validation.
Preserve old BSIM4 ABI/version/catalog/lifecycle tests and permit both modules
in one process. Bind generated level4 NPN/PNP declarations and exact internal
layout through the ordinary compiler/Newton/sparse path. Then verify the original
FO, FG and temperature decks in DC; mixed temperature/reporting options and
device Gmin require real scoped semantics. AC, charge, transient, noise and PZ
remain separate gates. Add StrictDoc requirements and bounded evidence at each
verified checkpoint. No staged prototype or refused operation earns a gain.
