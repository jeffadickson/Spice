# Explicit EXP source convention

Existing `RequestedAnalysis.Prepare` and `TransientSelection.Prepare` calls
retain the ngspice-default waveform convention. A caller can explicitly select
the bounded Xyce 7.10 EXP source law:

```csharp
var policy = new RequestedPreparationOptions(SourceWaveformDialect.Xyce710);
var plan = RequestedAnalysis.Prepare(syntax, policy, backend: "lu");
```

The same policy is accepted by
`TransientSelection.Prepare(syntax, stopS, maxStepS, policy)`. The requested
plan records `SourceWaveformDialect`. File paths, corpus labels, native oracle
options and TIMEINT/OUTPUT cards never select this policy implicitly. Direct
control commands and finite `run` invocations use the same selected source
binding as root transient directives.

Xyce710 currently admits EXP sources only; other transient source forms refuse
explicitly. Omitted TD1 defaults to zero, explicit zero delays are retained,
omitted TAU1/TAU2 default to requested TSTEP, and omitted TD2 defaults to
TD1+TSTEP. Nonpositive time constants refuse in this bounded profile. Existing
ngspice zero substitution remains intact. All resulting runtime waveform
fields are explicit; the client wire contract and runtime source evaluator
are unchanged.

The interpretation is traced to official Xyce Release-7.10.0, peeled commit
`a592a42ae7472151d1c8e3bca0ca62d27476f2f3`,
[`N_DEV_SourceData.C`, lines 548–595](https://github.com/Xyce/Xyce/blob/a592a42ae7472151d1c8e3bca0ca62d27476f2f3/src/DeviceModelPKG/Core/N_DEV_SourceData.C#L548).
No reference implementation code was copied. Actual Xyce execution is
unavailable, so this source-law scope does not establish full Xyce conformance,
ERROPTION controller behavior, identical integration grids or original-deck
agreement. Existing default-ngspice imported-deck evidence keeps that label.

The omitted-time-constant producer chain is also pinned: `TIAParams.C:337`
binds TSTEP to `initialTimeStep`; `StepErrorControl.C:191` stores that as
`startingTimeStep`, separately from the controller's current step;
`SolverState.C:294` copies it to the device source state. Thus this bounded
positive-TSTEP preparation uses the authored TSTEP rather than a bootstrap
integration step. These files share the same official commit above.

`SourceWaveformDialectTests` verifies omitted and explicit fields, atomic
profile refusals, caller propagation and positive-constant randomized cases.
Its paired RC test uses actual accepted endpoints, an independent exponential
RC convolution and measured voltage-source branch current on LU, Faer and
Intel when the trusted provider is available. It does not use the qualification
output observer. Representation-limited physical-audit checks remain explicitly
not checked in the raw responses.
The randomized replay is `981,20261203` (48 cases).

Requirements: `source-waveform-dialect.sdoc`, Draft
`FRONTEND-SOURCE-DIALECT-EXP-001`. Raw local verification is under
`E:/Artifacts/Spice-waveform-dialect-20261202`; run counts, source hashes,
coverage and mutation limits belong to the associated bounded evidence record.
