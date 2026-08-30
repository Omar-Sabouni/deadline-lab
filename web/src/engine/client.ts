import {
  ENGINE_LIMITS,
  type EngineErrorCode,
  type EngineErrorPayload,
  type Policy,
  type RunRequest,
  type RunResult,
  type TaskInput,
  type WorkerRequestMessage,
  type WorkerResponseMessage,
} from "./protocol";

export type { Policy, RunRequest, RunResult, TaskInput } from "./protocol";

export interface RunOptions {
  timeoutMs?: number;
  signal?: AbortSignal;
}

export interface DeadlineLabClient {
  run(request: RunRequest, options?: RunOptions): Promise<RunResult>;
  cancel(reason?: string): void;
  dispose(): void;
}

export interface DeadlineLabClientOptions {
  moduleUrl?: string;
  defaultTimeoutMs?: number;
  workerFactory?: () => Worker;
}

export class DeadlineLabClientError extends Error {
  readonly code: EngineErrorCode;
  readonly recoverable: boolean;

  constructor(payload: EngineErrorPayload) {
    super(payload.message);
    this.name = "DeadlineLabClientError";
    this.code = payload.code;
    this.recoverable = payload.recoverable;
  }
}

interface PendingRun {
  requestId: number;
  resolve: (result: RunResult) => void;
  reject: (error: DeadlineLabClientError) => void;
  timer: ReturnType<typeof setTimeout> | null;
  signal?: AbortSignal;
  abortHandler?: () => void;
}

const POLICIES: ReadonlySet<Policy> = new Set(["rm", "edf", "fp", "fcfs"]);

function clientError(
  code: EngineErrorCode,
  message: string,
  recoverable = true,
): DeadlineLabClientError {
  return new DeadlineLabClientError({ code, message, recoverable });
}

function requireInteger(
  value: unknown,
  label: string,
  minimum: number,
  maximum: number = ENGINE_LIMITS.maximumTaskValue,
): asserts value is number {
  if (!Number.isSafeInteger(value) || Number(value) < minimum || Number(value) > maximum) {
    throw clientError(
      "VALIDATION_ERROR",
      `${label} must be a whole number from ${minimum.toLocaleString()} to ${maximum.toLocaleString()}.`,
    );
  }
}

function validateTask(task: TaskInput, index: number, policy: Policy): void {
  const label = `Task ${index + 1}`;
  if (!task || typeof task !== "object") {
    throw clientError("VALIDATION_ERROR", `${label} must be an object.`);
  }
  if (typeof task.name !== "string" || task.name.trim().length === 0) {
    throw clientError("VALIDATION_ERROR", `${label} needs a non-empty name.`);
  }
  requireInteger(task.executionTime, `${task.name} execution time`, 1);
  requireInteger(task.period, `${task.name} period`, 1);
  requireInteger(task.relativeDeadline, `${task.name} deadline`, 1);
  requireInteger(task.releaseOffset, `${task.name} release offset`, 0);

  if (task.fixedPriority != null) {
    requireInteger(task.fixedPriority, `${task.name} fixed priority`, 1);
  } else if (policy === "fp") {
    throw clientError(
      "VALIDATION_ERROR",
      `${task.name} needs a fixed priority when the FP policy is selected.`,
    );
  }
}

export function validateRunRequest(request: RunRequest): void {
  if (!request || typeof request !== "object") {
    throw clientError("VALIDATION_ERROR", "The engine request must be an object.");
  }
  if (!Array.isArray(request.tasks) || request.tasks.length === 0) {
    throw clientError("VALIDATION_ERROR", "Add at least one task before running the engine.");
  }
  if (request.tasks.length > ENGINE_LIMITS.maximumTasks) {
    throw clientError(
      "VALIDATION_ERROR",
      `Browser analysis is limited to ${ENGINE_LIMITS.maximumTasks} tasks.`,
    );
  }
  if (!POLICIES.has(request.policy)) {
    throw clientError("VALIDATION_ERROR", "Policy must be rm, edf, fp, or fcfs.");
  }
  requireInteger(request.horizon, "Simulation horizon", 1, ENGINE_LIMITS.maximumHorizon);
  if (request.includeEvents !== undefined && typeof request.includeEvents !== "boolean") {
    throw clientError("VALIDATION_ERROR", "includeEvents must be true or false.");
  }
  if (request.stopOnFirstMiss !== undefined && typeof request.stopOnFirstMiss !== "boolean") {
    throw clientError("VALIDATION_ERROR", "stopOnFirstMiss must be true or false.");
  }

  const names = new Set<string>();
  const priorities = new Set<number>();
  request.tasks.forEach((task, index) => {
    validateTask(task, index, request.policy);
    const normalizedName = task.name.trim();
    if (names.has(normalizedName)) {
      throw clientError("VALIDATION_ERROR", `Task names must be unique: ${normalizedName}.`);
    }
    names.add(normalizedName);
    if (request.policy === "fp" && task.fixedPriority != null) {
      if (priorities.has(task.fixedPriority)) {
        throw clientError(
          "VALIDATION_ERROR",
          `Fixed priorities must be unique; ${task.fixedPriority} is repeated.`,
        );
      }
      priorities.add(task.fixedPriority);
    }
  });
}

function defaultModuleUrl(): string {
  const base = typeof document === "undefined" ? globalThis.location.href : document.baseURI;
  return new URL("wasm/deadlinelab.js", base).href;
}

function defaultWorkerFactory(): Worker {
  return new Worker(new URL("./worker.ts", import.meta.url), {
    type: "module",
    name: "deadlinelab-engine",
  });
}

