# 60–90 second demo script

This sequence is a concise feature walkthrough. Keep the browser visible, then
use the CLI at the end to demonstrate that the visualization is backed by a
reusable systems component.

## Before presenting

Build the WebAssembly engine into the Studio's public directory and start Vite
as described in the [README](../README.md#browser-studio). In a second terminal,
build the native CLI. Reset the Studio to **Robotics control stack** and RM.

Every workload shown is synthetic. Say that once near the beginning rather than
allowing the interface to be mistaken for hardware telemetry.

## The walkthrough

**0–10 seconds — frame the decision.**

“DeadlineLab answers a real-time design question: can every sensing, control,
communication, safety, and telemetry job finish before its deadline? This is a
synthetic model, not a hardware measurement.”

Point to the two separate result cards. “The engine keeps analytical proof
separate from what a bounded simulation happened to observe.”

**10–28 seconds — stress the assumption.**

Select `control_loop` and increase its WCET. Point to the proof-headroom boundary
and the first budget where the selected analysis no longer returns
`schedulable`.

“Headroom changes one execution budget while holding the rest of the system
fixed. Losing this proof does not automatically prove a failure, so the UI uses
different language for proof lost, proven unschedulable, and a simulated miss.”

**28–43 seconds — compare policies.**

Open policy comparison and contrast preemptive RM/EDF/FP with FCFS.

“The comparison uses one authoritative C++ engine. FCFS is intentionally a
non-preemptive baseline and has no analytical guarantee in this model.”

**43–58 seconds — inspect the evidence.**

Zoom the execution timeline and select a run slice. Inspect its start, end, and
duration, then select release/deadline or preemption/miss markers for event
detail. Mention that WebAssembly runs in a Worker and returns compact slices so
editing and navigation remain responsive.

**58–70 seconds — show the subtle case.**

Load **90% harmonic**.

“This set exceeds the three-task Liu–Layland sufficient bound of 0.779763, but
exact response-time analysis still proves it schedulable. A sufficient bound is
not a necessary condition.”

**70–82 seconds — prove it is not a JavaScript mock.**

Run the same baseline through the native tool:

```bash
./build/deadlinelab analyze \
  --input examples/robotics_synthetic.csv \
  --policy rm \
  --horizon 200 \
  --report build/robotics-report.json
```

“The CLI and Studio use the same C++20 validation, analysis, simulator, and
schema-v2 report model.”

**82–90 seconds — close with verified evidence.**

“The repository includes a fixed-seed sweep of 3,400 synthetic task sets, 24/24
analytical/simulated response-time agreement cases, sanitizer and Windows CI,
and a priority-inversion trace where inheritance reduces High's modeled
blocking from seven to three units.”

If there is more time, export the JSON report, show the native/WASM version and
scenario hash in diagnostics, then open the raw experiment protocol in
[experiments.md](experiments.md).
