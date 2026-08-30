# Scheduling theory and model assumptions

DeadlineLab uses integer time units and a deterministic event order. At each
relevant boundary it records completions, detects deadlines reached by unfinished
jobs, releases new jobs, and dispatches the selected ready job. It then advances
directly to the next release, completion, deadline, or horizon boundary. A
completion exactly at its absolute deadline is on time. The CLI reports analysis
separately from optional simulation so the logical strength of each result
remains explicit.

## Simulator model

The main simulator assumes:

- one processor and one executing job at a time;
- independent periodic tasks with known worst-case execution times;
- fully preemptive RM, EDF, and fixed-priority (FP) dispatching at integer
  boundaries;
- a deliberately non-preemptive FCFS baseline;
- no release jitter, suspension, I/O, locks, cache cost, or scheduler overhead;
- an unbounded ready queue, so a late job may overlap its task's next job; and
- deterministic ties resolved by stable task/job keys.

The CLI CSV has five required columns, `name,C,T,D,offset`, plus an optional
`priority` column. `C`, `T`, and `D` must be positive integer time units,
`offset` must be non-negative, names must be unique, and the complete file must
be valid UTF-8. A CLI file must either
supply `priority` for every task or omit the column entirely. Lower numeric
values mean higher fixed priority. This optionality is a CLI feature; the public
`read_task_csv` library function retains its six-column contract for source
compatibility.

Policy selection determines how priorities are interpreted:

- RM ignores input priorities and derives a unique order from `(period, name)`;
- EDF ignores input priorities and dispatches by absolute deadline;
- FP requires distinct input priorities and dispatches the ready job with the
  lowest numeric value; and
- FCFS ignores priorities and retains the first dispatched job until completion.

RM response-time analysis uses its derived priority order; FP response-time
analysis uses the distinct numeric priorities supplied in the input. This is
intentional: a priority column supplied
for an RM, EDF, or FCFS run is retained in a report as input data, but does not
change either dispatch or the applicable analysis.

The simulator reports utilization as busy processor time divided by the requested
horizon. This observed value is distinct from the workload's nominal utilization
`sum(C/T)`. Response time is completion minus release. Lateness is completion
minus absolute deadline; negative values therefore indicate early completion.
Jobs unfinished at the horizon have no completion response time or lateness, but
any deadline reached by the horizon is still reported as a miss.
The JSON writer represents these undefined completion-derived metrics as `null`
when a task has no completed jobs (and aggregate maximum lateness as `null` when
the run has none).

The public simulator supports three trace levels without changing scheduling
semantics:

- `MetricsOnly` retains aggregate/per-task results but no event history or run
  slices;
- `Compact` retains merged execution slices and boundary events suitable for a
  timeline; and
- `Full` retains the historical per-unit `Execute` trace for compatibility and
  detailed offline inspection.

All three modes report the same release, completion, miss, utilization,
preemption, context-switch, response, lateness, and pending-job statistics for a
complete run. `maximum_trace_events` and `stop_on_first_miss` provide explicit
resource bounds; `termination_reason`, `simulated_until`, and `truncated` prevent
an early stop from being mistaken for a complete horizon. Pending-job count,
oldest pending age, and maximum pending tardiness describe backlog remaining at
termination.

A finite simulation is not, in general, a schedulability proof. Observing a miss
is a counterexample; observing no miss means only that the selected interval was
miss-free. An applicable analytical test under the assumptions below is needed
to establish the corresponding unbounded periodic result.

## Analysis outcomes

Task-set analysis has four top-level outcomes:

- **Schedulable:** an applicable test proves every task meets its deadline under
  the stated model.
- **Unschedulable:** an applicable test proves a deadline failure.
- **Inconclusive:** an applicable sufficient test cannot decide, or checked
  numerical evaluation cannot safely finish.
- **Not applicable:** the selected policy or task model is outside the available
  analytical tests.

RM reports the Liu–Layland result and fixed-priority response-time analysis (RTA)
using derived RM priorities. EDF reports its implicit-deadline utilization test.
FP reports RTA using the supplied priorities. FCFS has no schedulability test in
DeadlineLab and therefore reports `not applicable`. A requested simulation is
additional evidence: a miss makes the overall command fail, but a miss-free run
does not upgrade `inconclusive` or `not applicable` to `schedulable`.

## Rate Monotonic and the Liu–Layland bound

For `n` independent periodic tasks scheduled preemptively on one processor by RM,
with relative deadlines equal to periods, the classic sufficient bound is

```text
U = sum(C_i / T_i) <= n * (2^(1/n) - 1).
```

The bound tends to `ln(2)` as `n` grows. Passing the test guarantees
schedulability under those assumptions. Failing it is **inconclusive**: the test
is sufficient, not necessary. Harmonic period sets can be schedulable at
utilizations above the bound, including close to 100%. DeadlineLab also treats a
comparison inside its conservative floating-point guard band as inconclusive
rather than turning rounding noise into a proof.

