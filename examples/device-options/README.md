# Device options examples

These authored examples verify the physical-option path; they are not new frozen
original corpus successes. `linear-gmin.cir` remains a one-volt divider at its
output even with GMIN=1: device Gmin is not a global node-to-ground shunt.

`vbic-options.cir` and `bsim4-options.cir` require the configured trusted Windows
x64 VBIC/BSIM4 model DLLs and diagnostic roots. Both combine Celsius temperature,
real junction Gmin and an explicit reporting omission. The complete requested OP
maps are compared against stock ngspice. No AC/transient or other model family
is inferred from this DC option coverage.

The bounded option profile admits generated literal TEMP/GMIN values and existing
reporting companions. Unknown physical companions, wider expressions, duplicate
physical declarations and nonroot options refuse atomically. It preserves the
existing direct .temp behavior and intentionally rejects competing declarations
instead of guessing wider ngspice precedence. Other semiconductor families still
need their own junction-Gmin bindings.
