# MOS1 process defaults implementation

Use existing generated assignments and the existing Rust MOS1 channel/storage
kernel; only the C# preparation adapter changes. Outcome: accept original LEVEL1
cards requiring process-derived electrical values, retaining all oracle inputs.
No new package, parser or device-kernel dependency. ngspice MOS1temp.c is the
primary process-precedence/unit reference; pinned RSpice classic/frontend
preprocessing is a guide. Full GP BJT remains separate, not silently reduced.

1. Observe failing positive/negative/precedence/geometry tests before implementation.
2. Add bounded UO, NSUB, NSS, TPG, LD preparation and explicitly inactive LEVEL1
   fields; preserve stricter unsupported-level and RSH policy.
3. Execute original BUG440 and other affected cohort inputs against ngspice and
   RSpice. Count every requested analysis and mapped signal, unchanged controls.
4. Run managed tests, Stryker, scoped coverage, StrictDoc, Intel circuit/FP64
   gates and full corpus. Keep raw/scratch E:, source/runtime/mutation separate.
5. Review actual outcomes, update requirements/evidence/burndown/issues, push a
   coherent verified dev checkpoint. No claimed gain from syntax-only work.

Dafny is not selected here: IEEE transcendental/default-model semantics are
better challenged by independent ngspice numerical checks than a real-arithmetic
proof that omits floating-point behavior.
