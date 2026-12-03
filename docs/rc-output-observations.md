# Grounded-RC output observations

`observation_times_s` is an optional public configured-transient request field. The [example](../examples/grounded-rc-observations.json) uses OP initialization, finite initially-flat EXP forcing, the explicit `xyce710_linear` iteration policy, and separate output queries. Omit the fields to retain ordinary behavior.

The integrator never consumes observation coordinates. Its original `samples`, integration decisions and physical consistency records stay unchanged. Results add `observations.samples`, `observations.info` and `observations.consistency`. At an accepted coordinate the original state bits are reused, including privately retained adaptive fine midpoints. Other coordinates linearly interpolate only grounded storage-node voltages, then solve the original independent R/V/I algebraic network with temporary storage constraints on the same backend. Temporary injection currents are not public capacitor-current observations.

The profile requires OP-initialized independent R/C/V/I, grounded capacitors and storage nodes untouched by ideal voltage sources. Other devices, floating or directly constrained storage, experiments, invalid queries, dimensions or exhausted budgets refuse explicitly. Query accounting reports original signal columns, provider calls, endpoint reuse, and binary64 request/query/public/full-trajectory hashes. Capacitor derivative and energy checks remain `not_checked`; algebraic consistency is not an integration-accuracy or continuous-output proof.

`iteration_control: "xyce710_linear"` is a separate bounded import of Xyce7.10's ERROPTION=1 proposal policy for qualifying initially-flat linear circuits. It disables LTE decisions, reports `lte_evaluated:false`, grows zero-Newton proposals by2, caps each step at one tenth of its event span and preserves the primary clipped-step restart rule. It does not implement all Xyce controller/method behavior. The default imported EXP source dialect remains ngspice; explicit Xyce source semantics are a different option.

The qualification coordinator accepts an optional tenth argument `ordinary` (default) or `algebraic-output-v1`, after admission seconds, backend and max points. The opt-in policy retains the ordinary comparison, then may issue a second request containing only native observation times. It requires identical accepted state bits, raw controller/audit records, same provider, complete maps and exact query rows at unchanged voltage/current bounds. It rejects authored OUTPUTTIMEPOINTS, explicit accepted/reporting grids, UIC and control-origin operations. The second child obeys the same admission/deadline policy and has separately recorded cost.

Private-source BUG986 evidence retains the ordinary67-state/58-failure baseline. Its59 output-only queries agree at295 mapped comparisons on each of LU, Faer and actual Intel. This is a finite ngspice-dialect observation result, not Xyce semantic conformance or improved integration accuracy. Clean-source integration/replay and the frozen50 recount remain separate parent gates. Requirements remain Draft.

## Clean parent replay

Code afbf12d is rebuilt and verified in the J checkout. The complete unchanged
fifty now has24 agreements with the explicit output-query policy and33 complete
executions; ordinary comparison remains23. All previous23 agreements remain.
See [the full replay and limitations](blocked-fifty-rc-20261203.md).
