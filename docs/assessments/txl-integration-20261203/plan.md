# Grounded TXL integration trace and bounded implementation proposal

Source inspection/design only. No source edits, builds, model evaluations, oracle calls or agents. Current inspected source hashes/HEAD are in source-hashes.json. Existing private proof reports are historical evidence read here, not re-executed or product qualification. The earlier unit-contract hold is historical. Root reports ABI0x00010001 DC normalization/proof success; this reviewer inspected the updated normalization/version but did not execute it, and the final proof packet remains separately owned. Require the exact new ABI and DC-normalization catalog flag; do not accept the old all-A header as equivalent.

## Initial scope and model identity

Use a distinct Element::Txl and native/txl-host, never Element::Ltra or its callbacks. First public candidate is configured OP-started native-TXL/TR only, grounded reference terminals, one shared native model/topology with the declared original-family parameter envelope. Retain existing qualified MOS1 drivers/intrinsic Meyer and explicit capacitors plus ordinary R/V/I companions: both originals require them. Reject LTRA/TXL mixing, distinct unqualified TXL model groups, floating commons, parser high-R/L three-pi fallback, semiconductor families beyond that MOS1 subset, AC/noise/PZ/TF, raw zero-start/UIC/arbitrary distributed initial state, and unsupported method/control combinations explicitly.

Original paths under pinned corpus tests/ngspice/transmission:
- txl1_1_line.cir SHA40be94a0d077cee9b01afe7c8c912e50a88f5e8936ba74b82db8d3c933064c87.
- txl2_3_line.cir SHAb7eefcd2bcfdff5498de39348c51c122fd3ee4dfcbddca0a5d452201c6c4b58f.
Both request TRAN0.2ns/47ns/max0.1ns and use R12.45,L8.972n,C.468p,G0,length16. Qualification must cover all mapped nodes/currents, not just PRINT. No hardcoded deck identity in product dispatch; capability/parameter boundaries must come from reviewed model contracts and tests.

## Producer and ownership boundary

Promote only reviewed facade glue/header/build support to native/txl-host/{provider.c,abi.h,lib.rs,Build.ps1}, reusing pinned source/build/header-census infrastructure and exact allowlist/license notices. Existing LTRA ABI3 remains untouched. A safe Rust owner checks exact capability/layout/catalog/hash/limits, topology-only sizes, finite sorted COO/RHS, index/unit maps, clock validity flags and error classes. One shared topology owns all TXL signal nodes and two entering currents per line, not one independent context per element. Rust/provider serialize the whole native global scope; replay reconstructs complete accepted prefix and tears down the full native graph/pools on every trial/fatal. No shallow clone/copy_tx assumption, no caller pointers retained, no same-call failure retry.

Provider local unknowns: compact signal nodes1..S then two branch currents per line; local COO zero-based. Columns V/A, all provider rows A after explicitly dividing only the native DC voltage branch row AND RHS by finite positive R*length. Do not apply that transform to transient rows. Header/result metadata must retain raw/native mixed-unit origin, transform, branch declaration order, resource limits and source pin. Global independent voltage-source rows remain V: all-provider-A does not mean all-global-MNA-A.

Pinned TXLload:53-73 computes int(t*1e12), int(delta*1e12), int((t-delta)*1e12), then adds native0.1*CKTgmin including cross-node entries. Preserve its entire COO, including these terms; do not replace it with ordinary diagonal shunts. Bind root CKTgmin explicitly from the authored/default physical option, record value/origin, and keep it separate from Newton continuation Gmin. First profile can refuse unsupported overrides rather than silently retaining another value.

## Frontend, compile and DC initialization

Grammar already recognizes txl cards (SpiceParser.g4:77); selected lowering only recognizes O/LTRA at OperatingPointBridge.cs:561-569. Add TxlPreparation.cs for Y/TXL, grounded references, complete parameters and native fallback-envelope checks. Add typed Client Txl/TxlModel and schema/sourcegen, retain original model/terminal/parameter provenance. Existing LtraPreparation.cs is a validation pattern, not a model alias. RequestedAnalysis.cs:170-179/336-337 and TransientSelection.cs:133 need a distinct TXL admission/OP-initialization path; old line-family guards stay.

