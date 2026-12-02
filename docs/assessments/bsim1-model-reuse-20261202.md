# BSIM1 model-only reuse assessment

This is source inspection for a remaining frozen original, not implemented support
or a new passing deck. The active independent Rust core and replaceable solvers
remain the user's selected architecture. Existing native model-only reuse avoids
rewriting BSIM1 equations or introducing another parser, Newton solver or runtime.

## Representative input and acceptance

`tests/ngspice/bsim1/test.cir` in the frozen corpus requests 501 DC gate-voltage
coordinates for five NMOS devices and prints five supply currents. A gain requires
the unchanged original, every coordinate and the existing complete mapped signal
comparison against stock ngspice. Source inspection and selected bias probes do
not satisfy that acceptance criterion.

The original includes RSH=35; default drain/source square counts are each one.
Native setup therefore creates drain/source prime nodes: six local nodes per MOS,
ten additional unknowns across the five devices. A four-terminal-only adapter or
silently disabling series resistance would change the circuit.

## Reuse decision

Prefer the existing full-node model-only interface in
`evaluation/Bsim482.Kernel/provider.h`, the ownership/catalog pattern in
`native/bsim482-host`, and the external MNA integration in `src/bsim482.rs`,
`src/newton.rs` and `dotnet/Simulator.Frontend/Bsim482Preparation.cs`. BSIM1 needs a
distinct model identity and parameter catalog; the BSIM4 kernel and model defaults
cannot be substituted. Reusing the interface does not establish model conformance.
A separate handwritten BSIM1 equation implementation has no demonstrated benefit.

Pinned primary source inspected:
`ngspice e8285746c73a8229cf922487c8ccfcf6bea61bce`,
`src/spicelib/devices/bsim1/{b1set.c,b1temp.c,b1ld.c,b1mpar.c,b1par.c,b1eval.c,b1moscap.c,b1.c}`.
Dependencies include the device voltage limiters. Existing host callbacks provide
local matrices, node creation and diagnostics; no legacy analysis runtime is needed.
No restricted implementation source is copied.

## Contracts that must be preserved

- Native TOX, DL and DW use micrometres, while instance length/width use metres.
  Preserve original TOX=.03; do not apply BSIM4 oxide-unit rules. See b1temp.c:41-83.
- XPART is a flag setter despite the original numeric spelling 1.0; TEMP is a real
  model parameter. Use native parameter kinds rather than assuming all are real.
- Seed native voltage states from all supplied local node voltages, disable bypass,
  and verify that device limiting did not evaluate a different bias. See b1ld.c:350-375.
- Preserve native body-junction Gmin and CONSTvt0 conventions. Do not replace them
  with a newer temperature law without separately specified evidence.
- Retain native six-node topology and assign private coordinates to the instance.
  Test full KCL/Jacobian and external current reconstruction, including series drops.
- Admit DC only initially; charge, AC, transient, noise and additional selectors
  remain explicit gaps until separately implemented and qualified.

BSIM1 source headers carry UC copyright notices. The pinned root COPYING assigns
the default Modified BSD terms and lists no BSIM1 exception. Preserve notices and
source/binary conditions in acquisition/build evidence. Restricted third-party
source is unnecessary for this implementation route.

## Unavailable evidence

No BSIM1 module was built or executed for this assessment. Parameter completeness,
full-node stamping, derivative checks, polarity, malformed inputs, measured
coverage, mutations and original-deck agreement remain unverified. Stock stopping
criteria may still produce strict comparison differences after correct model reuse;
retain those differences rather than changing bounds or claiming a completed deck.
