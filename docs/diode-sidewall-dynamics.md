# Sidewall charge: independent dynamic witnesses

The authored AC and transient examples agree with ngspice on LU and Faer.
They are validation fixtures, not newly repaired original RSpice decks. The
additional-fifty cohort remains four executable originals and zero stock-default
agreements. [Bounded evidence](../evidence/diode-sidewall-dynamics-20261130.json).

The reference adapter now reads a real capacitance scalar in a complex AC RAW
plot. The pinned ngspice47+ batch stream emits this encoding, although its generic
saved-plot writer can pad a real vector with explicit zero quadrature. Voltage,
current and unknown dimensions still need complete complex tuples. Explicit
nonzero imaginary components are retained; nonfinite and malformed fields refuse.
The first failing run and focused red test are preserved, not relabelled passing.
Primary context: https://raw.githubusercontent.com/ngspice/ngspice/master/src/frontend/rawfile.c .
The observed pinned executable output is the actual batch-format evidence.

`examples/diode-sidewall-ac.cir` compares21frequencies. The transient compares
all8019 native positive reporting times, without extrapolation, across every
mapped voltage/current/capacitance. An independent KVL check proves the junction
crosses the authored PHP*FCS=.2V sidewall continuation threshold behind RS=10ohm.
The engine keeps its complete trajectory, including its initial state.

The first authored transient requested time zero. Its voltage/current checks
passed but ngspice exposed Cd=0 at zero before initializing the reported model
capacitance; one capacitance point failed. The final authored fixture explicitly
requests TSTART=1ps. This is a declared witness scope, not a hidden comparison
filter. No original input, existing tolerance or fifty-deck count changes.
Native time-zero capacitance is not qualified by this witness.

Verification:13 targeted passes, including two native-provider tests and256
FsCheck cases at replays3841,2026113003 and7741,2026113003. The first attempted
replay used even gamma2026113002 and aborted the host; its four partial passes do
not establish a successful campaign. Final full managed suite:1318pass/47skip,
with24301/30308lines (80.18%) and7850/11858branches (66.20%). The scalar decoder
scope has seven Stryker kills, no survivors or timeouts;81compile-invalid cases
outside the selected decoder and1043ignored candidates are not kills. The frozen
4411-mutant campaign is unchanged. No Rust model/solver body changed here;
whole-deck Intel/Linux coverage is not added. Internal read-only AI review found
no important defect. StrictDoc requirements remain Draft at their broader scope.

Three-sample child-wall medians after one warmup:

| Authored witness | Ours | ngspice | RSpice core probe |
| --- | ---: | ---: | ---: |
| AC |55.19ms|185.38ms|114.84ms|
| Transient |5005.90ms|282.56ms|1087.82ms|

Ours is a **debug native build**, consumes prepared JSON and serializes full
results. ngspice includes parsing/RAW; the cached RSpice probe includes parsing
and its debug core, reports21AC/8020transient points, and omits waveform
serialization. RSpice's complete values are not independently compared here.
These are observed unequal-scope timings, not an optimized release ranking or a
general speed advantage. The transient result merits later optimized profiling.
The timing manifest now retains absolute tool paths alongside hashes so another
engineer can locate the pinned cache without a broad artifact search.

Reproduce with the existing `SPICE_CORPUS_ENGINE`, `SPICE_CORPUS_NGSPICE` and
`SPICE_REQUESTED_ARTIFACTS` prerequisites, then filter the frontend test project
on `MixedScalarRawTests|SidewallDynamicNativeTests`. Use the existing pinned ANTLR
jar and supported E: artifacts/grammar/results options as recorded in raw logs.
Raw artifacts: E:/Artifacts/Spice-sidewall-dynamics-20261130T120852Z .
