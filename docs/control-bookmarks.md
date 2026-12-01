# Reporting plot bookmarks and comparison

This bounded continuation of the named-plot profile implements `set gold =
$curplot`, copies between existing reporting bookmarks, `setplot $gold` and
`strcmp __flag $curplot $gold`. Other safe bookmark targets use `local_` or
`testvar_`. Comparison targets use `__`; simulator/global options are not
silently treated as reporting strings. Generic string templates and literal-name
loops remain open, as does the complete sensitivity driver.

The generated ANTLR productions own command structure. Typed commands carry
variable identities, not executable command text. Numeric comparison flags are
global to reporting, independent of per-plot vectors. They preserve zero and
ordinal ordering sign; C strcmp's nonzero magnitude is not portable. Negative
flags remain parenthesized numeric atoms under power-before-unary precedence.
No strings are passed to a shell, file API or numerical analysis dispatcher.

The new profile permits at most64 stored bookmarks/flags. Existing command,
execution, depth, vector and plot limits remain unchanged. Inactive runtime
branches do not resolve missing assignment operands. Frontend admission refuses
conditional bookmark assignment because subsequent plot binding would need a
path-sensitive plan. Known unconditional bookmarks restore the appropriate
per-plot local-name scope before `unlet` admission. Failed preparation publishes
no physical operations.

The authored OP/DC example runs through requested preparation, actual Faer and
Intel OpenCL results, reporting and the same ngspice control program. It is not
an original-deck gain. The frozen fifty remains15 agreeing/35 remaining; four
original sensitivity programs still need templates, loops and all344 declared
engineering derivative vectors, beyond their21 checks. Evidence and test scope:
`evidence/control-bookmarks-20261201.json`. No full SPICE, speedup, Linux or
production qualification is claimed.
