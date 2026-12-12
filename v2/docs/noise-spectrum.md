# Small-signal noise export (ARCH-QUAL-013)

Run `spice_v2_cli run rc.cir --csv rc.csv --json rc.json` with one analysis.

```spice
RC thermal noise
V1 in 0 dc 0 ac 1
R1 in out 1k
C1 out 0 1n
.noise v(out) V1 dec 20 100 100meg
.end
```

CSV gives frequency in Hz, output and input amplitude densities, and
absolute gain. JSON also preserves device identities, mechanisms, output
power densities in V²/Hz and integrated RMS values. Output is always in
volts. The input unit is V for voltage sources and A for current sources.
The C ABI keeps the same column order. Current-driven clients should look
up `inoise_a_per_sqrt_hz` in place of the previous incorrect voltage label.
The native solver rejects gain magnitude ≤ 1e−30 or nonfinite gain since
input referral would be unreliable. It integrates power by trapezoids on
the supplied grid. A single point has zero integration bandwidth.

## Reproduction and limits

From v2, supply absolute paths to the executables and an existing artifact
directory. Run `./scripts/Measure-Noise.ps1 -Engine $exe -Ngspice $ng -Output $z`.
The script saves hashes, decks, ASCII raw plots, CSV, JSON and results.
The two fixtures use a 1 kΩ resistor at 300.15 K and a shunt 1 nF capacitor.
For current drive inject into the parallel RC. Output density is
sqrt(4 k T R) / sqrt(1 + (2 π f R C)²). Input density is flat at sqrt(4 k T R)
for voltage drive or sqrt(4 k T / R) for current drive.

Windows Release after 4cada47, CLI SHA-256
A5ECC0578A7F3271D4261B899E976C7FDF492FA067A5794159FF1DCD627E3384,
ngspice-47+ SHA-256
12BC57018AA5142D28065704D09BC6B06DA2A3886F7864CA042ED4824CCF910F.
All 5,288 density comparisons across four sweeps passed at relative 1e−5
(maximum 1.739e−7 rounded up), with frequency relative tolerance 1e−10.

| Points/decade | Output µV V2 / ngspice | Input µV V2 / ngspice for V1 |
|---|---|---|
| 20 | 2.036491 / 2.033685 | 40.713702 / 43.120044 |
| 200 | 2.034270 / 2.034241 | 40.713702 / 40.948150 |

For I1 the same input numbers apply in nA. V2 matches the flat-density
integral over 100 Hz to 100 MHz. The ngspice integrated input differs
by 5.91% and 0.58% relative to that value. Totals are diagnostics.
These tests qualify resistor thermal spectra only. They establish no
semiconductor noise accuracy or correlated-source support.

MSVC Release CTest 19/19, including 1,029 CLI assertions. Multiplying by
gain instead of dividing failed V1 bin 0 in the isolated mutation build.
LLVM CLI qualification coverage for m2c_analyses.cpp and main.cpp combined
was 572/3,058 lines and 290/1,668 branches. C ABI coverage was unmeasured.
.NET 11 regression 142/142, Coverlet 17,614/19,993 lines and 5,866/8,582
branches across the collected managed assemblies. No new randomized
noise campaign was run.
