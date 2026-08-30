# Analysis report schema v2

`deadlinelab analyze --report PATH` writes a self-contained JSON document with
integer `schema_version: 2`. The report is intended for durable artifacts and
native/WebAssembly parity checks; consumers should branch on `schema_version`
before reading version-specific fields.

The WebAssembly bridge returns the same serialized document as `reportJson` for
Studio downloads. Its camelCase Worker DTO is an internal presentation protocol
and is not part of this report contract.

This is the analysis-report format. The compatibility command's `--summary`
output remains the smaller historical simulation summary.

## Top-level shape

| Field | Meaning |
| --- | --- |
| `schema_version` | Report contract version; currently `2` |
| `tool_version`, `engine_version` | DeadlineLab semantic version |
| `build_commit` | Build-time commit when supplied, otherwise `null` |
| `policy` | `RM`, `EDF`, `FP`, or `FCFS` |
| `input` | Portable provenance, priority interpretation, utilization, and exact task input |
| `analysis` | Outcome, assumptions, applicable utilization/RTA details, and WCET proof headroom |
| `simulation` | Bounded-run evidence, or `null` when no horizon was requested |
| `artifacts` | Portable report/trace labels |

`analysis.outcome` and `analysis.wcet_headroom.tasks[].first_unproven_outcome`
use `schedulable`, `unschedulable`, `inconclusive`, or `not_applicable`.

## Portable provenance

By default, `input.path` and `artifacts.*` contain only portable labels rather
than absolute workstation paths. `input.source_label` names the logical source,
`input.provenance.kind` distinguishes `file` from `in_memory` input, and
`input.absolute_paths_included` records whether path disclosure was explicitly
enabled with `--include-absolute-paths`.

Reports also retain whether the CSV contained a priority column and how the
selected policy interpreted it. This matters because RM derives priorities,
EDF/FCFS ignore them, and FP consumes them.

## WCET headroom

`analysis.wcet_headroom` is `null` if headroom was not requested or unavailable
to the report producer. Otherwise it records baseline applicability/outcome and
one object per task:

- baseline execution time, maximum proven execution time, and their difference;
- whether the next representable proof boundary was found;
- the first unproven execution time and outcome, or `null` when no boundary was
  representable;
- the limiting task and response-time detail when the selected analysis supplies
  one; and
- a human-readable explanation that preserves the difference between
  `inconclusive` and `unschedulable`.

Headroom is analytical proof margin, not measured processor margin.

## Simulation evidence

When present, `simulation` identifies the requested horizon, actual
`simulated_until` boundary, trace level, termination reason, and whether the run
was truncated. It includes aggregate and per-task metrics plus compact
`run_slices` with half-open `[start, end)` intervals.

Pending-job fields make horizon backlog explicit:

- `pending_jobs` is the unfinished count;
- `oldest_pending_age` is `null` when no job is pending; and
- `maximum_pending_tardiness` is likewise `null` when no job is pending.

Completion-derived response/lateness fields are `null` when there are no
completed jobs. JSON never uses `NaN` or infinity.

## Migrating a v1 consumer

Schema v2 retains the recognizable v1 input, analysis, simulation, and artifact
information while adding the fields below.

Specifically, it retains the v1 top-level keys and adds `engine_version` and
`build_commit`; adds portable provenance inside `input`; adds
`analysis.wcet_headroom`; and extends `simulation` with trace/termination,
compact-slice, and pending-job fields.

| v1 assumption | v2 behavior |
| --- | --- |
| `tool_version` alone identifies the implementation | Read `engine_version` too; `build_commit` may be `null` |
| Paths may reproduce the producer's local absolute paths | Paths are portable labels by default; inspect `absolute_paths_included` |
| No analytical stress margin | Read `analysis.wcet_headroom`, allowing `null` and non-applicable outcomes |
| Simulation always describes the complete requested horizon | Check `simulated_until`, `termination_reason`, and `truncated` |
| Only completed-job metrics are available | Read pending/backlog metrics when needed |
| Timeline consumers reconstruct spans from per-tick events | Prefer `simulation.run_slices` |

Recommended migration:

1. Accept both integer versions `1` and `2`; reject unknown versions clearly.
2. Keep existing v1 field parsing as a fallback.
3. For v2, treat newly optional data as nullable rather than inventing zeros.
4. Never infer proof from a miss-free `simulation`; use `analysis.outcome`.
5. Preserve unknown object members so additive v2 metadata does not break the
   consumer.
