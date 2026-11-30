# Native MOS geometry preparation verification

The frozen additional50 inventory is unchanged. See
[evidence/model-binning-20261130.json](../evidence/model-binning-20261130.json)
for source/runtime/input hashes, raw paths, counts, original comparisons and
coverage. The current checkpoint adds only binning-1.cir: four OP voltages on
LU, Faer and Intel. Individual analysis agreement does not establish execution
of every control/report command.

## Reproduce targeted mutation checks

Use the pinned local dotnet-stryker5.0.0 tool. The committed
`dotnet/Simulator.Frontend.Tests/model-binning-stryker.json` selects source
**character offsets**, not lines. Confirm the exact ModelGeometryBinding.cs
hash and substring5084..5172 before reuse; regenerate offsets after edits.
The selected routine is the Contains endpoint predicate. The report must show
actual tested candidates; ignored/compile-invalid candidates supply no coverage.

Run from a private snapshot onE: containing all required dotnet sources,
projects, locked packages, grammar files, global.json, tool manifest and the
pinnedANTLR jar. Never mutate the live numerical qualification runtime.
For this bounded campaign, the private test project disables default Compile
items and includes only ModelBinningTests.cs. This isolates the meaningful
geometry/permission tests without absent repository integration fixtures.
The ordinary full test assembly is independently run with coverage.

From the snapshot root:

    dotnet tool run dotnet-stryker -- --config-file dotnet/Simulator.Frontend.Tests/model-binning-stryker.json --test-project dotnet/Simulator.Frontend.Tests/Simulator.Frontend.Tests.csproj --break-on-initial-test-failure --output <unique-E-output>

Set TEMP/TMP to an existing uniqueE: child. Check directories before use and
verify the unmutated baseline passes first. The earlier full-assembly private
snapshot attempt had missing ancillary fixtures and was stopped; its outcomes
are not a qualified mutation campaign. Generated safe-mode compile errors
outside the selected predicate remain excluded, not test detections.

Two endpoint-inequality mutations may be semantically redundant: changing the
interior minimum<value or value<maximum to inclusive equality cannot change a
finite result because equality already satisfies the corresponding absolute
endpoint-nearness term. Keep their native Survived status; any equivalence
classification must cite this restricted finite-input domain explicitly.

## Limits

Geometry overlap declaration order, WNFLAG/finger selection, incomplete window
defaults, dynamicBSIM4, broader topology, Linux and generalGPU parity remain
open. RSpice source was inspected as guidance; no source was copied. The native
ngspice model-only facade remains separately licensed and lineage-reported.
Timing probes have different preparation/reporting scopes and do not establish
a solver speed ranking. General fuzzing was not rerun for this bounded slice;
negative tests and seededFsCheck properties cover the changed boundary.

Final targeted run:20baseline tests,13selected candidates,11killed,2native
survivors,0timeouts/selectedcompileerrors/uncovered. Initial8kills/5survivors
motivated three independent exact-threshold/lower-nearness cases. Remaining
IDs3318/3320 are equivalent on validated finite geometry for the endpoint-OR
reason above; native statuses and84.62% raw score remain unchanged. The2601
safe-mode compile errors and2356ignored generated candidates are outside the
selected span and are neither detections nor attempted coverage.
