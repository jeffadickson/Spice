# Live schematic scope · ARCH-SCHEM-004

Open the RC low-pass template. Live Run and the waveform Live button share
one active schematic session. Stop ends it. Starting again uses initial
conditions, just like the BDF2 transient preset. The scope uses the recommended
step, which can differ from the batch output interval. The RF deck RLC Demo
is a separate illustrative stream.

The browser displays elapsed simulation time and accepted sample count.
It keeps 240 points, suppresses unrelated static measurements and discards
a pending result after an edit or stop. Each fetch has a 15 s timeout.
Transport failure can leave server cleanup unconfirmed. Node tests use
a simulated transport. They do not prove server-side cancellation.

LiveSession computes the linear capacitor BDF2 current before rotating
the accepted histories. With successive voltage slopes s and p over
intervals h and k, current is C times (s + h/(h+k) times (s − p)).
Backward Euler uses the last interval. Trapezoidal ledger readings remain
interval averages. This does not change BSIM charge equations.

## Windows x64 verification · 2026-12-13

* From v2, run `node --test tests/live-scope.test.cjs` (Node 24.20.0).
  Five tests passed including 256 seeded batches (1213), malformed input,
  disposal, edit and button dispatch. Three targeted source mutations
  (accept duplicate timestamps, retain 241 samples, publish stale steps)
  were detected by the controller tests. No general mutation campaign.
  Raw V8 ranges for the extracted controller hit 92 of 93 nonblank,
  noncomment line starts and 47 of 55 ranges. This is a line proxy.
  No JS branch percentage, managed or repository-wide coverage.
* MSVC Release, `cmake --build <build> --parallel 3`, then
  `ctest --test-dir <build> -j 3 --output-on-failure` passed 19/19.
  Both new checks failed before the native fix. After 25 µs to 12 µs
  switching, the old capacitor and resistor values differed by 24.82 µA.
  They now agree within 1 pA. Two 0.25 ps requests advance by 0.5 ps.
  Clang 23.1.6 with profile instrumentation on live_session.cpp, linked
  to the live test object and MSVC libraries, passed the same live suite.
  LLVM coverage was 496/849 lines and 230/542 branches for that file.
* .NET 11.0.101 Debug with --no-restore and --artifacts-path on E:.
  In the browser on port 5180 the 5 V, 1 kΩ, 1 µF RC showed equal
  current magnitudes on V1, R1 and C1 at 600 µs (2.745 mA) and 1.4 ms
  (1.233 mA, output 3.767 V). Stopped from the plot at 112 samples.
  This checks a finite example. The browser display is rounded.
* Raw evidence is under Spice-gates-1797101399296/scope-dec13 on E:.
  SHA256 of spice_capi.dll is F676EC1C17024FB9A3C9E6A0CD0FA07F3187B69872B06BEBE28C6CB27AE87672.
  SHA256 of spice-app.dll is 7834981E5C29B3C52D2528FD868922D2A495324CC3FB9FFA3D605F658DD90F42.
