# LTRA causal profiling result

One unchanged `ltra1_1_line.cir` request was run, using the private release producer and profiled model-only DLL. The30second process deadline was retained: stop observed30.0143s, owned-tree cleanup and collection completed30.0841s, CPU29.4844s. It timed out without a complete response. This is diagnostic evidence and earns zero original agreements.

Original SHA:ca230cce539d63fdcf9fb7019c533d9e0ea4797d5478acf6d7f44c09e90bd61e. Request SHA:b3ca7d8f21afd3ff9df5987a38f23db042b689d0b7c4ca388ba7f7d3fd0a7409. Baseline61041ce;13private instrumentation files rehashed unchanged after execution. No production source was edited.

The29complete aggregate rows cover29.5967s and reach18.253983054ns of47ns:7332accepted steps,4643rejected attempts,14665accepted records. There are47904native evaluations,11976each for event/coarse/half/fine; the last attempt is in flight relative to the progress row. Audit native evaluations are zero because integration did not complete. All observed native clock-error counters are zero; QPC frequency10MHz.

Measured native time is21.425s: candidate LTRAload9.404s, prefix-replay LTRAload3.754s, cloning4.231s, Cvalidation1.802s, exact-prefix matching1.800s, destruction0.393s; acceptance/event scanning/other account for the remainder. These native components are INSIDE the Rust FFI total and must not be added to it again.

Rust prefix marshalling is3.686s, owner validation1.344s, Newton linear calls0.836s and other Newton work0.530s. Plan clone0.161s, CSC build0.107s, dense conversion0.011s and Schur/base preparation0.080s are small measured contributors. Snapshot-open outer scopes and unpartitioned controller/profiling work prevent a complete exclusive wall-time proof. Cumulative copied native clone bytes are60.848GB; this is traffic, not retained memory/RSS.

11970event/coarse pairs are exactly eligible for native-stamp reuse under the immutable-prefix key. Their measured model plus marshalling cost is5.127s,17.32% of the available instrumented elapsed time. Eliminating all of that cost with zero new overhead gives an optimistic INSTRUMENTED bound of1.210x. It is not a25%time saving, an uninstrumented speed measurement, or evidence that the47ns original would finish within30seconds. No cache was implemented or tested.

Recommendation: do not optimize Newton or plan cloning on the basis of guesses. Native loading/convolution and history copying/scanning dominate this sample. A later exact event/coarse handoff has a bounded constant-factor opportunity, but cannot justify a large completion claim. Any larger history/ownership redesign requires separate review and unchanged numerical/rollback/resource qualification. Do not weaken LTE, prune records or change quadrature to improve this timing.

Validation before this run:17408same-DLL bitwise cache/reference comparisons,17408allocation checks,2657native lifecycle assertions, and one owner profiling ABI/counter/invalid-history probe passed. Original numerical ABI3 and120byte logical Context accounting were retained;176bytes per native context of profiling bookkeeping are disclosed separately. Rust observer allocations are bounded but dynamic heap/RSS was not measured.

Artifacts: experiment-evidence.json and profile-analysis.json contain units, commands, hashes and limits; original-profile contains launch/exit/lease records, stdout/stderr and profile.ndjson. The canonical endurance lease was independently probed free after cleanup; the owned process was gone. No additional run, optimization, production commit or gain is claimed.
