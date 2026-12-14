# V2 qualification priorities · 2026-12-12

Decision record following the [six-stage review](qualification-progress.md).
Priorities reflect consequences for a user trusting an ordinary analog design.
Existing StrictDoc requirements remain proposed.

## 1. Make model fidelity visible (ARCH-QUAL-006)

The native BSIM parser accepts a broad set of foundry fields in
`cpp/parser/spice_parser.cpp`. Some accepted names still reach a no-op
branch. The kBsimParams fallback table contains 435 distinct literal names
(counting lowercase alphanumerics and underscores). Some are bound before
the fallback. This inventory size gives no count of implemented parameters.
A successful parse can therefore overstate the physics. The [model inventory](model-inventory.md)
now exposes card dispositions, instance bindings, native scalar values
and reduced BSIM charge modes. Remaining work includes provider revisions,
complete analysis support by parameter and independent validation of effects.
Fail on unimplemented effects
unless a named approximation is selected. Exercise the same policy through
the CLI, C ABI, SDK and schematic. Include a sensitivity test for each
physical parameter in a region where it should affect the result.

Use the existing OSDI path for a pinned production compact-model comparison
before expanding native model families. Require version, licensing, platform,
model-card and temperature evidence. Resolve the [112 BSIM3 zero-body
checks](bsim-bias-grid.md), nonzero CAPMOD profiles, leakage, junction
geometry, charge derivatives, noise and model binning. Include PMOS,
reverse bias and internal series nodes. The current RC [noise evidence](noise-spectrum.md)
covers resistor noise only.

## 2. Retain the complete experiment (ARCH-QUAL-001 through 005, 009)

In `cpp/cli/main.cpp`, AC and DC JSON report counts while CSV carries samples.
A flat CSV rejects multiple analyses. Ordered per-analysis results need
axes, complex values, units, sweep coordinates, applied options, provenance,
failure and partial-result status across every client. Start with one deck
containing nested DC, AC and transient requests. Round-trip every value and
reject a missing signal, a missing reference and an altered interior peak.
Track dialect translation, hierarchy, includes, control flow, source defaults
and options separately from numerical support.

The [diode ramp regression](qualification-progress.md#nonlinear-deck-iteration-limits-and-nominal-diode-voltage)
covers independent ITL1 and ITL4 limits in native batch and live runs.
[Explicit global GMIN](qualification-progress.md#explicit-junction-gmin-and-original-corpus-replay)
now reaches native diode, BJT, MOS, JFET and MESFET junctions. Provider
and power devices remain unqualified. All 19 original decks requesting
this option need SOI or VBIC model support before they can run.
Do not infer option support from the existence of Gmin continuation.

## 3. Establish a nonlinear operating envelope (ARCH-EQ-002, ARCH-QUAL-007 and 008)

Exercise a CMOS inverter under load, a differential pair, a stiff rectifier
and a bistable circuit. Vary supply, temperature, initial state and source
edge timing. Compare all terminal currents, switching delay, integrated
charge, rejected steps, final residuals and replay after rollback. Require
step refinement and agreement between batch, live and resumed waveforms.
The singular cubic regression proves recovery on one scalar equation.
It gives no coverage of multiple operating points or stiff time integration.

## 4. Measure application and scale separately (ARCH-QUAL-010 and 011)

Validate one locked teaching circuit from browser and MCP through the same
solver and waveform store. Include a stale edit, model diagnostic, failed
run and save/reload. Follow with sensitivity, noise, RF and mixed-signal
workloads using independent references. Verilator trace import alone does
not exercise bidirectional time synchronization.

This Windows build uses built-in SparseLu. KLU was absent in CMakeCache.
The previous ladder timings do not establish general speed leadership.
Compare KLU and the built-in providers on grids, transistor arrays and
switching circuits with identical signal retention. Separate preparation,
factorization, solve, output and peak memory. Include ngspice and RSpice.
Keep GPU work behind DEV-GPU-001.

## Charge and startup evidence

Native levels 49 and 54 with explicit CAPMOD=0 now use terminal charge
and its derivatives in `cpp/devices/semiconductor_devices.cpp`. The model
uses effective DC dimensions for CV, constant explicit overlaps, CLC
and CLE for CV saturation and VFBCV for flat-band voltage. XPART below
zero removes intrinsic charge. Zero, one half and one select 40/60,
50/50 and 0/100 saturated drain/source splits. Physical overlaps and
junction capacitances stay on their own pins after channel reversal.
Omitted CAPMOD still selects a reduced approximation. Explicit higher
modes remain usable for DC geometry checks and fail dynamic evaluation.
The test in m2e_rspice_compat_tests.cpp separates these cases.

The batch nonlinear trapezoidal integrator starts with backward Euler
and restarts with it after source breakpoints. Where the minimum step
allows, the initial interval is divided at 1/128 of the span to sample
right-hand displacement current before the first nominal endpoint.
This changes sample counts. Fixed linear trapezoidal integration is
unchanged. The live scheduler has its own startup logic.

Run `./scripts/Measure-MosCharge.ps1 -Engine $exe -Ngspice $ng -Output $z`
from v2 with absolute executable paths and an existing output directory.
The script saves the generated decks, tool hashes, raw references and
signed errors. Windows Release CLI SHA-256
2AE26C68F20BCD79710AAAF86F6185AE25765262B66436AE3B0856D072545427,
ngspice-47+ SHA-256
12BC57018AA5142D28065704D09BC6B06DA2A3886F7864CA042ED4824CCF910F.

At 300.15 K with W/L 2/0.18 µm, 4 nm oxide and Vbs −0.2 V,
compare signed voltage-source branch currents at 1 pA + 1e−4 relative.
AC checks the imaginary part under unit gate excitation at 1, 2 and 3 MHz,
eight biases/partitions per level. All 192 values passed. This checks
the gate column of the capacitance matrix. The other columns remain open.

The transient uses a 0.8 to 1 V gate ramp over 10 ns at Vds 1 V.
Compare all four currents at each ngspice time using linear interpolation
between native samples. Of 1,656 positive-time observations, 1,005 missed
before the startup change, 54 missed with backward Euler alone, and zero
missed after resolving the first interval. Including the DC point gives
1,664/1,664 passing. These are generated fixtures without corpus credit.

### Verification scope

MSVC Release build with Ninja at three jobs. CTest passed all 19 targets,
including 4,500 malformed inputs (seed 0x5eed2026). Run the expanded
`./tests/Qualification.ps1 -Engine $exe -Output $z` separately for 1,867
assertions including the reverse ramp. Removing the quadratic ratio term
from the channel moment failed the level 49 partition check. This was a
single isolated mutation. LLVM coverage from the public script only was
2,701/10,063 lines and 1,449/8,538 branches in analyses.cpp,
semiconductor_devices.cpp and spice_parser.cpp combined. No full native
coverage was measured. The .NET 11 suite passed 142/142 with Coverlet
17,614/19,993 lines and 5,866/8,582 branches in the managed assemblies.

Local evidence under E:/Artifacts/Spice-gates-1797101399296 includes
low-field/cv-daee6e51e5d24d6c878e6e78e60be7ce, low-field/cv3-test.log,
native-clang-cv4, mutant-cv and results-cv-final.
