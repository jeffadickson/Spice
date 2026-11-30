# Meyer trapezoidal vertical slice

Reuse the existing Rust Meyer law and complete dynamic residual, rather than
add another device kernel or dependency. The physical nodal identity is
(Fnew+Fold)/2 + average(Cnew,Cold)*delta(Vgate-Vterminal)/h = 0.
Meyer storage is a path-dependent capacitance law, not a global energy potential.
The independent audit must assemble this identity over returned element states,
not call the production Jacobian/residual. No global-energy proof is inferred.
Pinned RSpice classic Meyer/continuation code is a guide; exact source artifacts
and references remain external test inputs, not product source reuse.

1. Observe direct Newton and independent analytical audit tests fail before code.
2. Implement independent endpoint audit and qualify shared dynamic trial path;
   keep native BSIM refusal, initial/source-corner BE restarts and raw caps.
3. Update obsolete current-policy tests without relabeling frozen mutations;
   admit the frontend method only after actual runtime tests pass.
4. Qualify authored and unchanged native-admitted originals, every requested
   analysis/native coordinate and supported mapped signal. Keep dense-output,
   convergence, reference and budget failures separate; no weakened bounds.
5. Run meaningful broad/property/mutation/coverage/StrictDoc and Intel gates;
   publish actual counts and open limits, then coherent skip-ci dev checkpoint.

Dafny is not selected for this trial: real-arithmetic charge identities would
not establish floating-point, nonconservative Meyer or iterative solver behavior.
Use finite analytical, corrupt-state and independent ngspice/RSpice evidence.

Outcome: the bounded runtime/audit/frontend slice is implemented. Original
source-corner current comparisons remain open, so original-deck compatibility
is not complete. See docs/meyer-trapezoidal.md and evidence/meyer-trapezoidal.json
for actual tests, partial mutation scope, review and qualification limits.
