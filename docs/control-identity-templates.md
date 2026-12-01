# Bounded generated vector identity templates

The generated ANTLR data grammar accepts doublequoted identity fragments such as
`"$n"` and `"{$gold}.$n"`. Typed assignments bind only n_test, n_gold and vector_
reporting names inside unconditional terminal-loop statements. Expanded values
must be ASCII hierarchical identities of at most128 characters; at most64
fragments and64 command variables are retained. Physical options, conditional
assignments, unknown variables and unresolved vectors fail explicitly. Strings
never dispatch a shell, file operation or numerical analysis.

Bare command-variable references resolve vector identities through the existing
expression evaluator, including a physical-node alias lookup. Missing vectors
remain errors. Numeric comparison flags keep their separate numeric contract.
The lexer reuses generated expression tokens for adjacent arithmetic references;
this is a bounded extension: ngspice interprets `$n_test-$n_gold` as a variable
named n_test-. The shared oracle fixture therefore uses whitespace around minus.
No original corpus input was modified or counted by that authored fixture.

`examples/qualification/control-identity-templates.cir` executes a real OP,
compares physical node vectors against saved golden vectors and checks branches
and exit status through LU, Faer, Intel OpenCL and the identical ngspice program.
This verifies reporting integration, not broad Intel or sensitivity qualification.
The full managed tests include malformed-input, missing-binding and expansion
boundary checks and32 FsCheck cases (replay407,20261201). Scope and measured
coverage are in evidence/control-identity-templates-20261201.json.

The latest full frozen cohort remains16/50 agreeing,21 executing, five diode
numerical disagreements, one fourbitadder operation timeout and28 preparation
refusals. This slice adds zero originals. All344 declared linear sensitivity
vectors and the complete driver/archive/comparison path remain open. Requirements
stay Draft; no full SPICE, Linux or production qualification is claimed.
