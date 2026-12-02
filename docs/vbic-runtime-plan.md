# VBIC DC runtime vertical slice

Reuse the verified native owner and preserve a separate typed Vbic element. Wire
C/B/E/S in upstream order, all native internal nodes in declared order. Bind only
bounded LEVEL4 four-terminal cards with native topology determined by supported
resistor/TD selectors. No unsupported dynamic analysis may reach a zero-charge
fallback. Follow existing BSIM4 DC stamping and lineage reporting, retaining its
old behavior. Newton uses the existing selected sparse provider.

Auxiliary excess-phase states are normalized coordinates: their native residuals
are audited separately in unit1, excluded from physical power and artificial
node-to-ground Gmin. All electrical KCL/power checks retain their bounds. Validate
private nodes distinct and unavailable to other elements before provider dispatch.
Never publish auxiliary nodes as physical voltages. Reject thermal-port inputs.

Red: tests/vbic.rs fails before typed variant exists. Green: native OP, explicit
AC refusal, topology negative; complete original FO707-point nestedDC comparisons
against stock ngspice; all previous original agreements, Intel circuits and FP64
probe. Add frontend negative/property tests, native randomized checks, scoped
coverage and selected causal mutants. Commit only after actual verification.
