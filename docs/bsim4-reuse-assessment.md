> Latest geometry checkpoint:10of50agree;15execute,5unqualified,35refused,40remaining.
> Full Faer replay completed; binning-1OP agrees onLU/Faer/Intel. See evidence/model-binning-20261130.json.
> Earlier counts below are historical.

> Current implementation:9of50originals agree;14execute,5remain numerically
> unqualified and36refuse. Native Rust graph/Newton wiring and ABI1.1 are done.
> Read the executed-lineage section below and evidence/bsim4-lineage-20261130.json.
> The initial assessment/candidate numbers below are historical, not current status.
# BSIM4 reuse assessment — 2026-11-30

This bounded assessment addresses nine original BSIM4_v4p82 decks in the current
additional-fifty inventory. It does not add a BSIM4 device to the product. The
product cohort remains five executing, zero stock-default agreeing, fifty open.

## Evidence and recommendation

Prefer the exact Berkeley4.8.2 C model behind a narrow model-only native adapter,
leaving Newton, analyses, history acceptance and selectable solvers in Rust.
Do not retype thousands of compact-model equations or substitute BSIM3/MOS1.
The official archive has an explicit ECL2 license and notice, giving a more
concrete starting point than an unlicensed extraction. Adapter extraction and
numerical qualification remain open; a source download is not implementation.

SpiceSharpBSIM is a useful independently executable comparison and API reference,
but this screen does not qualify it as an exact4.8.2 replacement. Its4.8.1-tagged
model, framework sweep policy and remaining NMOS gate-current disagreements are
material gaps. Whole-simulator integration would also move Newton/analyses away
from the accepted product architecture; this evaluation authorizes no migration.

## Candidates and exact source identities

