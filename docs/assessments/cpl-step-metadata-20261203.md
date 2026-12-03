# CPL actual-step metadata assessment

This is a read-only assessment of product commit fbbd84f and the isolated TXL experiment. Exact source hashes are in `source-manifest.json`. No product files, numerical policies, builds or simulations changed.

## Decision

The Rust controller can preserve the exact step scalar it passes to a solver. It cannot recover another simulator's actual step from accepted endpoint times.

In `configured.rs:516`, the current controller defines `h = next - time` after resolving endpoint caps and events. Copying that value is policy-neutral. Replacing it with `proposed`, an authored maximum step or a rounded picosecond value would change existing numerics.

The controlled stable47 pair illustrates the distinction. It used the same 18 states through 1.028 ns: endpoint-derived delta failed 2 of 68 constitutive checks; measured delta failed none. Both passed 85 external KCL checks. All 64 matrix coefficient bits matched, while the RHS differed by 1.357 µA. This applies only to that known sync-enabled trajectory. It is not stock attribution: enabling sync changed 217 accepted rows to 253, and stable47 differed from stock in 309 numerical checks.

## Existing flow and compatibility

The controller resolves the proposed, fixed, authored and source-event endpoints, computes `h`, and evaluates sources at the endpoint. Generic nonlinear and linear trials pass a step scalar into `newton.rs` or `integrator.rs`. The existing trapezoidal companion applies its established half-step conversion internally. The factor cache already keys on exact step bits.

Adaptive conventions differ between existing paths. With `mid = time + h / 2`, the ordinary first half trial historically receives `h / 2`; the qualified RC first half receives `mid - time`; the fine trial receives `next - mid`. The LTRA path derives its own interval in `line_step` and passes that same scalar to the prepared lumped solve. A blanket rewrite of half-step arithmetic would therefore change behavior.

LTRA `Frame` stores time and six physical values per device, with no used-step field. Native ABI3 `Sample` has the same representation. The native LTRA kernel uses its time history and endpoint safe-step checks, not `CKTdelta`. Preserve that ABI, cache identity and all qualified behavior; do not append CPL metadata to its C layout.

Accepted adaptive half and end frames form the fine trajectory. `History::commit` validates both before appending. Coarse and rejected trials stay private. Publishing midpoint rows changes the public output layout and clears the private midpoint container in `api.rs`, while the model sidecar remains. Any new step sidecar must survive both publication modes. Output-only observation rows must never become accepted integration history.

Audits currently often derive intervals from endpoint times. A new CPL audit must instead receive the retained scalar used by its corresponding solve. Physical storage/KCL integration and CPL endpoint constitutive equations remain distinct row laws, even when both have ampere units.

The historical TXL owner and ABI1.1 facade also reconstruct delta from times. They are isolated experiments, not qualified exact-step consumers. A future TXL actual-step contract needs an explicit new version and admission guard, with its old failures preserved.

## Minimal typed contract

Use a small internal value type, rather than a new controller framework:

    StepMetadata { start_s, end_s, integration_delta_s, method, role, predecessor_sequence }
    AcceptedFrame { sequence, time_s, state_and_line_currents, origin: InitialOp | Step(StepMetadata) }

Copy `integration_delta_s` directly from the exact scalar already passed at each existing solver call. Retain the actual BE or TR startup/restart method. Roles distinguish private coarse/half/fine trials and accepted frames; roles do not change equations. `InitialOp` has explicitly no integration interval. Missing or unknown step data must refuse, not become zero or an endpoint-derived fallback.

Construct this metadata after clipping, immediately before evaluation. Validate finite nonnegative endpoint times, strict time progress, a finite positive used step, predecessor identity and the native cast domain. Do not require `used_h == end - start`: the controlled witness shows why that would discard valid measured metadata. Likewise, do not introduce an unproved `end == start + used_h` requirement across all legacy producers. A private constructor binds metadata to the actual solver call.

The native CPL boundary needs explicit trial endpoint and step, plus each accepted record's endpoint, used step and method. Replay record k with its stored endpoint and delta and the preceding complete V/I state. Preserve DC initialization, the first positive `MODEINITTRAN` load and later native load sequencing. There is no registered accept or truncation callback to invent. Expose both `int((end - used_h) * 1e12)` and the accepted prefix tick; they can differ. Do not round either clock.

## Smallest complete implementation sequence

1. Qualify the explicit-step contract in the private CPL proof first. Exercise complete replay, missing metadata, rollback, failure atomicity, allocation/fatal paths and shared pool ownership. The 18-state pair does not qualify these broader boundaries.
2. Add a small internal `src/step_time.rs` type and pass it through existing call sites in `configured.rs`. Implement a new CPL history owner and safe native owner. Preserve every existing step expression, source event, restart, LTE rule and solver selection. Reuse the existing integrator and Newton machinery.
3. Carry the exact accepted sidecar through `audit_configured.rs` and `api.rs`. Separate physical KCL from endpoint constitutive accounting; retain explicit energy `NotChecked`. No public request field for overriding actual delta or injecting a reference grid is needed. If provenance is exposed, update typed .NET and schema consumers together.
4. Complete the generated P-card metadata, matrix binding, native catalog, full node scatter and current observations. Validate both common terminals as ground in the first profile rather than silently shorting them. Preserve all 4N unknowns and every required voltage/current map.

## Verification and remaining blockers

Required tests include exact-bit forwarding for full, clipped and historical half-step calls; non-dyadic, fractional and same-tick clocks; invalid or missing step metadata; and broken predecessor sequences. Rejected coarse, half, fine, Newton and LTE trials must leave both state and metadata unchanged. Fine-prefix forks must retain their own used steps. Public midpoint modes and output-only queries must preserve accepted history bits. Charge retained metadata against existing logical budgets without raising caps.

Any future CPL cache key must include actual step bits as well as topology, prefix, full V/I and endpoint. No cache implementation is justified yet. Preserve existing RC, MOS, LTRA and unsupported-family behavior. Keep LTRA ABI3 unchanged; version any later TXL adoption separately.

Actual original gates remain the unchanged N2 `cpl_ibm2.cir` transient first, then N4 only after its model profile is qualified. Require complete maps, unchanged physics and controls, current native bounds, a 30-second child deadline, selected CPU backends, bounded real Intel checks and retained provenance. Do not drive integration from reference grids, prune history, impose a tick floor or remove LTE wholesale.

The matching stock delta trace, stock configuration/coefficient correspondence, persistent CPL lifetime, parameter domains and controller compatibility remain unresolved. Preserving metadata alone does not guarantee either original will pass. No new gain or requirement closure is claimed.

## Follow-up proof: the complete trace did not qualify

The subsequent private replay joined all 252 measured intervals in the 253-row
sync-enabled stable47 trace. It stopped at index 98 (8.25 ns): row 5 residual
-51.9866 nA exceeded the unchanged 39.2236 nA bound. It performed 390
constitutive checks and 490 external KCL checks; external KCL had no failures.
Indices 99–252 and the terminal tail remain unattempted. Exact step metadata
fixed the earlier point-17 discriminator but did not qualify the longer prefix.
The cause remains unresolved; do not proceed to public integration on this basis.

Both missing- and zero-delta inputs refused before publishing a replay header.
No model equation, authored input, controller or comparison bound changed.
The experimental allocator's GC compile emits a C4028 const-declaration warning;
this is not a production-qualified native facade. Bounded evidence is in
`evidence/cpl-step-metadata-20261203.json`; the full private matrices and logs
remain under its E: artifact path. Both proposed requirements remain Draft.
