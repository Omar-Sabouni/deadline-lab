import type { StudioPolicy } from "./model";

export interface AnalysisTaskView {
  taskName: string;
  responseTime: number | null;
  deadline: number | null;
  schedulable: boolean | null;
  status: string;
}

export interface HeadroomTaskView {
  taskName: string;
  baselineExecutionTime: number | null;
  maximumProvenExecutionTime: number | null;
  firstUnprovenExecutionTime: number | null;
  boundaryOutcome: string;
}

export interface SimulationTaskView {
  taskName: string;
  releases: number;
  completions: number;
  deadlineMisses: number;
  worstResponseTime: number | null;
  maximumLateness: number | null;
  pendingJobs: number;
}

export interface SliceView {
  start: number;
  end: number;
  taskName: string;
  jobNumber: number;
}

export interface EventView {
  time: number;
  type: string;
  taskName: string;
  jobNumber: number;
  detail: string;
  deadline?: number;
}

export interface ResultView {
  raw: unknown;
  schemaVersion: string;
  engineVersion: string;
  analysis: {
    outcome: string;
    explanation: string;
    utilization: number;
    assumptions: string[];
    method: string;
    perTask: AnalysisTaskView[];
    rmTest: TestView | null;
    edfTest: TestView | null;
  };
  headroom: {
    applicable: boolean;
    explanation: string;
    perTask: HeadroomTaskView[];
  };
  simulation: {
    horizon: number;
    simulatedUntil: number;
    terminationReason: string;
    truncated: boolean;
    deadlineMisses: number;
    preemptions: number;
    contextSwitches: number;
    cpuUtilization: number;
    maximumLateness: number | null;
    pendingJobs: number;
    perTask: SimulationTaskView[];
    slices: SliceView[];
    events: EventView[];
  };
  priorityInversion: {
    withoutInheritance: number;
    withInheritance: number;
  };
}

export interface TestView {
  applicable: boolean;
  outcome: string;
  utilization: number | null;
  bound: number | null;
  explanation: string;
}

export interface ComparisonView {
  policy: StudioPolicy;
  status: "ready" | "running" | "error";
  result: ResultView | null;
  error?: string;
}

type AnyRecord = Record<string, unknown>;

function record(value: unknown): AnyRecord {
  return value != null && typeof value === "object" ? (value as AnyRecord) : {};
}

function first(source: AnyRecord, ...keys: string[]): unknown {
  for (const key of keys) {
    if (source[key] !== undefined) return source[key];
  }
  return undefined;
}

function number(source: AnyRecord, keys: string[], fallback = 0): number {
  const value = first(source, ...keys);
  return typeof value === "number" && Number.isFinite(value) ? value : fallback;
}

function nullableNumber(source: AnyRecord, keys: string[]): number | null {
  const value = first(source, ...keys);
  return typeof value === "number" && Number.isFinite(value) ? value : null;
}

function text(source: AnyRecord, keys: string[], fallback = ""): string {
  const value = first(source, ...keys);
  return typeof value === "string" ? value : fallback;
}

function boolean(source: AnyRecord, keys: string[], fallback = false): boolean {
  const value = first(source, ...keys);
  return typeof value === "boolean" ? value : fallback;
}

function array(value: unknown): unknown[] {
  return Array.isArray(value) ? value : [];
}

function perTaskArray(value: unknown): AnyRecord[] {
  if (Array.isArray(value)) return value.map(record);
  const source = record(value);
  return Object.entries(source).map(([taskName, details]) => ({ taskName, ...record(details) }));
}

function normalizeOutcome(value: string): string {
  const normalized = value.replace(/[_-]+/g, " ").trim();
  if (!normalized) return "Not applicable";
  return normalized.charAt(0).toUpperCase() + normalized.slice(1).toLowerCase();
}

