# Composed root device options

Reuse generated ANTLR contexts and the existing ParameterSyntax/SourceRange
records. Add whole-card metadata for TEMP/GMIN literal assignments with supported
reporting companions, retaining individual reporting ranges. Unknown companions
must leave the card unhandled. This is a bounded root-option profile, not general
ngspice option compatibility or a new parser.

1. Red frontend tests: mixed TEMP/NOACCT binds VBIC Celsius; GMIN/NOACCT reaches
   VBIC model Gmin without global shunts; duplicates/conflicts/malformed/nested or
   unknown companions fail atomically. Preserve report-only omissions explicitly.
2. Extend the existing temperature selection boundary to bind both option kinds,
   with root scope and unique declarations across cards. Reject competing .temp
   or TEMP declarations instead of guessing wider precedence. Current literal
   profile preserves the existing direct .temp and DEVICE TEMP behavior.
3. Add optional device conductance to BridgeLimits; apply it to native VBIC and
   BSIM4 contracts. Explicit GMIN on other nonlinear families must refuse until
   their real junction semantics are connected. Pure linear circuits are unchanged.
   ngspice cktsopt.c distinguishes GMIN from GSHUNT; vbicload.c adds Gmin to local
   junction currents/derivatives. Never map it to Newton global-node shunts.
4. Verify original FG/temp against stock ngspice with complete maps and unchanged
   bounds; full frozen50 and current Intel circuit/fault gates. Use bounded actual
   Intel deck runs and retain timeouts as unavailable qualification. Add negative,
   seeded properties, coverage and selected causal framework mutants as relevant.
5. StrictDoc/Sphinx, read-only review, small verified skip-ci branch commit/push.
   All bulk/build/temp/coverage outputs remain in the unique E: run root.
