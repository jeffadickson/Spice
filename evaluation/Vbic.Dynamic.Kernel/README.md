# Model-only VBIC storage evaluation and optional QC interface

This evaluation reuses the pinned VBIC1.2 device code and the existing
`evaluation/Vbic.Kernel/provider.c` context to evaluate complete local **F/G/Q/C**
at fixed bias. It does not change DC ABI1, `native/vbic-host`, the frontend, or any
production solver. Circuit AC, transient, PZ, noise, accepted-history integration, active
thermal ports and Linux execution remain unimplemented by this project.

`dynamic.c` is model glue; `contracts.c` includes the existing unmodified
`provider.c` in the same translation unit, then includes that glue. The original
context, callbacks, parameter setup, topology and DC evaluator are reused. There
is no second maintained provider or vendor source tree here. `Run-Proof.ps1`
uses the existing `Build-VbicProvider.ps1` and `HostTools.ps1` infrastructure and
stages all native inputs, scratch space and outputs in a fresh artifact directory.

## Run with existing tools

On the qualified Windows x64 development host, from the checkout root:

```powershell
$repo=(Get-Location).Path
if(!(Test-Path -LiteralPath $repo -PathType Container)){throw 'Checkout missing'}
$upstream=Join-Path (Split-Path $repo -Parent) 'ngspice-ngspice'
if(!(Test-Path -LiteralPath $upstream -PathType Container)){throw 'Pinned source missing'}
$artifacts=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
if(!(Test-Path -LiteralPath $artifacts -PathType Container)){throw 'Artifact root missing'}
& (Join-Path $repo 'evaluation/Vbic.Dynamic.Kernel/Run-Proof.ps1') -SourceCheckout $upstream
# Optional separate fresh run, using the already installed LLVM tools:
& (Join-Path $repo 'evaluation/Vbic.Dynamic.Kernel/Run-Proof.ps1') -SourceCheckout $upstream -Coverage
```

The helper generates a unique output directory below `CODEX_ARTIFACT_ROOT` (or
`E:/Artifacts`). An optional `-Output` must name a nonexistent child of an existing
artifact directory. Existing evidence is never overwritten. TEMP/TMP, compiler
outputs, profiles and model diagnostic logs are run-specific. Successful runs
print the assertion summary and manifest path. No tool or dependency is installed.
The native build requires the existing MSVC toolchain; coverage additionally
requires the existing LLVM installation under Program Files.

## Model and boundary contract

The proof uses the exact prepared ordered coordinates; it does not reduce to a
four-by-four terminal model. Its authored configuration prepares
`c,b,e,s,collector,base,emitter,substrate,collCI,baseBP,baseBI`, with `xf1,xf2`
when TD is positive. Actual order/roles are emitted for every case. The provider
continues to hold its fifth thermal reference at ambient; an active fifth
coordinate is refused even when RTH is present on the four-terminal model.

Evaluation seeds both `CKTrhsOld` and branch `state0` through the original fixed-
bias DC evaluator, refuses native limiting, and uses `MODEINITSMSIG` to obtain
unintegrated branch storage and derivatives. Signed electrical Q retains model
polarity, both cross derivatives, substrate and external overlaps. A cleared
native AC matrix at unit omega yields full C. No native Newton, integration or
analysis runtime is called. PZ loader calls in the contracts only produce fixed-
bias stamps; they do not search poles or zeros.

The original `Run-Proof.ps1` functions are **static internal evaluation helpers**, not a public ABI.
`evaluate_checked` accepts element counts for each output array and requires the
complete local coordinate count. Successful output arrays must be disjoint;
alias detection is not implemented. All output arrays publish together only after
complete finite validation. Invalid inputs/capacities leave outputs unchanged.
Actual native model failure poisons that context; recreation is explicit and
separate. The optional exported interface below adds checked metadata, alias/capacity
contracts, recovery and serialization checks while preserving DC ABI1.

Scalar parameters use the unchanged native catalog and units. Unknown names,
vectors/non-scalars, non-1.2 `vers`, invalid area/m and invalid temperature/Gmin
remain refused by the existing provider. Numerical qualification is restricted to
the authored parameter/bias cases in `contracts.c`: NPN/PNP, forward/reverse,
TD off/20ps, M1/M2, 27C and zero Gmin. It is not qualification of every admitted
parameter or model regime.

## Two unit conventions, one explicit reference scale

The proof's local dimensional interpretation uses electrical coordinates in volts
and **A-equivalent** TD coordinates `i_eq = I_ref*u`, with `I_ref = 1 ampere`.
Electrical and auxiliary local F rows are in amperes; electrical Q is coulombs;
auxiliary storage is A*s. Local auxiliary-column G is dimensionless and C is in
seconds. Auxiliary storage is a device constitutive state, not physical terminal
charge, and is excluded from electrical charge/KCL sums.