class WorkerDeadlineLabClient implements DeadlineLabClient {
  private readonly moduleUrl: string;
  private readonly defaultTimeoutMs: number;
  private readonly workerFactory: () => Worker;
  private worker: Worker | null = null;
  private pending: PendingRun | null = null;
  private nextRequestId = 1;
  private disposed = false;

  constructor(options: DeadlineLabClientOptions) {
    this.moduleUrl = options.moduleUrl ?? defaultModuleUrl();
    this.defaultTimeoutMs = options.defaultTimeoutMs ?? ENGINE_LIMITS.defaultTimeoutMs;
    requireInteger(this.defaultTimeoutMs, "Default engine timeout", 1, 300_000);
    this.workerFactory = options.workerFactory ?? defaultWorkerFactory;
  }

  run(request: RunRequest, options: RunOptions = {}): Promise<RunResult> {
    try {
      if (this.disposed) throw clientError("DISPOSED", "This engine client has been disposed.", false);
      validateRunRequest(request);
      if (options.signal?.aborted) throw clientError("ABORTED", "The engine run was cancelled.");
      if (options.timeoutMs !== undefined) {
        requireInteger(options.timeoutMs, "Engine timeout", 1, 300_000);
      }
    } catch (error) {
      return Promise.reject(
        error instanceof DeadlineLabClientError
          ? error
          : clientError("VALIDATION_ERROR", error instanceof Error ? error.message : "Invalid request."),
      );
    }

    if (this.pending) {
      this.rejectPending(
        clientError("STALE_REQUEST", "A newer engine run replaced this request."),
        true,
      );
    }

    const requestId = this.nextRequestId++;
    return new Promise<RunResult>((resolve, reject) => {
      let worker: Worker;
      try {
        worker = this.ensureWorker();
      } catch (error) {
        reject(
          clientError(
            "WORKER_ERROR",
            error instanceof Error ? error.message : "Unable to start the engine worker.",
          ),
        );
        return;
      }

      const timeoutMs = options.timeoutMs ?? this.defaultTimeoutMs;
      const pending: PendingRun = {
        requestId,
        resolve,
        reject,
        timer: null,
        signal: options.signal,
      };
      pending.timer = setTimeout(() => {
        if (this.pending?.requestId !== requestId) return;
        this.rejectPending(
          clientError(
            "TIMEOUT",
            `The engine did not finish within ${(timeoutMs / 1_000).toFixed(1)} seconds. Reduce the horizon or task set and retry.`,
          ),
          true,
        );
      }, timeoutMs);
      if (options.signal) {
        pending.abortHandler = () => {
          if (this.pending?.requestId === requestId) {
            this.rejectPending(clientError("ABORTED", "The engine run was cancelled."), true);
          }
        };
        options.signal.addEventListener("abort", pending.abortHandler, { once: true });
      }
      this.pending = pending;

      const message: WorkerRequestMessage = {
        kind: "run",
        requestId,
        moduleUrl: this.moduleUrl,
        payload: request,
      };
      worker.postMessage(message);
    });
  }

  cancel(reason = "The engine run was cancelled."): void {
    if (this.pending) this.rejectPending(clientError("ABORTED", reason), true);
  }

  dispose(): void {
    if (this.disposed) return;
    this.disposed = true;
    if (this.pending) {
      this.rejectPending(clientError("DISPOSED", "The engine client was disposed.", false), false);
    }
    this.terminateWorker();
  }

  private ensureWorker(): Worker {
    if (this.worker) return this.worker;
    const worker = this.workerFactory();
    worker.addEventListener("message", this.handleMessage);
    worker.addEventListener("error", this.handleWorkerError);
    worker.addEventListener("messageerror", this.handleMessageError);
    this.worker = worker;
    return worker;
  }

  private readonly handleMessage = (event: MessageEvent<WorkerResponseMessage>): void => {
    const message = event.data;
    if (
      !this.pending ||
      !message ||
      message.kind !== "result" ||
      message.requestId !== this.pending.requestId
    ) {
      return;
    }

    const pending = this.takePending();
    if (!pending) return;
    if (message.envelope.ok) {
      pending.resolve(message.envelope.result);
    } else {
      pending.reject(new DeadlineLabClientError(message.envelope.error));
    }
  };

  private readonly handleWorkerError = (event: ErrorEvent): void => {
    if (!this.pending) return;
    event.preventDefault();
    this.rejectPending(
      clientError("WORKER_ERROR", event.message || "The engine worker stopped unexpectedly."),
      true,
    );
  };

  private readonly handleMessageError = (): void => {
    if (!this.pending) return;
    this.rejectPending(
      clientError("PROTOCOL_ERROR", "The engine worker returned an unreadable message."),
      true,
    );
  };

  private takePending(): PendingRun | null {
    const pending = this.pending;
    if (!pending) return null;
    this.pending = null;
    if (pending.timer) clearTimeout(pending.timer);
    if (pending.signal && pending.abortHandler) {
      pending.signal.removeEventListener("abort", pending.abortHandler);
    }
    return pending;
  }

  private rejectPending(error: DeadlineLabClientError, restartWorker: boolean): void {
    const pending = this.takePending();
    if (!pending) return;
    pending.reject(error);
    if (restartWorker) this.terminateWorker();
  }

  private terminateWorker(): void {
    if (!this.worker) return;
    this.worker.removeEventListener("message", this.handleMessage);
    this.worker.removeEventListener("error", this.handleWorkerError);
    this.worker.removeEventListener("messageerror", this.handleMessageError);
    this.worker.terminate();
    this.worker = null;
  }
}

export function createDeadlineLabClient(
  options: DeadlineLabClientOptions = {},
): DeadlineLabClient {
  return new WorkerDeadlineLabClient(options);
}

export function isWebAssemblySupported(): boolean {
  return typeof WebAssembly === "object" && typeof Worker === "function";
}
