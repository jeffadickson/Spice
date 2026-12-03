Classic Gummel-Poon DC boundary
========================================

The optional ``SPICE_GP_HOST`` module supplies the complete qualified classic
Gummel-Poon DC law. Preparation queries the selected module's actual setup node
order and post-temperature profile; it does not infer internal nodes from RB or
RC. All local coordinates are volts, terminal residuals amperes, and Jacobian
entries siemens. The model is admitted only with a true DC Jacobian, no dynamic
charge capability and equal effective RB/RBM after temperature processing.

The required ABI is exactly ``0x00010001``. Effective temperature is the native
instance temperature: explicit TEMP wins, otherwise ambient plus DTEMP applies.
Model TNOM is separate. The old ambient-only metadata module is refused by both
regular entry points, even with the same device-source pin.

The typed ``gummel_poon`` element retains collector, base, emitter, substrate and
all private nodes. Scalar maps preserve original numerical values and native
catalog identities. Typed polarity is the sole polarity authority. Authored
``LEVEL=1`` is retained as a selector; it is not passed to a native setter.
Unknown or aliased catalog inputs, variable effective base resistance, RCO and
unqualified analyses refuse. Existing bounded BJT composition stays separate.

A zero-volt collector sensor reports full external collector current. It is not
universally equivalent to native intrinsic ``@q[ic]`` when substrate currents
contribute. Original independent source-current maps retain their own identity.

The three supplementary original DC cases execute on LU, Faer and Intel with
independent physical audits. Their default stock-ngspice full-map comparisons
still disagree: 41 failed map-points of 294 checks per backend, with no missing
maps. One separately labelled tighter/no-bypass diagnostic per case agrees on
all maps against the unchanged product responses. This does not qualify the
original defaults or increase the frozen corpus count. The existing counts remain
24/50 under the explicit observation policy and 23/50 under ordinary comparison;
GP adds zero supplementary agreements.

The managed loader uses one trusted module per metadata transaction, globally
serializes calls and destroys the context before unload. Qualification binds the
selected binary, wrapper, pinned sources, support source, compiler and captured
include hashes. This is source correspondence evidence, not a hermetic-build or
signature claim. The requirement contracts remain Draft in
``gp-managed-binding.sdoc`` and ``gp-dc-integration.sdoc``.