| Candidate | Primary evidence | Observed fit and limits |
|---|---|---|
| Berkeley BSIM4 4.8.2 | [official release page](https://www.bsim.berkeley.edu/models/bsim4/), [archive](https://www.bsim.berkeley.edu/BSIM4/BSIM4_4.8.2_20200101.tar.gz), SHA25604878dcfa5ef22ce50798011cc76d31aa97bcbaaab1e8c52dc1cc5078fe872c2 | LICENSE.txt declares Educational Community License2.0, copyright2020UC; NOTICE identifies CMC/public releases. b4ld.c repeats the ECL notice. Exact C equations, setup, temperature, charge and matrix/state coupling must be isolated; no compile/execution claim for an extracted kernel. |
| SpiceSharpBSIM3.2.0 + SpiceSharp3.2.3 | [source tag](https://github.com/SpiceSharp/SpiceSharpBSIM/tree/01110d6f7bb579af950fcdc6cf92d5b35263dbcf), NuGet package SHA256caedbe93c55ccaa83daf0e36f0ce008665d64e43d8f071270b4617e92f547746 | Package declares MIT/SvenBoulanger; repository/package metadata identify the exact commit. Source model is headed4.8.1 and defaults version4.8.1. Its runtime accepts the authored4.82 string; that is not equation-version conformance. No source copied into our kernel. |
| VA-Models BSIM4/OpenVAF | [model-specific header](https://github.com/dwarning/VA-Models/blob/main/code/bsim4/vacode/bsim4.va), [OpenVAF compact-model guidance](https://openvaf.github.io/docs/help/compact-models/) | Header declares CC-BY-NC4.0 and an unofficial C-to-VA translation. Do not infer permissive production redistribution from the VA-Models collection or compiler license. Existing BSIM3 OSDI host is fixed11parameter/four-terminal, accepts only sp_bsim3v3 and refuses uncollapsed internal unknowns; it cannot simply load BSIM4 gate/body networks. No new VA compilation or production dependency. |
| RSpice native BSIM4 | [pinned source](https://github.com/JaimeHW/RSpice/tree/29c28a022625fd7cc2c56ead1cce2d3066663074/crates/rspice-core-devices/src/device/mosfet/bsim4v8) | Restrictive Personal Use1.1; inspection only, no equations copied. Separates model/size/temperature/evaluation, internal gate/body topology and mode-specific charge. Existing conformance binary executes all nine original requested sweeps and passes its live ngspice print-column comparisons. |

The official4.8.2 update document describes GIDL/GISL, noise, CF/default and
parameter-initialization changes since4.8.1. Those are documented version gaps,
not a diagnosed explanation of this screen's gate-current errors. The source
root J:/dev/ngspice-ngspice is a separate4.8.3-capable checkout at e8285746c73a8229cf922487c8ccfcf6bea61bce;
its existence is not proof of an isolated reusable model ABI.

## Executed candidate screen

Our existing generated parser/catalog/evaluator supplies model assignments,
instance geometry, original source names/ports and nested DC settings. All
model/instance parameters must bind in the candidate; none is ignored. Original,
expanded and resolved-source hashes are checked; a review-found expansion
identity gap was fixed and has a causal negative test.

The candidate framework's ordinary LinearSweep dropped endpoints on these
floating grids (e.g.354 versus360points). Its last axis changes fastest, whereas
SPICE lists the inner axis first. The adapter reverses axes explicitly. A
separate native-grid diagnostic feeds the fresh reference axes to the candidate
without changing model parameters or original ngspice controls. Replay is not
ordinary framework grid conformance, and none of these counts is a native
product deck repair. The first attempts also missed ordinary TEMP options;
those are retained as failed setup, and the shared generated metadata is fixed.

Final native-grid diagnostic compares3300DC coordinates over nine decks, with
all root/source/terminal voltages and voltage-source currents. Bounds remain
1uV/1nA absolute plus1e-4relative; missing data is not zero.

| Original | Points | All mapped columns agree |
|---|---:|---|
| test4 |180|No:43gate-current coordinates, max9.0362nA|
| test1 |360|No:120gate-current and2drain-current coordinates|
| test11 |360|Yes|
| test5 |450|No:69gate-current coordinates|
| test12 |450|Yes|
| test3 |420|No:120gate-current and2drain-current coordinates|
| test8 |360|Yes|
| test9 |300|Yes|
| test10 |420|Yes|

A single bounded refined-reference diagnostic for test4 retained the same43gate
failures and9.0362nA maximum difference. This does not establish a cause or
qualify other refined references. No tolerance was relaxed.

RSpice's live-reference runner passes9/9original print-column comparisons at
1nA+1e-4relative; each deck prints two voltages and drain-supply current. These
comparisons do not cover the candidate screen's extra gate-current column.
Initial invocation without explicit live-reference configuration reported no
oracle; it is retained as unavailable, not a failing physical model. Runner
wall timings include reference work and are not comparable solver benchmarks.
The old RSpice timing-only probe refuses nested DC, so its speed data is
unavailable for these inputs; no fabricated three-way speed ranking is given.

## Native integration work still required

1. Extract exact model setup/temperature/current/charge dependencies with full
   ECL notice and file provenance. The bounded fixed-bias kernel below now runs;
   product wiring and general internal-state evaluation remain open.
2. Define a typed parameter catalog and opaque process-configured trusted host;
   model cards cannot select code paths. Preserve SPICE geometry/density units.
3. Describe all internal unknowns and stamps (gate/body/source/drain/NQS) before
   Rust MNA compilation. Do not collapse physical resistance/charge silently.
4. Expose F,Q and full G,C with explicit terminal orientation. Rust owns current
   Newton vectors, independent audits, accepted history and rollback; never call
   a foreign simulator's analysis or integration loop from the provider.
5. Qualify NF, polarity, nested DC and27/100/-55C first, then AC and transient
   charge separately on CPU and actual Intel checks. The candidate3300points
   do not close these native requirements.

Raw evidence: E:/Artifacts/Spice-bsim4-screen-20261130T140827Z. Candidate/negative
coverage, seeds, full frontend tests, scoped mutations and limitations are in
[evidence](../evidence/bsim4-reuse-20261130.json). Production change this checkpoint
is only whole literal TEMP-option preparation; no native numerical law changed.

Verification checkpoint:1337frontend tests pass/47prerequisite skips; managed24460/30480lines(80.24%) and7918/11936branches(66.33%). Candidate5tests pass including64FsCheck cases replay7011,2026113007; worker58/59lines(98.3%),78/108branches(72.22%), third-party physics unmeasured. Four Pester contracts pass; normal+negative orchestration286/319commands(89.66%), not branch coverage. One selected TEMP length-guard mutant is killed;2576out-of-scope compile errors/2236ignored are not kills.167real StrictDoc documents parse. Routine actualIntel circuit/provider gates and independentUHD630FP64 seed18117 pass; no new model-GPU claim. No new broad fuzz campaign, Linux or NativeAOT qualification. The ordinary-grid rerun (with temperature/axis handling corrected) still mismatches point counts on all9decks.

## Exact C fixed-bias extraction checkpoint

The exact official4.8.2 C model now builds and executes in an isolated executable
on MSVC and LLVM23.1.6. Only model metadata, setup, temperature, load, AC stamps,
geometry, checking and official device-support functions are linked. Our private
callbacks allocate internal nodes and matrix entries; they contain no circuit
solver. Integration requests explicitly fail. The simulator product is unchanged.
See [probe instructions](../evaluation/Bsim482.Kernel/README.md) and
[bounded evidence](../evidence/bsim482-kernel-20261130.json).

Each compiler passes23tests, including32FsCheck cases replay7091,2026113011,
three ngspice default/reverse/PMOS operating points and deterministic signed
Jacobian checks. Tests distinguish intrinsic query charge from physical terminal
history charge. Review found polarity and reverse-body history initialization
bugs; both are corrected. Two authored reversions reproduce actual wrong-bias
failures: PMOS -1V became -.5V; reverse body0V became -.905469V. These are bounded
fault-injection checks, not a general C mutation score. Empty/nonfinite bias and
unsupported parameter/version/NQS states refuse. A gate-resistance fixture retains
its fifth unknown; it does not establish a solved parasitic operating point.

Owned facade LLVM coverage is83/93lines(89.25%) and120/184branches(65.22%). Compiled
upstream C is5486/14365lines and2507/6314branches under this small profile; this is
not full compact-model qualification. Three acquisition/output Pester negatives
pass; negative-only command coverage17.27% does not measure the complete build.
167real StrictDoc documents parse. Existing16Intel circuit/provider checks and an
independentUHD630FP64 probe pass; BSIM4 remains unavailable on those product paths.

The additional50 remains5execute/45refuse/0stock-default agreement/50open. No
candidate, fixed-bias or authored fixture earns an original-deck gain. Next is a
trusted opaque native ABI with typed parameters and arbitrary ordered local-node
biases, connected end-to-end through preparation, MNA, independent audits and
Newton. The existing BSIM3 four-terminal interface cannot silently replace the
BSIM4 internal gate/body/drain/source topology. Then rerun the nine unmodified
original DC decks at their original grids, full signal maps and unchanged bounds.
Full Q mapping, accepted/trial rollback, product AC/transient, temperature/finger
profiles, Linux, packaging and speed comparisons remain open.

Followup:24LLVM tests include refusal before creating scratch outside the artifact
root; MSVC23 above remains separate. The replay helper validates compiled input and
executable hashes and pinned unchanged headers, while allowing EOF-only source
cleanup. Both authored faults were replayed after these safeguards.

## Opaque DC ABI checkpoint

The exact kernel now has an opaque C interface with typed scalar discovery,
owned context/geometry lifetimes, frozen setup and a complete local-node F/G
contract. It is consumed by real C# native calls, not yet by the Rust circuit
engine. The host supplies all internal voltages; the provider never solves them.
Only the11bsim482_* functions are exported; no private simulator object is public.

40combined contracts pass (24prior probe and16ABI). Final MSVC16ABI contracts
pass separately. Verification includes16FsCheck cases replay7093,2026113013,
five-node gate and eleven-node NMOS/PMOS Jacobians, repeated/interleaved models,
conservation/common-mode checks, immutable error buffers and five independent
ngspice terminal-current fixtures including100/-55C and an authoredNF5 case.
Derived voltage overflow initially faulted the model; the new early guard returns
input failure before upstream mutation and preserves readiness. Output arrays
are poisoned withNaN to expose missing writes rather than accept default zeros.

Two authored topology faults are detected: allowing truncated input nodes and
collapsing the internal gate. This is not a general C mutation score. LLVM owned
provider coverage is141/145lines(97.24%) and168/246branches(68.29%). Compiled
upstream C5112/13814lines and2559/6252branches remains partial model evidence.
167StrictDoc documents parse; three Pester acquisition/output negatives pass.
Existing16Intel circuit/provider checks and independentUHD630FP64 pass, with no
BSIM4GPU claim. Geometry-knot cleanup was inspected and exercised, not proved
with LeakSanitizer. Calls must be serialized; Unicode diagnostic paths, Linux,
fullQ/C/history, AC/transient, product packaging and speed remain unqualified.

No original deck was repaired by this interface alone: the additional50 remains
5executing/45refused/0stock-default agreeing/50open. Next is the safe Rust binding,
complete graph/MNA/audit/Newton integration and then the nine original DC decks.
See evidence/bsim482-abi-20261130.json; raw artifacts remain under
E:/Artifacts/Spice-bsim482-abi-20261130T161255Z. Model equations were not rewritten.

## Executed lineage resolution

The exact4.8.2 adapter now executes nine original DC decks, but four NMOS decks
differ from the stock47+ oracle. Inspection of the pinned b4set.c:207 dispatch
shows that VERSION4.82 matches the earlier prefix4.8 and selects4.8.3. A model-only
compatibility extraction preserving that upstream branch removes the first
deck's43gate-current failures without solver or tolerance changes. Subsequent
complete LU and logically resumed Faer replays agree on all nine originals and
3300coordinates. This is native Rust circuit solving with a reused C model,
not foreign simulator analysis execution. Full maps, including gate current,
are retained. The configured provider's ABI1.1 lineage is explicit in results.

The compatibility source retains its ECL2/header notices and the ngspice source
pin. Owned glue bridges metadata, memory/diagnostics and terminal initialization;
no equations or VERSION dispatch are changed. A diagnostic-list cleanup patch
preserves the original allocation owner. Malformed geometry exposed an unbound
IFerrorf callback and a real crash; unchanged negative tests pass after binding
it. See evidence/bsim4-lineage-20261130.json and the updated50-deck burndown.
Nine of50agree;41remain open. General model/dynamic/platform/packaging and speed
qualification remain separate; the exact4.8.2 model lineage is not relabelled.