function normalizeTest(value: unknown): TestView | null {
  const source = record(value);
  if (!Object.keys(source).length) return null;
  return {
    applicable: boolean(source, ["applicable"]),
    outcome: normalizeOutcome(text(source, ["outcome"], boolean(source, ["schedulable"]) ? "Schedulable" : "Not applicable")),
    utilization: nullableNumber(source, ["utilization"]),
    bound: nullableNumber(source, ["bound"]),
    explanation: text(source, ["explanation"]),
  };
}

export function normalizeResult(value: unknown): ResultView {
  const root = record(value);
  const analysis = record(root.analysis);
  const tests = record(analysis.tests);
  const headroom = record(root.headroom ?? analysis.wcet_headroom);
  const simulation = record(root.simulation);
  const metrics = record(simulation.metrics);
  const priorityInversion = record(root.priorityInversion ?? root.priority_inversion);
  const withoutInheritanceValue = first(priorityInversion, "withoutInheritance", "without_inheritance");
  const withInheritanceValue = first(priorityInversion, "withInheritance", "with_inheritance");
  const withoutInheritance =
    typeof withoutInheritanceValue === "number"
      ? withoutInheritanceValue
      : number(record(withoutInheritanceValue), ["highTaskBlockingTime", "highPriorityBlocking", "high_priority_blocking", "blocking"], 7);
  const withInheritance =
    typeof withInheritanceValue === "number"
      ? withInheritanceValue
      : number(record(withInheritanceValue), ["highTaskBlockingTime", "highPriorityBlocking", "high_priority_blocking", "blocking"], 3);

  const simulationTasks = perTaskArray(simulation.perTask ?? simulation.per_task ?? simulation.tasks).map((item) => ({
    taskName: text(item, ["taskName", "task_name", "task", "name"], "Task"),
    releases: number(item, ["releases"]),
    completions: number(item, ["completions"]),
    deadlineMisses: number(item, ["deadlineMisses", "deadline_misses"]),
    worstResponseTime: nullableNumber(item, ["worstResponseTime", "worst_response_time"]),
    maximumLateness: nullableNumber(item, ["maximumLateness", "maximum_lateness"]),
    pendingJobs: number(item, ["pendingJobs", "unfinishedJobs", "pending_jobs", "unfinished_jobs"]),
  }));

  return {
    raw: value,
    schemaVersion: (() => {
      if (typeof root.reportJson === "string") {
        try {
          const report = record(JSON.parse(root.reportJson));
          return String(first(report, "schema_version", "schemaVersion") ?? "2");
        } catch {
          return "2";
        }
      }
      return String(first(root, "schemaVersion", "schema_version") ?? "2");
    })(),
    engineVersion: text(root, ["engineVersion", "engine_version"], "2.0.0"),
    analysis: {
      outcome: normalizeOutcome(text(analysis, ["outcome"], "Not applicable")),
      explanation: text(analysis, ["explanation"], "No analytical explanation was returned."),
      utilization: number(analysis, ["utilization", "cpuUtilization", "cpu_utilization"]),
      assumptions: array(analysis.assumptions).filter((item): item is string => typeof item === "string"),
      method: text(analysis, ["method"], "analytical"),
      rmTest: normalizeTest(tests.rm ?? tests.rateMonotonic ?? analysis.rmUtilization),
      edfTest: normalizeTest(tests.edf ?? analysis.edfUtilization),
      perTask: perTaskArray(analysis.perTask ?? analysis.per_task ?? analysis.responseTimes ?? analysis.response_time_analysis).map((item) => ({
        taskName: text(item, ["taskName", "task_name", "task", "name"], "Task"),
        responseTime: nullableNumber(item, ["responseTime", "response_time"]),
        deadline: nullableNumber(item, ["deadline", "relativeDeadline", "relative_deadline"]),
        schedulable:
          typeof first(item, "schedulable") === "boolean" ? boolean(item, ["schedulable"]) : null,
        status: normalizeOutcome(text(item, ["status"], "Not applicable")),
      })),
    },
    headroom: {
      applicable: boolean(headroom, ["applicable"]),
      explanation: text(headroom, ["explanation"], "Proof headroom is not available for this policy or workload."),
      perTask: perTaskArray(headroom.perTask ?? headroom.per_task ?? headroom.tasks).map((item) => ({
        taskName: text(item, ["taskName", "task_name", "task", "name"], "Task"),
        baselineExecutionTime: nullableNumber(item, ["baselineExecutionTime", "baseline_execution_time", "baselineWcet"]),
        maximumProvenExecutionTime: nullableNumber(item, ["maximumProvenExecutionTime", "maximum_proven_execution_time", "maxProvenExecutionTime"]),
        firstUnprovenExecutionTime: nullableNumber(item, ["firstUnprovenExecutionTime", "first_unproven_execution_time", "firstProofLossExecutionTime"]),
        boundaryOutcome: normalizeOutcome(text(item, ["boundaryOutcome", "firstUnprovenOutcome", "boundary_outcome", "first_unproven_outcome", "nextOutcome"], "Inconclusive")),
      })),
    },
    simulation: {
      horizon: number(simulation, ["horizon"]),
      simulatedUntil: number(simulation, ["simulatedUntil", "simulated_until"], number(simulation, ["horizon"])),
      terminationReason: text(simulation, ["terminationReason", "termination_reason"], "Horizon reached"),
      truncated: boolean(simulation, ["truncated", "outputTruncated", "output_truncated"]),
      deadlineMisses: number(metrics, ["deadlineMisses", "deadline_misses"], number(simulation, ["deadlineMisses", "deadline_misses"])),
      preemptions: number(metrics, ["preemptions"], number(simulation, ["preemptions"])),
      contextSwitches: number(metrics, ["contextSwitches", "context_switches"], number(simulation, ["contextSwitches", "context_switches"])),
      cpuUtilization: number(metrics, ["cpuUtilization", "cpu_utilization"], number(simulation, ["cpuUtilization", "cpu_utilization"])),
      maximumLateness: nullableNumber(metrics, ["maximumLateness", "maximum_lateness"]) ?? nullableNumber(simulation, ["maximumLateness", "maximum_lateness"]),
      pendingJobs: number(metrics, ["pendingJobs", "unfinishedJobs", "pending_jobs", "unfinished_jobs"], simulationTasks.reduce((sum, item) => sum + item.pendingJobs, 0)),
      perTask: simulationTasks,
      slices: array(simulation.slices ?? simulation.run_slices).map(record).map((item) => ({
        start: number(item, ["start", "startTime", "start_time"]),
        end: number(item, ["end", "endTime", "end_time"]),
        taskName: text(item, ["taskName", "task_name", "task", "name"], "Idle"),
        jobNumber: number(item, ["jobNumber", "job_number", "job"], 0),
      })),
      events: array(simulation.events ?? simulation.trace).map(record).map((item) => ({
        time: number(item, ["time"]),
        type: text(item, ["type", "eventType", "event_type"], "event"),
        taskName: text(item, ["taskName", "task_name", "task", "name"], ""),
        jobNumber: number(item, ["jobNumber", "job_number", "job"], 0),
        detail: text(item, ["detail", "description"]),
        deadline: nullableNumber(item, ["deadline", "absoluteDeadline", "absolute_deadline"]) ?? undefined,
      })),
    },
    priorityInversion: { withoutInheritance, withInheritance },
  };
}

export function outcomeTone(outcome: string): "good" | "bad" | "warning" | "neutral" {
  const value = outcome.toLowerCase();
  if (value.includes("unschedulable") || value.includes("deadline exceeded") || value.includes("miss")) return "bad";
  if (value.includes("schedulable")) return "good";
  if (value.includes("inconclusive") || value.includes("proof lost") || value.includes("truncated")) return "warning";
  return "neutral";
}

export function formatPercent(value: number): string {
  return `${(value * 100).toLocaleString(undefined, { maximumFractionDigits: 1 })}%`;
}
