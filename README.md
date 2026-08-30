# DeadlineLab Studio

**Prove the schedule. Stress the assumptions. See the miss.**

DeadlineLab is an interactive real-time scheduling workbench backed by a C++20
analysis engine. It separates an analytical guarantee from evidence observed in
a bounded simulation, then makes both inspectable through a native CLI and a
React/TypeScript browser interface compiled against the same engine with
WebAssembly.

The default case study models a small robotics control stack: IMU sampling,
control, motor communication, safety monitoring, and telemetry. Its timing data
is deliberately synthetic. DeadlineLab demonstrates engineering methods; it
does not claim hardware validation or safety certification.

![RM execution timeline for the synthetic robotics workload, with patterned task lanes and release, deadline, and preemption markers](results/figures/robotics_timeline.png)

## What makes it more than a scheduler animation

- **Proof and observation stay distinct.** RM/FP response-time analysis and the
  EDF utilization test can establish an unbounded result under documented
  assumptions. Simulation can expose a concrete miss, but a miss-free finite
  horizon is never mislabeled as proof.
- **One authoritative engine.** Native CLI and browser runs share C++ task
  validation, policy semantics, analysis, simulation, and headroom search; the
  frontend does not reimplement the scheduler.
- **Stress testing has mathematical meaning.** WCET proof headroom raises one
  task budget at a time and finds the last integer budget for which the complete
  task set remains proven. “Proof lost” is kept separate from “failure proven.”
- **Traces are explorable.** Compact execution slices make long runs practical
  in a Web Worker, while full compatibility traces retain release, start,
  execute, preemption, completion, and deadline-miss events for native analysis.
- **Evidence is reproducible.** Checked-in CSV/JSON artifacts come from a
  fixed-seed C++ experiment runner; Python is used only to render accessible,
  grayscale-readable figures.

## Architecture

```mermaid
flowchart LR
    UI[React + TypeScript Studio] --> Client[Latest-only typed client]
    Client --> Worker[Module Web Worker]
    Worker --> Bridge[Emscripten adapter]
    CLI[Native CLI] --> Core
    Bridge --> Core[C++20 core]
    Core --> Analysis[RM / EDF / FP analysis]
    Core --> Simulation[Event-boundary simulation]
    Core --> Report[Versioned evidence DTOs]
    Simulation --> Timeline[Compact slices + metrics]
```

The browser has no backend, account, database, or duplicated scheduling model.
Work is isolated in a Worker so a simulation cannot block editing and timeline
interaction. Native and WebAssembly parity is checked on the guided scenarios.
The verified release payload—HTML, CSS, application/worker JavaScript, and the
engine—is approximately 213 KiB gzip, well below the 1.5 MiB project budget.

## Run it locally

### Native engine and CLI

Requirements: CMake 3.20+ and a C++20 compiler. The optional checked-in CMake
presets require CMake 3.23+.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure

./build/deadlinelab analyze \
  --input examples/robotics_synthetic.csv \
  --policy rm \
  --horizon 200 \
  --report build/robotics-report.json
```

The project also installs the CLI, public headers, static library, and CMake
package metadata, and can create a local archive without publishing a release:

```bash
cmake --install build --prefix build/stage
cpack --config build/CPackConfig.cmake -G TGZ
```

### Browser Studio

Requirements: Node.js 22.22.0+, npm, and Emscripten SDK 5.0.1 activated in the
current shell.

```bash
emcmake cmake -S . -B build-wasm \
  -DCMAKE_BUILD_TYPE=Release \
  -DDEADLINELAB_BUILD_WASM=ON \
  -DDEADLINELAB_BUILD_NATIVE_TOOLS=OFF \
  -DDEADLINELAB_WASM_OUTPUT_DIR="$PWD/web/public/wasm"
cmake --build build-wasm --target deadlinelab_wasm -j2

cd web
npm ci
npm run dev
```

Open `http://127.0.0.1:5173`. Production output uses the future GitHub Pages
base `/deadline-lab/`; no deployment or visibility change is performed by the
local build.

### Reproduce all native evidence

The complete demo builds, tests, regenerates all fixed-seed data, renders four
figures with the pinned Python stack, and emits a fresh CLI report:

Figure reproduction requires Python 3.12+; canonical CI uses Python 3.12.8.

```bash
python3 -m pip install -r requirements.txt
./scripts/run_demo.sh
```

If the renderer is missing or has the wrong version, the script stops before
the build with the exact installation command instead of silently omitting
charts.

## A 60-second walkthrough

1. Load **Robotics control stack** and inspect the separate proof and bounded
   simulation summaries.