compile.rs:235-249 currently allocates exactly one branch for voltage/inductor/controlled-source elements; LTRA has no global branch currents and stamps a DC terminal admittance at279-285. Add a typed per-TXL two-branch map with collision-free stable public IDs, topology-local-to-global scatter, complete node/current dimensions and explicit residual-row roles. Never synthesize fake zero-voltage sources or use a source branch control alias for these equations. DC uses the actual normalized native MODETRANOP matrix plus existing MOS1/R/V/C DC assembly; initial state supplies all signal voltages and both currents for every line.

newton.rs:623 onward currently scales all appended branch rows as voltage equations and voltage_constraints_infeasible scans that whole suffix. Add row-unit metadata: TXL constitutive rows use current tolerance; source constraints retain voltage tolerance. Coordinate updates remain V for nodes/A for every branch, as adaptive.rs:74 onward already assumes. Merit/constraint checks/raw residual diagnostics and any future nonlinear trials must use row roles, not branch-column role. Source continuation newton.rs:1300-1310 must scale only independent excitations, never native physical gmin or native history terms. Preserve existing DC paths when no TXL is present.

## Native companion versus Rust integration

Existing LTRA Reduced/Prepared (ltra_history.rs:164-218/423-511) eliminates its two native currents and modifies old RHS for Rust TR. This is a reuse pattern for ownership/scatter, not a valid TXL equation substitution: the requested TXL map retains both global currents and the full shared native COO.

Add src/txl.rs and src/txl_history.rs. Freeze one native TXL A_t,b_t per trial from accepted prefix and candidate time. For an R/V/I diagnostic fixture, solve assembled base+native companion directly with the selected verified provider. For the actual MOS1/C originals, keep existing nonlinear conduction/charge BE/TR assembly for those components, but insert TXL's constitutive residual A_t*x-b_t exactly once at the endpoint, with its analytic constant trial Jacobian. Do not feed those branch rows through generic Fold+Fnew+2*deltaQ/h or through StepperTR a second time.

Node KCL is different: use actual old/new TXL entering currents (and native physical gmin terms) with the existing integrated MOS/C TR node balance. Verify the provider's node rows are the expected physical current incidences/gmin with declared RHS, rather than assuming arbitrary COO rows can all receive the same integration transform. Old TXL branch-equation residual must be zero/excluded from generic old-conduction addition; it must not be obtained by evaluating the new companion at the old state. This row-specific coupling is the main mathematical gate. Native lifecycle startup is MODEINITTRAN then MODEINITPRED, not an automatic Rust BE replacement of the TXL law. Report each family's actual startup/history policy honestly.

## Scheduler, rollback, error control and audits

configured.rs:544-574 already has coarse/half/fine native trials;646-653 commits midpoint+endpoint only after gates. Reuse that transaction pattern with a separate TXL history: full S+2N records, exact binary64 times, actual mid-time/next-mid deltas. Coarse/half read immutable accepted history; fine reads accepted history plus a private half frame; rejection/fatal/cancel discards all trial frames. Preserve existing budgets and validate full stride/count products before native calls. Existing LTRA delayed-source/event/max-step rules are model-specific: do not import its physical delay cap, truncation callback, quadratic interpolation or Schur cache as TXL policy.

TXL's registered DEVaccept/DEVtrunc are NULL (txlinit.c:46/49). Expose native maxStep only with a validity flag; no implicit controller change. Retain increasing real times that share integer ticks, no rounding or hidden1ps floor. Preflight exact cast domains/operation order and distinguish accepted_previous_tick from cast((trial-delta)*1e12). Reconstructed delta from accepted times is declared provenance, not observed internal ngspice CKTdelta.

Adaptive voltage/current comparison naturally includes the two explicit A coordinates. Do not additionally count derived copies as independent LTE observables. Native clock discretization makes nominal Richardson order2 an estimate requiring boundary tests, not a global error proof. Existing scalar/attempt/record bounds remain; private facade1024-sample ceiling may constrain even470 nominal intervals plus retained halves, so original47ns performance/resource success is not promised.