DeadlineLab marks this test inapplicable when the task set is empty or any task
has `D != T`. Offsets are not used by the bound.

## Fixed-priority response-time analysis

For task `i`, DeadlineLab starts with `R_i^(0) = C_i` and iterates

```text
R_i^(k+1) = C_i + sum over higher-priority h of ceil(R_i^(k) / T_h) * C_h.
```

Iteration stops at a fixed point (the predicted worst-case response) or once the
value exceeds `D_i`. The implementation uses checked integer arithmetic and a
finite iteration limit. Each per-task result records one of these terminal
conditions:

- fixed point at or below the deadline: schedulable;
- response above the deadline: deadline failure;
- arithmetic overflow while forming the next response: inconclusive; or
- iteration limit reached without either result: inconclusive.

Overflow and the iteration limit are not deadline failures: in both cases the
calculation did not establish an answer, so the task-set outcome must not claim
one. In the public API these terminal states are represented by
`ResponseTimeStatus::Schedulable`, `DeadlineExceeded`, `ArithmeticOverflow`, and
`IterationLimit` respectively.

This recurrence applies to independent, preemptive, fixed-priority tasks on one
processor with known execution times, zero release jitter, no blocking or
suspension, no overhead, and constrained deadlines (`D <= T`). It is the
critical-instant analysis: release offsets are intentionally ignored, so a
favorable asynchronous phasing is not used to claim a smaller bound. A passing
result is therefore a schedulability guarantee for every phasing. A failure
proves the supplied periodic instance unschedulable when all input offsets are
equal; when fixed offsets differ, it proves only that the broader worst-case
phasing can fail, so `analyze_task_set` reports the supplied instance as
inconclusive. Each task must have a distinct fixed priority. Resource blocking
would require an added blocking term and is outside this analysis.

When RM priorities are desired, use the RM assignment before calling the
fixed-priority analysis. A deadline failure from this exact recurrence is not the
same thing as failing the Liu–Layland sufficient bound.

## EDF utilization test

For independent, preemptible periodic tasks on one processor with implicit
deadlines (`D_i = T_i`), no jitter, no suspension, and zero overhead, EDF is
schedulable exactly when

```text
sum(C_i / T_i) <= 1.
```

Under those assumptions the condition is both necessary and sufficient. The
simple utilization test is not valid for general constrained or arbitrary
deadlines; those models need a processor-demand or demand-bound analysis.
DeadlineLab evaluates the capacity comparison with overflow-checked reduced
rational arithmetic. If the exact comparison cannot be completed safely, the
result is inconclusive rather than inferred from a rounded floating-point sum.

## WCET proof headroom

`analyze_wcet_headroom` quantifies analytical margin without presenting it as a
hardware measurement. It first requires the selected policy's top-level baseline
outcome to be `schedulable`. For each task independently, the analysis keeps every
other task parameter fixed and uses checked integer search to find:

- the largest execution budget for which the complete task set remains proven
  schedulable; and
- when representable, the next budget and the top-level outcome at which that
  proof ends.

`proof_headroom` is the difference between the last proven and baseline execution
budgets. A boundary outcome of `unschedulable` is a proof of failure under the
selected model. A boundary outcome of `inconclusive` means only that the available
test no longer establishes schedulability. The result also records the limiting
task and its response-time status when RTA supplies one. FCFS and task models not
covered by the selected analytical test return `not applicable`.

For the checked-in robotics model, raising only `control_loop` from its baseline
budget of 2 leaves the complete set proven through 15. At 16, RM is inconclusive
for the asynchronous supplied phasing (the limiting `safety_monitor` response is
58), while EDF proves the implicit-deadline set unschedulable because utilization
exceeds one. This distinction is exactly why the API reports the first unproven
outcome rather than calling every proof boundary a failure.

## Priority-inversion demonstration

The separate H/M/L demonstration intentionally adds one mutex. Low locks it,
High later blocks on it, and Medium can delay Low under a normal mutex. With
priority inheritance, Low temporarily executes at High's priority until it
unlocks. This is a focused deterministic illustration, not an RTOS, a general
mutex implementation, or part of the periodic-task feasibility tests.

## Primary references

- C. L. Liu and J. W. Layland, “Scheduling Algorithms for Multiprogramming in a
  Hard-Real-Time Environment,” *Journal of the ACM*, 20(1), 1973, pp. 46–61.
- M. Joseph and P. Pandya, “Finding Response Times in a Real-Time System,” *The
  Computer Journal*, 29(5), 1986, pp. 390–395.
- J. P. Lehoczky, L. Sha, and Y. Ding, “The Rate Monotonic Scheduling Algorithm:
  Exact Characterization and Average Case Behavior,” *Proceedings of the IEEE
  Real-Time Systems Symposium*, 1989, pp. 166–171.