2. Increase the `control_loop` WCET. The headroom marker shows the final budget
   still covered by the selected analytical proof.
3. Compare RM, EDF, FP, and the deliberately non-preemptive FCFS baseline.
   A proof loss and an observed deadline miss remain visibly different states.
4. Open the execution timeline. Inspect slice start/end/duration and select
   release, deadline, preemption, completion, or miss markers for event detail.
5. Load **90% harmonic**: it exceeds the simple RM utilization bound yet exact
   response-time analysis still proves it schedulable.
6. Export the versioned JSON report or spreadsheet-safe trace, then run the same
   scenario through the native CLI.

The longer presentation script is in [docs/demo-script.md](docs/demo-script.md).

## Verified results

Every value below is generated from checked-in synthetic inputs. They are
algorithm and regression evidence—not measurements from a physical processor.

| Experiment | Reproduced result | What it demonstrates |
| --- | --- | --- |
| Robotics RM trace, horizon 200 | 44 releases/completions, 0 misses, 34% observed utilization | Deterministic event and metric generation |
| Fixed-seed UUniFast sweep | 3,400 five-task sets across 17 utilization bins | Repeatable analytical comparison |
| Target utilization 0.90 | RM proves 144/200; EDF proves 200/200 | Policy capacity differs under the model |
| Harmonic set at utilization 0.90 | Above the 3-task RM bound 0.779763; RTA proves schedulable; 0 misses over 400 units | A sufficient bound is not necessary |
| Robotics `control_loop` proof headroom | Whole set remains proven through `C=15`; at `C=16`, RM is inconclusive while EDF is proven unschedulable | Proof loss and proof of failure are different claims |
| Six synchronous harmonic sets | Analytical and maximum simulated RM response agree for 24/24 tasks | Cross-check between independent result paths |
| Priority-inversion illustration | High-priority blocking falls from 7 to 3 units with inheritance | Why resource protocol matters |

Raw evidence lives in [results/](results/); generation, quantization, and
interpretation are documented in
[docs/experiments.md](docs/experiments.md).

![RM and EDF schedulable fractions versus requested utilization](results/figures/schedulability_ratio.png)

![Analytical versus maximum simulated RM response time for 24 synthetic tasks](results/figures/response_time_comparison.png)

![Normal mutex and priority-inheritance traces, showing high-priority blocking reduced from seven to three time units](results/figures/priority_inversion.png)

## Task input and policies

CLI task sets use five required columns plus an optional `priority` column. Time
is an integer simulation unit. Names must be unique valid UTF-8; `C`, `T`, and
`D` must be positive; and `offset` must be non-negative.

```csv
name,C,T,D,offset,priority
IMU_sampling,1,10,10,0,2
control_loop,2,20,20,0,3
motor_communication,2,25,25,0,4
safety_monitor,1,50,50,0,1
telemetry_logging,4,100,100,7,5
```

| Policy | Dispatch rule | Available proof |
| --- | --- | --- |
| Rate Monotonic (`rm`) | Preemptive; shortest period first, deterministic name tie-break | Liu–Layland sufficient bound and fixed-priority RTA |
| Earliest Deadline First (`edf`) | Preemptive; earliest absolute deadline first | Exact utilization test for implicit deadlines |
| Fixed Priority (`fp`) | Preemptive; lowest numeric input priority first | Fixed-priority RTA for constrained deadlines |
| First Come First Served (`fcfs`) | Non-preemptive release/name/job order | Not applicable; simulation baseline only |

RM derives its own order and EDF/FCFS ignore supplied priorities. FP requires a
distinct priority for every task. The exact assumptions, recurrence, guard
bands, overflow handling, and critical-instant interpretation are in
[docs/theory.md](docs/theory.md).

## CLI

Analysis without a bounded run:

```bash
./build/deadlinelab analyze \
  --input examples/robotics_synthetic.csv \
  --policy rm \
  --report analysis.json
```

Analysis plus simulation and a full event trace:

```bash
./build/deadlinelab analyze \
  --input examples/robotics_synthetic.csv \
  --policy rm \
  --horizon 200 \
  --trace schedule-trace.csv \
  --report analysis.json
```

```text
deadlinelab analyze --input TASKS.csv --policy rm|edf|fp|fcfs
                    [--horizon T] [--trace PATH] [--raw-trace]
                    [--report PATH] [--include-absolute-paths]
```

Without `--horizon`, the command performs analysis only. With a horizon but no
trace path, it uses a metrics-oriented run. Requested artifacts are written
before semantic status is returned, and conflicting input/output paths are
rejected before any output is touched.