Audit endpoint constitutive A*x-b independently from the assembled global solve using a fresh native replay of the accepted prefix; also check source/node KCL with actual endpoint currents for BE and integrated old/new currents for TR companions as appropriate. Keep TXL native constitutive agreement distinct from ideal telegrapher/passivity/energy claims; distributed energy remains NotChecked. Preserve reported native equilibrium drift, do not clamp it. api.rs:268-287 is the existing accepted-half-interval audit hook; api.rs:336-349 emits node/branch units and must expose both TXL currents with stable names and clock/model provenance.

## Native reference and qualification boundary

Use a TXL-specific observation-only projection in RequestedQualification, plus TxlModuleProvenance.cs/source-inventory integration. Reuse existing bounded Child30s/tree cleanup. Native RAW can serialize15-digit times across integer-ps boundaries: historical fixture index78 was RAW1.25ns/tick1250 versus full17 value1.2499999999999998ns/tick1249; time-only loss reproduced the failure, value-only loss did not. The17-digit fixture replay450 rows is finite same-fixture evidence, not universal CKTdelta parity.

Preserve RAW and add post-run set numdgt=17/wr_singlescale/wr_vecnames/wrdata for all required maps. Explicit aliases `let ... = y1#branch1` and `y1#branch2` are mandatory: native RAW duplicates both as i(y1). Bind every alias/dimension/order and reject missing/ambiguous columns. Generalize the existing bounded17-digit proof-table reader, retaining exact timestamp bits, and feed complete validated observations to the existing comparator; do not globally weaken RAW identity rules or schedule reference points with null-current observers. Product adaptive times stay independent; no native-grid forcing. Reference actual internal CKTdelta remains unobserved unless separately instrumented and qualified.

## Small gated sequence and tests

1. Review the final ABI0x00010001 DC-normalization packet and metadata before promotion; contract tests: nonunit R*length matrix/RHS scaling, DC/TR unit split, gmin cross entries, equal ticks/cast edges, missing-current/COO/sign/branch-order faults, allocation/fatal/BUSY/capacity atomicity and A/B/A interleaving. No public admission.
2. Add private Rust owner/compile map and one RVI native-companion solve fixture; full-node/current directional residual/scatter checks, tied/shared topology and row-role tests, provider identity/no fallback, explicit refusals. Retain2currents/line.
3. Add private MOS1/C coupling and configured coarse/half/fine tests: independent endpoint branch laws plus TR node balance, no duplicate old branch residual, source continuation/gmin separation, rollback/minstep/cancel/budget, native sub-ps/boundary clocks and known equilibrium drift. Compare against the registered native lifecycle, not a guessed ideal model.
4. Only after coherent gates, admit the bounded frontend profile, inspect real StrictDoc and source/coverage/property/mutation evidence; normal release LU/Faer/actual Intel and complete unchanged two originals at existing bounds/deadlines. Track both current aliases and every root map. No gain until complete requested execution/reference agreement; no public claim from model-only or prescribed-history evidence.
## Explicit residual/Jacobian contract for the first MOS1/C profile

Let x contain global node voltages, existing source currents and both TXL currents per line. Let x0 be immutable accepted state. For a trial end t, freeze native A_T(t,H),b_T(t,H) once from complete accepted prefix H. Partition native rows into physical node rows L and endpoint constitutive rows C. Let F_B(x,t) be the existing base MOS1/resistor/current-source/source-branch node current residual, excluding TXL. Let D_B(h,x,x0) be the existing explicit-capacitor/Meyer storage companion and its existing analytic Jacobian; this notation does NOT assume Meyer is a globally integrable state-Q function.

BE node rows (diagnostic/base startup only where independently admitted):

    R_N = F_B(x,t) + D_B(h,x,x0) + L_new(x)
    J_N = J_F_B + J_D_B + A_T[node_rows,:]