Existing public `state(...)` coordinates and `device_state` audit rows remain
**dimensionless** under `VBIC-RUNTIME-002`'s one-amp normalization. They are not
relabelled by this proof. For the current normalization, public auxiliary
coordinates are `u=i_eq/I_ref`, residuals `r=F_aux/I_ref`, and storage
`q=Q_aux/I_ref` (seconds). The exact native equations correspond to
`F1=I_ref*u2-Itzf`, `F2=I_ref*(u2-u1)`, `Q1=TD*I_ref*u1`, and
`Q2=TD*I_ref*u2/3` in local A-equivalent rows.

To consume the local matrices in that public convention, use
`G_public = S_row * G_local * S_coordinate` and likewise for C, where
`S_coordinate` is `I_ref` on auxiliary columns and identity on electrical
columns, and `S_row` is `1/I_ref` on auxiliary rows and identity on electrical
rows. The resulting blocks have these units:

| Row / column | G | C |
| --- | --- | --- |
| Electrical / electrical volts | A/V | C/V |
| Electrical / public auxiliary u | A | C |
| Normalized auxiliary / electrical volts | 1/V | s/V |
| Normalized auxiliary / public auxiliary u | 1 | s |

At the chosen numerical reference value one, scalar entries match while their
types differ. Numerical equality does not prove typed-unit equivalence. Any
future runtime adapter must trace and update Newton step scaling, adaptive error
norms, auxiliary/physical current audits, Gmin exclusions, result metadata and
history storage together. This project changes none of those consumers.

## Reproducible checks and limits

Contracts challenge independent signed-Q finite differences against full native
C for M1 and M2; 256 retained seeded directional checks; electrical-only Q/dQ
conservation and gauge invariance; independently nonzero intrinsic/parasitic
cross terms and substrate storage; exact overlap and TD identities; M2 Q/C
normalization; unchanged DC F/G; separate native complex PZ stamps versus G+sC;
and malformed inputs, native failure, unchanged output canaries and explicit
recreation. Every random direction is retained with seed `20261202` using the
MSVC CRT standard-library `rand`. This is a finite randomized derivative
campaign, not a general fuzzing campaign or mathematical proof.

F/G equality reuses the existing DC evaluator inside the executable, not a
separately loaded baseline DLL. AC/PZ stamp checks share upstream laws and are
not independent physics or circuit-analysis qualification. Mixed-unit maximum
absolute derivative differences are retained as diagnostics, not a dimensionless
global accuracy metric. Test derivative bounds do not modify any production
solver, physical-audit or external-comparison tolerance.

The version2 run manifest binds declared native/owned source hashes, original facade equality,
compiler/flags, actual executable, output hash, scope and paths. It also records
before/after file membership and SHA256 inventories for the upstream src/include
tree, original standalone compatibility headers and staged native/include tree,
plus reused Build-VbicProvider/HostTools/helper script hashes. The staged and
original compatibility inventories must agree. These are conservative potential
include-directory inputs, not compiler actual-use tracing or SDK/system-header
binding. Unchanged boundary inventories cannot detect a change reverted entirely
between the snapshots.

A separate fresh `-TestHeaderInventory` run checks unchanged and deliberately
changed/added/deleted header fixtures using the same census/comparison functions.
Only newly owned E fixtures are modified. The coverage path uses a local
`$coverageProfile` and does not repurpose PowerShell automatic `$PROFILE` metadata.
Optional coverage
reports and JSON describe only the linked native proof. Historical E-only manual
mutations and earlier fixture failures are separately retained; their outcomes
are not a general mutation score or newly repeated promoted-source campaign.
See `docs/vbic-model-storage-proof.sdoc` and the bounded evidence record.

## Optional exported fixed-bias interface

`provider_qc.c` adds four optional symbols to a separately built module named
`spice_vbic_qc_v1.dll`; it includes the unchanged legacy provider context and
`dynamic.c`. It never overwrites the old trusted DC module. Legacy DC ABI1 stays
unchanged. `vbic_qc_abi_version`, `vbic_qc_capabilities`, `vbic_qc_get_info_v1`
and `vbic_evaluate_fq_v1` form one coherent optional group. Missing or malformed
QC metadata refuses dynamic use while valid legacy DC remains available.
`provider_qc.h` documents full prepared dimensions, per-output element capacities,
checked written extents/disjointness, private finite publication, status and
recreation. Live valid caller allocations/context lifetime are preconditions;
these checks do not make arbitrary invalid pointers safe.

The 32-byte info declares version 65536, capability 1, coordinate/row convention 1,
policy 3 and exactly Iref=1 A. Unlike the original proof's A-equivalent diagnostics,
exported auxiliary coordinates and residuals are dimensionless, auxiliary Q is
seconds and electrical Q is coulombs. The facade owns conversion; a consumer must
validate the declared convention rather than transform twice. The block-unit
table above applies to exported G/C. Ambient-only means the thermal coordinate is
clamped zero: RTH=300 can leave the native selfheat flag enabled for a four-terminal
model. Active fifth-port electrothermal behavior is outside qualification.