`--include-absolute-paths` is valid only with `--report` and is intended for
local debugging. `deadlinelab --help` shows both command forms, while
`deadlinelab --version` prints the engine version.

| Exit | Meaning |
| ---: | --- |
| `0` | Analysis proves schedulable and any requested simulation has no miss |
| `1` | Analysis proves unschedulable or simulation records a miss |
| `2` | Usage, validation, serialization, or runtime failure |
| `3` | Analysis is inconclusive or not applicable, with no observed miss |

The original no-subcommand simulation form remains available for compatibility:

```bash
./build/deadlinelab \
  --input examples/robotics_synthetic.csv \
  --policy rm \
  --horizon 200 \
  --trace schedule-trace.csv \
  --summary summary.json
```

A simulated miss returns `1` in either form. Completion exactly at a deadline is
on time; an unfinished job whose deadline reaches the horizon is a miss.

## Reports, traces, and proof headroom

Schema-v2 reports retain exact task input and priority provenance, engine/build
identity, analytical assumptions and outcomes, utilization tests, per-task RTA,
WCET proof headroom, bounded simulation metrics, compact run slices, backlog,
and termination state. Local absolute paths are redacted by default.

The field guide and v1→v2 consumer notes are in
[docs/report-schema.md](docs/report-schema.md).

The camelCase v1 messages between the Worker and React client are an internal UI
protocol, not a second report schema. Studio downloads the canonical `reportJson`
serialized by the C++ engine.

Trace/report writes use sibling temporary files and atomic replacement, so a
failed serialization does not destroy a prior artifact. JSON numbers use a
locale-independent representation. Spreadsheet-safe CSV neutralizes
formula-leading task names; raw machine-oriented output must be requested
explicitly.

Proof headroom is policy-specific. For each task, DeadlineLab raises that task's
integer WCET while every other input remains fixed, then reports the last budget
for which the entire set is still analytically `schedulable` and the first
budget where it is not. An `unschedulable` boundary is a proof of failure;
`inconclusive` means only that the available proof was lost. FCFS and unsupported
models return `not applicable`.

## Reproducible experiments and figures

The C++ experiment executable owns task generation, scheduling, and feasibility
logic. `scripts/plot_results.py` only validates generated CSV/JSON and renders
the four figures. The verified Python rendering stack is exactly pinned in
`requirements.txt`; colors, hatches, outlines, markers, and line styles provide
redundant encoding for color-vision and grayscale use.

```bash
./build/deadlinelab_experiments \
  --output results \
  --sets 200 \
  --seed 20260811
python3 scripts/plot_results.py \
  --input-dir results \
  --output-dir results/figures
```

The fixed-seed sweep uses UUniFast and a directly implemented Fisher–Yates
mapping so a library-specific `std::shuffle` does not alter seed-to-permutation
behavior. Full protocol and artifact inventory:
[docs/experiments.md](docs/experiments.md).

## Model boundaries

DeadlineLab models independent periodic tasks on one processor with integer,
known WCETs and deterministic ties. Its preemptive policies dispatch only at
integer boundaries. The analytical models assume the conditions stated beside
each test; the simulator does not add cache cost, interrupt latency, release
jitter, scheduler overhead, suspension, or I/O. Late jobs remain queued and may
overlap a later release of the same task.

The priority-inversion experiment is a focused H/M/L mutex illustration, not a
general lock model. DeadlineLab is not an RTOS, hardware timing analyzer,
multicore scheduler, mixed-criticality solver, or certification tool. A future
hardware/RTOS trace importer should be based on genuine captured measurements,
not synthetic telemetry dressed as measured data.

## Development and verification

Tests cover the native engine, CLI, experiments, and browser behavior. CI covers
release builds, Clang sanitizers, Windows/MSVC, deterministic artifact drift,
WebAssembly/native
parity, TypeScript, browser flows, accessibility, and install/archive smoke
checks.

```bash
# Native
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure

# Web
cd web
npm ci
npm run typecheck
npm run build
npm run test:e2e
```

## Repository map

```text
include/deadlinelab/   Public C++ simulator and analysis interfaces
src/                   Engine, CLI, reporting, experiments, and WASM adapter
web/                   React/TypeScript Studio
examples/              Synthetic task-set CSV inputs
results/               Reproducible raw outputs and generated figures
scripts/               Figure renderer and one-command demo
docs/                  Theory, experiment protocol, and presentation script
tests/                  Focused native and CLI regression coverage
.github/workflows/     Native, WebAssembly, browser, package, and gated Pages CI
```

Licensed under the [MIT License](LICENSE).
