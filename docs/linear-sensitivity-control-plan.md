# Linear sensitivity/control implementation plan

Status: bounded reporting and the complete bare-root linear sensitivity path
are implemented. Four original programs and344 declared parameter columns now
execute in targeted checks. See linear-sensitivity-execution.md and
evidence/linear-sensitivity-execution-20261202.json for the latest cohort,
source, coverage and qualification. Broader models, sweeps and inactive SI-unit
mapping remain open. Requirements stay Draft in linear-sensitivity-control.sdoc.

## Actual evidence and reuse decision

Fresh unmodified ngspice runs of sens-dc-1, sens-dc-2, sens-ac-1 and sens-ac-2
exit0 and pass5,7,3,6 authored checks. Input/oracle hashes and raw paths are in
`evidence/linear-sensitivity-reference-20261201.json`. Separate reporting-only
copies insert ASCII write commands before the successful quit. Their complete
current plots contain344 engineering vectors (26/149/51/118), plus10 reporting
locals. These altered reporting copies do not count as original-deck gains.

The gap is larger than accepting `setplot`: model/secondary fields, named plot
identity and complex derivatives are observable. Do not implement only the21
checks while silently omitting the remaining native sensitivity population.
Native voltage type labels do not by themselves establish derivative units.

Reuse generated ANTLR control syntax, ControlVectorExecution's copied complex
vectors and budgets, RequestedAnalysis's source-identified operation/result
flow and SensitivitySelection's two-scale symmetric perturbations. No new parser,
solver dependency or command interpreter is justified. The current sensitivity
selector explicitly refuses controls and excludes model/secondary/AC columns;
it cannot be relabeled as complete. Existing external simulators remain oracles,
not a silently substituted implementation of our numerical engine.

## Ordered implementation slices

1. Extend typed generated control commands for plot creation/selection, string
   assignment/comparison and literal-name loops. Add bounded named plot storage
   and qualified references. Reuse constants and old numeric loops; preserve the
   old profile's scalar persistence separately. No shell evaluation or implicit
   file access. Failed selection must preserve state; copied inputs must remain
   unchanged. A small Dafny candidate is selection-state preservation, but an
   isolated proof would not qualify parsing, substitutions or the real runtime;
   prefer integration/property tests first and make no formal-proof claim.
2. Define the supported linear parameter inventory from native source/model
   laws and fresh raw vectors. Identify each active derivative and every justified
   inactive derivative. Never fill gaps with zero. Include resistance/multiplicity/
   scale, RLC values and AC source magnitude/phase conventions. Refuse unsupported
   profiles atomically; retain existing selected-root sensitivity contracts.
3. Connect sensitivity end to end: ControlExtraction and preparation,
   RequestedOperation/RequestedOperationResult, ExecuteAsync, result archives and
   normal CLI/corpus adapters, OrderedControlReporting and comparison signals.
   Use complete named results rather than fabricated native OP/transient points.
   Verify all producers and consumers of PZ/TF-style analytical results when
   adding another result kind. Preserve cancellation and bounded perturbation
   counts, explicit errors and two-scale convergence checks.
4. Execute all four unchanged originals on our normal entry path and ngspice,
   compare the full declared maps and all21 original checks, then run the frozen
   fifty with the existing model provider and fresh log root. Report actual new
   agreeing originals; no syntax-only or partial-check gains. Measure comparable
   timings with preparation/reporting scope explicit. RSpice's analysis-only
   helper is not automatically an equivalent full-control benchmark.

## Verification gates

Add generated-syntax and command integration tests before implementation. Cover
unknown plots/variables, complex references, inactive branches, string injection,
rollback, input immutability and unchanged loop/vector/plot/cell budgets. Test
analytical DC/RC/RLC derivatives and independent ngspice values, including signed
and zero parameters; add seeded property and causal mutation checks on the new
boundary. Measure line/branch coverage with actual scopes. Run actual Intel
circuit/FP64 gates when a numerical checkpoint changes; never substitute CPU
fallback. Parse StrictDoc and run relevant documentation checks. Commit/push
small verified slices, without labeling unimplemented requirements closed.

Raw reference root is recorded in the bounded evidence. The recent TTL local
limiting and same-factor-refinement experiments remain rejected; do not repeat
those heuristics or count their fast failures as a performance improvement.