Native-TXL/TR candidate node rows, in the same doubled convention as existing Rust TR:

    R_N = F_B(x,t) + F_B(x0,t0) + D_B(h/2,x,x0)
          + L_new(x) + L_old(x0)
    J_N = J_F_B + J_D_B(h/2) + A_T[node_rows,:]

Here L_new=A_T[node_rows,:]*local(x)-b_T[node_rows]. L_old is the actual accepted port-current incidence plus the declared native physical gmin terms, not A_T(new)*local(x0)-b_T(new). Validate the first provider profile's node-row incidence/gmin/RHS structure, or retain/replay the accepted endpoint stamp explicitly. No native history term is silently interpreted as base charge. Node Newton rows remain amperes with unchanged current bounds; the independent TR audit may report half this doubled residual as mean current balance without loosening Newton acceptance.

For every TXL branch constitutive row, irrespective of Rust base storage method:

    R_C = A_T[branch_rows,:]*local(x) - b_T[branch_rows]
    J_C = A_T[branch_rows,:]

Do not add old branch residual, double A_T, multiply by h, or interpret those A rows as voltage constraints. For independent voltage sources keep endpoint equations S*x-v_source(t), J=S in volts, with no old constraint residual. Implement a narrow TXL-profile row dispatch such as IntegratedNodeKcl / EndpointVoltageConstraint / EndpointTxlConstitutive; coordinate roles V/A are a separate map. Preserve legacy non-TXL equations/call paths.

Unit-normalization source inspected after root's update: private facade.c SHA dcf79ffcec44464cd203f44d744fd9e2f1a7d9e1f3e80b992de844179941f2aa, txl_experiment.h SHA67d8653e6ec52d9e4b2e1465f50524c8af701b1f3750e0c3bae1cb0f95887a2b. Header now0x00010001 and explicit DC voltage-row/Rlength catalog flag. This read is not a fresh proof/build or a module qualification claim.

## Concrete producer gaps and first implementation file set

The generated grammar alone is insufficient: InstanceExtraction.cs:29 currently observes O but no TxlContext/Y; InstanceBinding.cs:100 has four-port arity for S/O only and:125-126 binds O->ltra but no Y->txl. Add the Y observation/arity/model-family route and its documentation/tests before TxlPreparation lowering. Keep existing lexical/source-range ownership; no handwritten TXL lexer. Reject unqualified per-instance overrides/multiple incompatible shared model groups. `length` is TXL model spelling, not LTRA `len` by alias.

Proposed small owned file groups (after final model packet review):
- native/txl-host plus Cargo path integration; exact pinned TXL source allowlist and current source/header/tool inventories, no vendor-tree copy.
- src/{circuit,compile,topology}.rs: distinct variant, both-current unknown IDs, local/global scatter, DC stamps and independent row-law map. Topology connectivity must reflect the line's actual DC relation, not treat a grounded reference token as an ideal short.
- src/{txl,txl_history}.rs plus narrow configured/newton hooks; no generic history-framework migration or LTRA numerical changes. Existing integrator/AC paths must explicitly refuse TXL unless using its qualified companion route.
- src/{adaptive,audit,audit_configured,api,power}.rs: A-coordinate budgets, independent endpoint/native-history checks, actual source/MOS/cap current semantics, both public port-current IDs, lineage/clock metadata and explicit unavailable distributed-energy handling. All exhaustive Element matches must be reviewed; no default zero physics.
- Client request/result/sourcegen/schema; Syntax InstanceExtraction/InstanceBinding; Frontend TxlPreparation/OperatingPointBridge/TransientSelection/RequestedAnalysis; qualification TXL provenance and clock/alias observation adapter. Retain existing generic comparator and provider identity policy.

First original-local maps have two signal nodes/two line currents for the one-line kernel, and six shared signal nodes/six currents for the three-line kernel. Other global MOS/source nodes remain outside the provider-local topology and are scattered through the global MNA map. The global states additionally include source currents; provider-local size is not the global unknown count. A small RVI diagnostic proof is only stage2 and cannot qualify the MOS1/C originals.
