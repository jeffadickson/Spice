# Bounded literal-name reporting loops

Generated control syntax now accepts ordered simple-name lists such as
`foreach n first second first`. Literal items are preserved, including duplicates,
and copied before iteration. A header selects exactly one source: the existing
integer-vector profile or a nonempty literal-name list. Names are ASCII letters,
digits and underscores, with a letter/underscore first and at most64 characters.
Quoted strings, numeric literal lists and generic string expressions are outside
this new literal-name profile. Existing lexer/token budgets remain independent.

The semantic item limit stays256, vector length4096, conditional depth8,
command count256 and executed-command budget4096. Typed bypass tests isolate
the256/257 boundary without the separate parser token budget masking it.
Malformed items, mixed sources, iterator writes and string/numeric CP variable
type conflicts produce explicit failures. Borrowed circuit inputs remain copied.

Ordered preparation admits loops only after the last physical analysis. Nested
or conditional loops, loop-driven analyses, plot creation/selection, bookmark
mutation and early loop exits remain refused. A loop's conditional branches may
read results and assign reporting vectors; no command string reaches a shell,
filesystem or physical dispatcher. Existing integer loops retain invariant
numeric formatting, validation and bounds.

The authored example `examples/qualification/literal-control-loops.cir` executes
an actual OP and result-driven branches on Faer/Intel and the same ngspice program.
The existing unchanged xpressn-3 numeric loop is separately replayed; it remains
agreeing and is not a new gain. The selected Stryker scope is the new literal-item
validator, not the whole parser or simulator. Tests, exact source/tool identities,
seeds, outcomes and overlapping coverage scopes are recorded in
`evidence/literal-control-loops-20261201.json`.

The frozen batch remains16/50 on the latest complete numerical replay. This slice
adds zero originals and does not implement the four sensitivity analyses.
Next: generated safe templates and vector-identity substitution, followed by the
complete344-column linear sensitivity driver/result/archive/control path. All
broader requirements remain Draft; no whole SPICE, Linux or production claim.
