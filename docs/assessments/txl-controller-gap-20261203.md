> Evidence scope: the Rust `src/` references below describe the private runtime
> snapshot in E:/Artifacts/Spice-txl-runtime-20261203T015246Z/source, now preserved
> separately in J:/dev/spice-txl-experiment. They do not advertise production TXL
> support in this branch. The source-only assessment was independently rehashed
> by the parent; no new circuit run or controller implementation follows.
# TXL controller assessment — source inspection only

Keep TXL publicly deferred. A single bounded private experiment with a distinct native-compatible charge controller is technically justified; it is not yet an accuracy fix. The existing all-unknown Richardson controller assumes coarse and subdivided trials approximate the same smooth evolution. The native TXL clock/history changes invalidate that assumption in the supplied witness. Removing line or source currents from its norm would not repair it.

A charge/predictor controller can preserve authored controls and the existing independent current-comparison criteria as contracts. Source inspection cannot establish that it will meet those criteria. There is an important negative result: with held terminal voltage, local capacitor/Meyer charge and a voltage predictor can remain unchanged while native TXL endpoint current changes with history insertion. Therefore this controller cannot, by itself, certify line-current accuracy. Public admission still requires unchanged full-map agreement and explicit limits; if the bounded experiment fails, defer this native model rather than fit its clocks.

## Concrete evidence and source facts

The supplied isolated-clock-discriminator/evidence.json reports a native-only held-terminal experiment, not a global circuit solve. After5469 prefix records at16.1ns, adding a midpoint before the same endpoint changes port1 current from−7.81955135451938mA to−7.782734357043703mA. The36.816997475677µA difference exceeds the retained0.782955135452µA bound. Its log contains one actual failed test. I inspected the evidence and probe source, and did not execute it. This establishes a subdivision counterexample for that supplied native replay, not universal model invalidity or a formal asymptotic bound.

Pinned ngspice HEAD e8285746c73a8229cf922487c8ccfcf6bea61bce supplies the relevant permissive primary specification:

| Source | Source-inspection finding |
|---|---|
| src/spicelib/devices/txl/txlload.c:53–58,77–105 | The model uses fractional CKTdelta and separately truncated integer-ps current/previous labels; history/convolution updates depend on those labels. |
| src/spicelib/devices/txl/txlinit.c:46 | TXL has no DEVtrunc callback. Native TXL supplies no device-charge LTE estimate. |
| src/spicelib/analysis/ckttrunc.c:24–61 | The default branch delegates to device truncation functions and caps growth at twice the current step. It does not compare all branch unknowns under subdivision. |
| src/spicelib/devices/cap/captrunc.c:28–29; mos1/mos1trun.c:28–32 | Constant capacitors contribute their charge state; MOS1 contributes qgs,qgd,qgb. |
| src/spicelib/analysis/cktterr.c:37–77 | CKTterr combines current-scale and charge-scale tolerances, nonuniform divided differences of charge, method/order coefficients, and TRTOL to limit step size. |
| src/spicelib/analysis/dctran.c:886–928,973–996 | Accepted trial/order decisions, rejected-time rollback and minimum-step handling are part of the algorithm; changing only the norm is not equivalent. |
| src/spicelib/analysis/cktntask.c:99–113 | Source defaults include RELTOL1e−3,ABSTOL1e−12A,VNTOL1e−6V,CHGTOL1e−14C,TRTOL7,NEWTRUNC0,TRAP maximumorder2. These are controller/reference defaults, not permission to loosen our Newton policy. |

The alternate voltage-controlled branch in ckttrunc.c:64–137 uses voltage-node type checks. It is not the default NEWTRUNC0 path. NIpred's extrapolation is compile-conditional (src/maths/ni/nipred.c:19–65; configure.ac:1049); the oracle executable's predictor build option was not independently established here. A predictor is not automatically an additional native default acceptance test.

RSpice was inspected only as guidance: transient/truncation.rs:3299–3356 requires available charge walks for covered integrating families;3360–3419 uses a node-voltage prefix for its non-Xyce fallback rather than all branch unknowns;3422–3583 describes order promotion. Its txl.rs:76–88,240–268 distinguishes fractional clock and integer-grid history merging. This is consistent with the primary ngspice explanation, but neither its code nor tests are a reuse source for this project. No restricted implementation is reproduced here and no clean-room claim is made.

## Differential, algebraic and current semantics

For the bounded MOS1/linear-C/TXL circuit, retain three distinct row laws:

- Physical-node KCL rows are amperes. BE uses Fnew+Δq/h; TR uses Fnew+Fold+2Δq/h. F includes total native line endpoint currents and physical conduction/source terms. Local storage belongs here.
- Native TXL constitutive rows are endpoint ampere equations A(H,t,delta)x−b(H,t,delta)=0 after the existing DC normalization. Their discrete history H is not an ordinary local charge q(x), and must not receive another BE/TR companion or an invented charge LTE state.
- Ideal-source constraint rows are endpoint volts, not integrated KCL. Their current coordinates remain amperes, independently of their row units. Point Newton/update and audit tolerances must remain role-aware and unchanged.

