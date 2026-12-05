# Bounded VBIC transient checkpoint — 2026-12-05

The runtime integrates complete native F/Q/G/C at electrical and normalized
excess-phase coordinates. BE uses endpoint conduction; TR uses averaged endpoint
conduction and the complete charge difference. Independent model-law audits
check electrical KCL and auxiliary equations without reading the assembled MNA.
They reuse the same model physics and do not establish an independent model law.
Nonlinear stored energy stays NotChecked. Explicit-state/UIC remains refused.

The requested-deck adapter now recognizes VBIC storage and preserves explicit
method choices, selecting adaptive TR by default. It retains full-source bias:
forcing source continuation failed the original amplifier near source scale
0.000366 even though the full-source OP converges directly.

Verification and exact hashes: `evidence/vbic-transient-runtime-20261205.json`.
Eleven qualified native tests, 27 shared audit regressions (one separate native
case ignored), 80 affected frontend cases, 18/18 targeted cargo-mutants caught,
and the Intel routine/FP64 gates were executed. Scoped Rust library coverage is
30.46%; stable Rust branch coverage is unavailable. .NET line/branch counts are
retained separately, with their different assembly scope. The mutation transport
argument failures remain in the raw run; neither tested any mutants.

This adds a real bounded API capability, not an agreeing original deck. The first
fixed-BE original replay executed all three amplifier analyses but retained 477
transient and 388 AC mapped differences. The corrected default-TR profile reaches
its direct bias but still exceeds the established 30-second operation deadline.
The other three original execution failures and shared performance costs remain
active work. No bounds were weakened, original analyses omitted or unavailable
coverage called passing. General terminal-current publication, full evaluation
work counters, broader initialization, Linux and GPU model execution remain open.