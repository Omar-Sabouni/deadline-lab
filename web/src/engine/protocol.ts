export const ENGINE_LIMITS = Object.freeze({
  maximumTasks: 32,
  maximumHorizon: 100_000,
  maximumTaskValue: 1_000_000_000,
  maximumOutputs: 200_000,
  defaultTimeoutMs: 15_000,
});

export type Policy = "rm" | "edf" | "fp" | "fcfs";

export interface TaskInput {
  name: string;
  executionTime: number;
  period: number;
  relativeDeadline: number;
  releaseOffset: number;
  fixedPriority?: number | null;
}

export interface RunRequest {
  tasks: TaskInput[];
  policy: Policy;
  horizon: number;
  includeEvents?: boolean;
  stopOnFirstMiss?: boolean;
}

export type AnalysisOutcome =
  | "schedulable"
  | "unschedulable"
  | "inconclusive"
  | "not_applicable";

export interface UtilizationTestResult {
  applicable: boolean;
  schedulable: boolean;
  outcome: AnalysisOutcome;
  utilization: number;
  bound: number;
  explanation: string;
}

export interface ResponseTimeResult {
  taskName: string;
  converged: boolean;
  schedulable: boolean;
  responseTime: number | null;
  iterations: number;
  status: string;
  deadline: number;
  slack: number | null;
}

export interface AnalysisResult {
  outcome: AnalysisOutcome;
  method: "analytical";
  utilization: number;
  explanation: string;
  assumptions: string[];
  tests: {
    rm: UtilizationTestResult;
    edf: UtilizationTestResult;
  };
  perTask: ResponseTimeResult[];
}

export interface TaskHeadroomResult {
  taskName: string;
  baselineExecutionTime: number;
  maximumProvenExecutionTime: number | null;
  firstUnprovenExecutionTime: number | null;
  boundaryFound: boolean;
  firstUnprovenOutcome: AnalysisOutcome | null;
  limitingTaskName: string | null;
  limitingResponseTime: number | null;
  limitingResponseTimeStatus: string | null;
  explanation: string;
}

export interface HeadroomResult {
  applicable: boolean;
  baselineOutcome: AnalysisOutcome;
  explanation: string;
  perTask: TaskHeadroomResult[];
}

export interface SimulationMetrics {
  cpuUtilization: number;
  preemptions: number;
  contextSwitches: number;
  deadlineMisses: number;
  maximumLateness: number | null;
  pendingJobs: number;
  oldestPendingAge: number;
  maximumPendingTardiness: number;
}

export interface TaskSimulationResult {
  taskName: string;
  releases: number;
  completions: number;
  deadlineMisses: number;
  averageResponseTime: number | null;
  worstResponseTime: number | null;
  maximumLateness: number | null;
  pendingJobs: number;
  oldestPendingAge: number;
  maximumPendingTardiness: number;
}

export interface RunSlice {
  start: number;
  end: number;
  taskName: string;
  jobNumber: number;
}

export interface TraceEvent {
  time: number;
  type: string;
  taskName: string;
  jobNumber: number;
  releaseTime: number;
  absoluteDeadline: number;
  remainingTime: number;
  detail: string;
}

export interface SimulationResult {
  horizon: number;
  simulatedUntil: number;
  traceLevel: "compact";
  terminationReason: "horizon_reached" | "first_deadline_miss" | "trace_limit_reached";
  truncated: boolean;
  outputTruncated: boolean;
  metrics: SimulationMetrics;
  perTask: TaskSimulationResult[];
  slices: RunSlice[];
  events: TraceEvent[];
}

export interface InversionSlice {
  start: number;
  end: number;
  actor: string;
  state: string;
}

export interface InversionModeResult {
  priorityInheritance: boolean;
  highTaskBlockingTime: number;
  timeline: InversionSlice[];
}

export interface PriorityInversionResult {
  withoutInheritance: InversionModeResult;
  withInheritance: InversionModeResult;
  blockingReduction: number;
}

export interface RunResult {
  protocolVersion: "1.0";
  engineVersion: string;
  policy: Policy;
  /** Canonical snake_case schema-v2 report from the shared native serializer. */
  reportJson: string;
  analysis: AnalysisResult;
  headroom: HeadroomResult;
  simulation: SimulationResult;
  priorityInversion: PriorityInversionResult;
}

export type EngineErrorCode =
  | "VALIDATION_ERROR"
  | "ENGINE_ERROR"
  | "MODULE_LOAD_ERROR"
  | "PROTOCOL_ERROR"
  | "OUTPUT_LIMIT"
  | "STALE_REQUEST"
  | "ABORTED"
  | "TIMEOUT"
  | "WORKER_ERROR"
  | "DISPOSED";

export interface EngineErrorPayload {
  code: EngineErrorCode;
  message: string;
  recoverable: boolean;
}

export interface EngineSuccessEnvelope {
  ok: true;
  result: RunResult;
}

export interface EngineFailureEnvelope {
  ok: false;
  error: EngineErrorPayload;
}

export type EngineEnvelope = EngineSuccessEnvelope | EngineFailureEnvelope;

export interface WorkerRunMessage {
  kind: "run";
  requestId: number;
  moduleUrl: string;
  payload: RunRequest;
}

export interface WorkerCancelMessage {
  kind: "cancel";
  requestId: number;
}

export type WorkerRequestMessage = WorkerRunMessage | WorkerCancelMessage;

export interface WorkerResultMessage {
  kind: "result";
  requestId: number;
  envelope: EngineEnvelope;
}

export type WorkerResponseMessage = WorkerResultMessage;
