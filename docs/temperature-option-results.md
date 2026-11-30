# Whole literal operating-temperature options

`.opt temp=100`, `.option TEMP=-73` and `.options temp=127` now use the same
source-located Celsius environment as `.temp` and existing DEVICE TEMP. Only
a whole literal option is recognized: expressions, duplicate settings, mixed
physical companions and temperatures at/below absolute zero remain refused.
Nondefault semiconductor temperatures still require their own qualified model;
this spelling change does not invent semiconductor thermal physics.

Two new direct-option cases failed before the change; the existing DEVICE form
passed. The final frontend suite passes1337tests/47prerequisite skips, including
negative whole-card contracts and128seeded temperature properties. A direct
syntax test-project reference makes the mutated assembly owner explicit to
Stryker. The isolated length-guard mutant is killed;2576out-of-scope compile
errors/2236ignored candidates are not kills or broad mutation qualification.
Managed coverage24460/30480lines and7918/11936branches is full loaded-suite scope.

The authored examples/temperature-option.cir OP and six-point DC sweep agree
with ngspice on LU/Faer, including TC1 scaling. It is not an original corpus gain.
The fresh additional50 replay remains5executed-unqualified/45refused/0agree.
No Rust law changed. See evidence/temperature-option-20261130.json and the BSIM4
reuse assessment for the separate model/provider work exposed by those decks.
