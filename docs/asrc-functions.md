# ASRC functions and finite extrema

The generated grammar already represented the failing expressions. The missing
behavior was function evaluation and typed model construction. The existing
ANTLR grammar, ParameterEvaluator, macro adapter, native scalar tree and physical
audit are reused; there is no replacement parser or new dependency.

Input-independent ASRC expressions support `u`, `uramp`, `u2`, exact zero
comparisons, and monotonic PWL tables in either direction with end-segment
extrapolation. Ordinary `.param` admission stays separate. Declared functions
retain precedence and existing scopes/budgets. Nonfinite PWL spans, ordinate
differences, distances, products and results refuse explicitly; arbitrary extreme
coordinate robustness is unqualified. Source-waveform endpoint behavior remains
separate.

Single-control `min`/`max` use explicit managed/native binary nodes. Both operand
domains are checked. Comparisons avoid an overflow-prone absolute-value rewrite.
Minimum value ties retain the left operand; maximum ties retain the right. Both
selected Newton slopes use the right operand at ties. These are explicit SPICE
corner conventions, not classical derivatives or global convergence claims.
Pure-time admission still refuses extrema pending a breakpoint contract.

Primary-source references are pinned ngspice `inpptree.c`/`ptfuncs.c` at
`e8285746c73a8229cf922487c8ccfcf6bea61bce`, and RSpice core-netlist `expr/eval.rs`
at `29c28a022625fd7cc2c56ead1cce2d3066663074`. RSpice's EQ0/NE0 epsilon differs
from ngspice's exact comparisons; stock ngspice ASRC is authoritative here.
No external simulator implementation is embedded.

The unchanged bxpressn original requires 1090 terminal reporting names, including
all current aliases and source settings. The reporting envelope is now 2048
names; vector, loop, command, plot and plot-cell budgets stay separate. Its
selected replay agrees on 622 mapped physical values and executes all 155
authored comparisons with zero failures. The complete frozen-cohort replay took
675.684 seconds with matching source/content provenance: 15 agree, 20 execute,
five executed decks remain unqualified, one execution fails and 29 refuse
preparation. This adds one original; 35 remain.

`examples/qualification/asrc-extrema.cir` exercises both operand orders on OP and
original DC coordinates. It is authored and earns no original-deck gain. Bounded
verification and coverage scopes are in `evidence/asrc-functions-20261201.json`
for this checkpoint. Timing observations have explicit scope limits; no universal
GPU, performance or SPICE qualification follows from these finite checks.