The experiment's current implementation demonstrates the mismatch: src/adaptive.rs:66–97 applies Richardson division and voltage/current floors to every unknown; src/configured.rs:551–640 creates coarse, half and fine native histories and accepts the fine one; txl_history.rs:267–295 commits the accepted midpoint as well as endpoint. Each added native point can change the model, rather than merely estimate a common solution's truncation error.

There is also a real state-production gap. Our newton.rs:359–393 uses the existing averaged Meyer capacitance times branch-voltage increment. mos1.rs:38–42 explicitly disclaims a globally integrable charge law. Native mos1load.c:770–786,821–832 instead maintains each branch's accumulated charge and its OP initialization; NIintegrate:29–39 maintains its displacement current. A compatible CKTterr estimate requires an immutable accepted per-branch charge/current/time ledger. Aggregate nodal C, C(V)*V, or charge initialized arbitrarily to zero cannot substitute: branches can cancel in nodal totals, and the absolute charge scale affects the native tolerance. Linear-C charge is C·V (capload.c:59–81). MOS1 junction charges need their own qualification or explicit exclusion; these two originals author CJ=CJSW=0 and CGSO=CGDO=0. Multiplicity conventions must be explicit; the originals use M1.

## Small private experiment, if chosen

Use an explicitly named experimental charge-control policy, selected only for the bounded grounded MOS1/C/TXL profile. Preserve the old AdaptiveOptions/controller path and its current-LTE promises unchanged for all existing profiles. Do not silently reinterpret current_absolute as CHGTOL, adopt NEWTRUNC's different defaults, or weaken authored/Newton controls. Record effective RELTOL/ABSTOL/CHGTOL/TRTOL, method/order, startup/corner policy and their origins. Reject unsupported controls/families rather than omit their state inventories.

The minimum implementation is a pure nonuniform charge-limit helper plus a bounded per-device accepted-state ledger; a configured-loop policy branch that proposes one endpoint from the committed native prefix; and truthful result metadata. Reuse the existing Newton solve, native facade, rollback, source calendar, budgets, cancellation, physical audits and result mapping. Commit no midpoint merely for error estimation in this policy. Rejected charge/Newton trials must restore charge/current/order/predictor/native history together. A source corner may restart local integration order; it must not erase the TXL convolution prefix. Preserve full retained output states and existing full-map comparator interpolation/bounds.

A voltage predictor may seed Newton or serve a separately documented voltage-error fallback where justified; it cannot stand in for missing line-current accuracy. With no qualified charge inventory the profile should refuse, not assert that an unconstrained charge limit proves accuracy. This scope does not add a general DAE framework or import a foreign solver/scheduler.

Reuse decision: retain the existing model facade and qualify the small owned controller against pinned BSD CKTterr using constructed charge histories. Source reuse/translation from those exact ngspice mathematical files is available subject to their notices; COPYING:13–17,58–70 identifies Modified BSD and retention/attribution conditions. A CKTterr-only reference calculation does not require running a foreign circuit analysis. Do not import dctran/NIintegrate as a new production runtime, copy RSpice's personal-use implementation, or add GPL Xyce code. No new dependency is necessary.

## Bounded acceptance and stop gates

1. Before whole circuits, compare the helper with the pinned CKTterr arithmetic on fixed finite uniform/nonuniform histories, both orders and zero/constant/curved charge. Challenge CHGTOL, TRTOL, tighter authored bounds, finite overflow, invalid time progress and unavailable history. Verify exact restart/order and rollback behavior, and source correspondence. Include branch cancellation so a nodal-charge shortcut is detected.
2. Test accepted Meyer charge increments/current reconstruction independently, including OP offsets and capacitance transitions, plus constant-C analytical current. Keep physical node KCL, source endpoint constraints and both native constitutive rows independently audited. Distributed TXL energy remains unqualified.
3. Retain the held-voltage subdivision witness as a documented negative property of this native-history model; do not turn it green by dropping currents, clamping their differences or changing floors. Check single-path replay/rollback determinism. Explicitly acknowledge that a zero charge/predictor estimate cannot certify that witness's current accuracy.
4. Run only the two byte-identical originals with the actual new frontend request, pinned native oracle, fresh release engine, existing bounded30s process helper and actual leases. Retain every root voltage, original source current and both currents per line. Require all existing full-reference-map bounds, start/stop coverage and metadata/provenance checks unchanged; raw17 observations must remain unrounded. Do not insert reference-grid points into the engine, align clocks post hoc, or silently substitute native CKTdelta. Subsequent backend checks only follow a CPU positive gate. Record method/order, accepted/rejected counts, source-corner behavior, actual work/time and controller identity.
5. If either original misses the existing current bounds, reaches a budget/minimum step, or needs manual grid/bias/control matching, stop and keep TXL private/deferred. No tolerance search, floor inflation, extra cohorts, native refinement campaign or original credit follows. Even both finite passes qualify only that explicit bounded profile, not arbitrary-grid TXL convergence.

Existing REQ-TXL-HISTORY-001 and REQ-TXL-QUAL-001 remain Draft; any future policy requirement must distinguish algorithmic compatibility, pointwise physical validity and full-map numerical agreement. This assessment runs no tests/builds/simulations and changes no repository source. The observer fix execution is a separate preceding task and is not controller evidence.