Callers must externally serialize all lifecycle, configuration, DC and QC calls
through one module-wide lock. Thread-local active-context storage alone does not
make the shared native callback infrastructure reentrant. The owner must preserve
its existing model-slot/module lock order. Failure atomicity is not a hardware
multi-buffer transaction. Native failure discards the context; later recreation
is explicit and separately checked, with no same-call retry.

### Exported proof and adjacent provenance capsule

The following helper interfaces were executed against E-only source staging on
the qualified Windows x64 host. Repository-layout execution is a separate
promotion check; it is not implied by those E results. From a checkout containing
these files, use existing tools and a fresh output directory:

```powershell
$repo=(Get-Location).Path
if(!(Test-Path -LiteralPath $repo -PathType Container)){throw 'Checkout missing'}
$upstream=Join-Path (Split-Path $repo -Parent) 'ngspice-ngspice'
if(!(Test-Path -LiteralPath $upstream -PathType Container)){throw 'Pinned source missing'}
$artifacts=if($env:CODEX_ARTIFACT_ROOT){$env:CODEX_ARTIFACT_ROOT}else{'E:/Artifacts'}
if(!(Test-Path -LiteralPath $artifacts -PathType Container)){throw 'Artifact root missing'}
$run=Join-Path $artifacts ('Spice-vbic-qc-'+[guid]::NewGuid().ToString('N'))
if(Test-Path -LiteralPath $run){throw 'Fresh output required'}
$helper=Join-Path $repo 'evaluation/Vbic.Dynamic.Kernel/Run-ExportProof.ps1'
if(!(Test-Path -LiteralPath $helper -PathType Leaf)){throw 'Export helper missing'}
& $helper -Repository $repo -SourceCheckout $upstream -Output $run
if($LASTEXITCODE){throw 'Export proof failed'}
$writer=Join-Path $repo 'evaluation/Vbic.Dynamic.Kernel/Write-QcModuleManifest.ps1'
if(!(Test-Path -LiteralPath $writer -PathType Leaf)){throw 'Manifest writer missing'}
& $writer -ProofManifest (Join-Path $run 'manifest.json') -ProviderDll (Join-Path $run 'code/spice_vbic_qc_v1.dll')
```

For a separate fresh instrumented proof, pass `-Coverage` to Run-ExportProof.
Outputs, TEMP/TMP and profiles remain run-specific under the artifact root. The
writer refuses an existing adjacent capsule and emits
`spice_vbic_qc_v1.manifest.json` of kind `vbic_qc_fixed_bias_v1`. Explicit compiled
and include roots bind the exact model allowlist, owned source, reused tools,
compiler and conservative before/after include memberships. This is not compiler
actual-use tracing, complete SDK binding or protection from reverted intermediate
changes. The writer itself is a separately hashed postbuild producer.

`export_contracts.c` exercises the actual exported DLL and an independently
created legacy-module context. The final E normal and coverage runs each recorded
3,077,785 assertions with zero failures; totals are canary-heavy, with eight base
model profiles rather than millions of physical scenarios. Provider wrapper
coverage was 42/42 lines and 71/82 branches; full linked scope differs and is listed
in the evidence record. Two deliberate output-alias/publication faults were
caught, not a Mull or general mutation score. Allocated-span checks use 128 seeded
cases; two distinct contexts execute 64 calls under one external mutex. Six
separate-process capability probes cover absent/available/partial/version/info/
info-status cases and preserve DC. Parent replay of the frozen executable passed
on the same machine; it is not external review. See
`evidence/vbic-dynamic-abi-20261202.json` for exact hashes, scopes and limitations.
The same commands also passed from the actual repository layout, with a separately
recorded C-only module build and companion. That rebuild is not the selected
module used by the separate AC integration tests. No circuit analysis or
original-deck gain follows from this model/ABI project.
## Source and license allowlist

Exact upstream pin: `e8285746c73a8229cf922487c8ccfcf6bea61bce`.
The only compiled native device/support translation units are
`vbicsetup.c`, `vbictemp.c`, `vbicload.c`, `vbicmpar.c`, `vbicparam.c`, `vbic.c`,
`vbicacld.c`, `vbicpzld.c`, and `devsup.c`. Shared owned glue adds
`ngspice_glue.c`; `contracts.c` includes the original owned `provider.c` and
`dynamic.c`. Native model headers are `vbicdefs.h`, `vbicext.h`, `vbicitf.h`,
plus existing standalone compatibility and upstream ngspice headers.

No vendor files are copied into Git. The builder checks the pin/clean source
inputs and copies exact files into each E run, retaining author notices and
ngspice `COPYING`/source notices. `COPYING` assigns Modified BSD to these paths;
VBIC headers retain UC Regents, Colin McAndrew and Dietmar Warning credits.
No restricted RSpice or Xyce implementation is used. This is not a formal
clean-room or redistributed-product qualification claim.
