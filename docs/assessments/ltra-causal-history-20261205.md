# Causal LTRA history correction — December 5, 2026

The ABI3 model boundary now applies two guarded corrections to the pinned ngspice
RLC convolution kernel: causal support for the first delayed H2 interval and no
coefficient-tail truncation at zero chopping tolerance. Histories, ABI, model
parameters and authored comparison bounds are preserved.

`evidence/ltra-causal-history-20261205.json` records source and module identity,
finite fault replays, component coverage and raw evidence paths. Reproduction:
run `native/ltra-host/Build.ps1` with the pinned ngspice checkout and a fresh E:
output directory; then run the authored owner/runtime suites with SPICE_LTRA_HOST
set to that built ABI3 DLL. The builder runs the independent-series/quadrature,
analytic ramp, lifecycle and cache tests. These native tests are finite numerical
checks, despite the historical filenames containing “proof”.

All four explicit correction-removal faults are detected. The original one-line
circuit now executes but differs from stock ngspice by up to 37.8 mV. With the
separately tested sparse residual optimization, both line originals execute;
neither is qualified as numerically agreeing. VBIC and adder timeouts remain.
No full-corpus gain, global numerical stability, positive-chop or Linux closure
is claimed. Native ltramisc component coverage is 286/664 lines and 75/224 branches;
this does not measure the entire simulator or the MSVC production DLL.
