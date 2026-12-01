# Bounded ASRC scalar functions and extrema

The unchanged bxpressn original reaches `u(0.01)` at line 407. Acceptance is
execution of its original requested analysis, complete mapped comparisons with
stock ngspice and all 155 original control checks. Preparation alone earns no gain.

Reuse the selected ANTLR grammar, ParameterEvaluator and typed native expression
transport. Earlier parser/library reuse decisions remain applicable; no new
dependency or replacement parser is needed. Domain-specific additions are a
separate ASRC constant-function profile and two native extrema nodes. Inspect
ngspice inpptree/ptfuncs and pinned RSpice behavior, without copying implementation.

1. Observe failing constant-function and extrema contracts before implementation.
2. Add ASRC-only u/uramp/u2, exact zero comparisons and monotonic PWL interpolation
   with end-segment extrapolation. Preserve normal numparam behavior, .func
   shadowing/scopes/budgets and structural rejection of inactive runtime probes.
3. Add optional typed extrema factory capability, managed DTOs and native wire /
   value / first-derivative evaluation. Match ngspice's right-operand slope at
   ties; min's value tie retains its left operand. Evaluate both operands and
   reject nonfinite values rather than masking invalid inactive operands.
4. Keep extrema out of the smooth independent-time profile. Preserve depth/node
   bounds, single-control binding and explicit unsupported operation outcomes.
5. Verify the original against ngspice and RSpice, full frozen 50, native and
   managed negative/property/derivative tests, selected mutation checks, measured
   coverage, real StrictDoc parsing and Intel circuit/FP64 gates. Record limits.
6. Review, commit/push a verified checkpoint, update issue 69/burndown and retain
   raw E: artifacts. Never recount the 14 already agreeing originals.

A potential small proof target is interval-index containment in the bounded PWL
search. This slice uses generated syntax plus executable bounds/property tests;
it does not claim a Dafny proof or smooth derivatives at piecewise corners.
