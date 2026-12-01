# Requested voltage transfer functions

The selected transfer helper already computed gain and port impedances, but root
`.tf` directives were absent from generated declaration metadata and refused by
requested execution. This slice reuses that helper, binding it to the requested
pipeline's actual prepared circuit instead of preparing another default circuit.
No numerical parser, model or solver is reimplemented.

Root voltage-output/independent-voltage input transfers retain authored order
with ordinary analyses. Eight converged operating-point perturbations at two
amplitudes produce voltage gain and port impedances, with the existing derivative
consistency check. New typed request/result fields pass through the public API
and normal archive command. No native coordinate point is invented for a TF.
Per-perturbation raw responses are not exposed by the existing helper; the
aggregate typed result and original plan/source are retained.

The independent ngspice comparison requires exactly all three named port values.
Native RAW wraps these as voltage vectors even for resistance; physical units
come from the analysis contract. Finite values use absolute1e-6/relative1e-4
bounds. Known open-input results preserve the helper's null-on-success meaning;
their native saturation/sentinel mapping remains explicitly unqualified.

Current scope is root directives, at most16voltage transfers. Control programs,
current-output/input transfers, and old sensitivity model/secondary-parameter
gaps remain refused. In particular, a diffpair deck containing two TFs plus an
unsupported SENS must not be counted passing. Native inspection found576SENS
columns in the original general/diffpair case; the old root-R/V/I helper does
not cover that population. Diagnostic removal of SENS is not an original gain.

See [StrictDoc requirements](requested-transfer-functions.sdoc) and
[bounded evidence](../evidence/requested-transfer-functions-20261201.json).
