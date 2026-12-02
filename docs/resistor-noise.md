# Resistor noise

The bounded noise profile supports linear resistors and ideal independent voltage
and current sources. It first computes one DC bias, then transfers each
independent resistor's thermal and flicker current power through the selected AC
solver. The selected input has unit AC excitation; other AC excitations are zero.
Their DC values remain in the bias calculation.

Each resistor requires a complete noise descriptor. `per_copy_ohms` is the actual
temperature/scale-corrected resistance before division by `multiplicity`; the
circuit resistance must equal that quotient. Geometry is in metres and temperature
in kelvin. Effective length and width subtract twice `short_m` and `narrow_m`.
Explicit resistance does not remove flicker geometry. Imported thermal-only
resistors retain native geometry defaults; nonzero imported flicker requires
explicit geometry rather than inventing it from resistance.

The pinned compatibility constant is k=1.38064852e-23 J/K. Thermal current PSD is
4kTG. Flicker current PSD is M KF |I/M|^AF / (Aeff f^EF), where I is the total
biased resistor current. Source powers are uncorrelated and are summed as powers.
Each thermal/flicker contribution is integrated separately with the native
power-law interpolation, including white and 1/f limits.

The optional response `noise` object contains exact-frequency `samples` with
`output_density` and `input_density`, plus integrated `output_total` and
`input_total`. Densities are one-sided amplitude densities (V/sqrt(Hz) or
A/sqrt(Hz)); totals are RMS V or A. `output_unit` and `input_unit` name the base
units, and `representation` is `amplitude_density`. The ordinary response sample
contains the DC bias, not a noise spectrum. `complex_solves` counts logical
complex right-hand-side solves, excluding factor-internal refinement.

An imported logical NOISE operation publishes two ordered control plots: the
spectrum and integrated RMS. Two successive operations therefore retain
`noise1`/`noise2` and `noise3`/`noise4`, including the original scalar `let`,
conditional and exit program. Native qualification captures both plots while
preserving the original physical cards and control commands.

Run [the JSON example](../examples/resistor-noise.json) through a built engine:

```powershell
if (-not (Test-Path -LiteralPath './examples' -PathType Container)) { throw 'Run from the checkout' }
if (-not (Test-Path -LiteralPath './target/release' -PathType Container)) { throw 'Build the release engine first' }
Get-Content -LiteralPath './examples/resistor-noise.json' -Raw | ./target/release/circuit-simulator.exe
```

Reactive/controlled companions and semiconductor, OSDI or XSPICE noise are not
admitted by this profile, even when their ordinary AC behavior is qualified.
Missing inventory, invalid geometry/frequency, zero input transfer and
unrepresentable power arithmetic refuse explicitly. This is not a general
correlated device-noise or adjoint analysis. Requirements remain Draft pending
the recorded qualification and review evidence.
