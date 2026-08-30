# Reproducible experiments

All default experiments use seed `20260811`. The C++ experiment executable owns
task generation, scheduling, and analysis. Python only validates the generated
CSV/JSON files and renders plots with the exactly pinned Python rendering stack.

For a fresh environment, run the complete pipeline with:

```bash
python3 -m pip install -r requirements.txt
./scripts/run_demo.sh
```

`run_demo.sh` checks Python and Matplotlib before configuring the project, then
builds, tests, regenerates all fixed-seed data and figures, and writes a fresh
robotics CLI report. If the plotting dependency is absent or does not match the
pin, it stops with the exact install command.

After the initial build, the `charts` target is the single regeneration command:

```bash
cmake --build build --target charts
```

To change the sample count or seed directly:

```bash
./build/deadlinelab_experiments --output results --sets 200 --seed 20260811
python3 scripts/plot_results.py --input-dir results --output-dir results/figures
```

Python 3.9+ enables the standard-library CLI integration test. The pinned figure
renderer requires Python 3.12+; canonical CI uses Python 3.12.8 and Matplotlib
3.10.5. The native engine does not depend on Python. A renderer failure never
silently passes as a successful evidence regeneration.

`--sets` and `--seed` accept complete unsigned decimal values only (`--sets`
must also be positive), so malformed suffixes, signs, whitespace, and overflow
are rejected instead of being partially parsed.

## 1. Schedulability sweep

For each requested utilization from 0.20 through 1.20, UUniFast creates 200
five-task utilization vectors. A fixed seeded Fisher–Yates permutation chooses
periods from `{100, 125, 160, 200, 250, 320, 400, 500, 625, 800}`. Its bounded
integer mapping is implemented directly rather than delegated to
`std::shuffle`, whose seed-to-permutation mapping may vary between standard
libraries. Execution times are rounded to integer simulator time units. Because
of rounding, the program records mean realized utilization as well as target
utilization.

RM schedulability is decided with fixed-priority response-time analysis after RM
priority assignment. EDF schedulability uses the exact implicit-deadline
utilization test. Thus the comparison is analytical under the model in
[`theory.md`](theory.md), not a claim about a finite simulation horizon or real
hardware. Ratios are plotted at their requested-utilization bins; the CSV also
retains mean realized utilization so quantization remains visible without
misplacing a mixed bin at its mean. The raw result is
`results/schedulability.csv`.

## 2. Predicted versus simulated response time

Six small synchronous implicit-deadline sets use harmonic periods 20, 40, 80,
and 160. RTA predictions are compared with the largest response observed across
two hyperperiods of the integer-time RM simulation. The raw point-by-point data is
`results/response_times.csv`; `response_agreement.txt` records exact matches.

This experiment is intentionally limited to task sets for which the documented
critical-instant assumptions hold. It does not validate RTA for offsets, jitter,
blocking, or arbitrary deadlines.

## 3. Above the Liu–Layland sufficient bound

The harmonic set `(C,T) = (20,50), (25,100), (50,200)` has nominal utilization
0.90. The experiment records the three-task Liu–Layland bound, exact RTA result,
and deadline misses in a 400-unit simulation. The generated files are
`above_liu_layland_bound.csv` and `above_liu_layland_bound_result.csv`.

This demonstrates the intended interpretation: passing the bound guarantees RM
schedulability, while exceeding it says only that the bound cannot decide.

## 4. EDF around capacity

The utilization sweep includes dense points at 0.95, 0.98, 1.00, 1.02, and 1.05.
Under the implicit-deadline model EDF's capacity boundary is 100%. Integer
rounding can put individual realized sets on either side of the boundary near
1.00; the recorded mean and per-set EDF decisions are used, rather than assuming
the requested value was exact.

## 5. Synthetic robotics workload and mutex illustration

The robotics trace contains IMU sampling, a control-loop update, motor
communication, a safety monitor, and telemetry logging. Every execution time in
this example is synthetic and illustrative—not measured from hardware. Its RM
trace and summary drive the Gantt chart.

The mutex experiment runs the same H/M/L release scenario with a normal mutex and
with priority inheritance. `priority_inversion.csv` contains both timelines and
the measured High-task blocking duration for each mode.

The figures redundantly encode identity with text, markers, line styles,
outlines, and hatches. Their dark palette retains graphical contrast on the warm
paper background, while patterns preserve meaning in grayscale.

## Generated artifacts

| File | Meaning |
| --- | --- |
| `results/schedule_trace.csv` | Robotics event trace; releases, dispatches, execution, preemptions, completions, and misses are emitted when applicable |
| `results/summary.json` | Robotics per-task and aggregate metrics |
| `results/schedulability.csv` | RM/EDF schedulable fractions by utilization |
| `results/response_times.csv` | RTA prediction and simulated worst response pairs |
| `results/priority_inversion.csv` | Normal/inheritance H/M/L timelines and blocking |
| `results/figures/robotics_timeline.png` | Figure 1; CPU/task lanes with release, absolute-deadline, and preemption markers |
| `results/figures/schedulability_ratio.png` | Figure 2; schedulable fraction by requested utilization |
| `results/figures/response_time_comparison.png` | Figure 3; analytical/simulated response comparison |
| `results/figures/priority_inversion.png` | Figure 4; normal-mutex/inheritance timelines |

## Limits on interpretation

The generated ratios are deterministic samples from one task-generation model,
not universal probabilities. Tick quantization affects realized utilization.
The simulator omits overhead, cache effects, interrupts, jitter, I/O, and WCET
measurement uncertainty. Results support algorithm study and regression testing;
they are not hardware qualification evidence.
