/// <reference lib="webworker" />

import {
  ENGINE_LIMITS,
  type EngineEnvelope,
  type EngineErrorCode,
  type EngineFailureEnvelope,
  type RunResult,
  type WorkerRequestMessage,
  type WorkerResponseMessage,
} from "./protocol";

interface DeadlineLabModule {
  runDeadlineLab(payload: unknown): unknown;
  getDeadlineLabVersion(): string;
}

type DeadlineLabModuleFactory = (options?: {
  locateFile?: (path: string, prefix: string) => string;
}) => Promise<DeadlineLabModule>;

const workerScope = self as unknown as DedicatedWorkerGlobalScope;
const cancelledRequests = new Set<number>();
let latestRequestId = 0;
let loadedModuleUrl = "";
let modulePromise: Promise<DeadlineLabModule> | null = null;

function failure(
  code: EngineErrorCode,
  message: string,
  recoverable = true,
): EngineFailureEnvelope {
  return { ok: false, error: { code, message, recoverable } };
}

function errorMessage(error: unknown): string {
  if (error instanceof Error && error.message) return error.message;
  return typeof error === "string" ? error : "Unknown WebAssembly engine failure.";
}

function resolveModuleUrl(moduleUrl: string): URL {
  const resolved = new URL(moduleUrl, workerScope.location.href);
  if (resolved.protocol !== "http:" && resolved.protocol !== "https:") {
    throw new Error("The WebAssembly module URL must use HTTP or HTTPS.");
  }
  if (resolved.origin !== workerScope.location.origin) {
    throw new Error("The WebAssembly module must be served from the same origin as Studio.");
  }
  return resolved;
}

function loadModule(moduleUrl: string): Promise<DeadlineLabModule> {
  const resolved = resolveModuleUrl(moduleUrl);
  if (modulePromise && loadedModuleUrl === resolved.href) return modulePromise;

  loadedModuleUrl = resolved.href;
  modulePromise = import(/* @vite-ignore */ resolved.href)
    .then((namespace: unknown) => {
      const candidate = namespace as {
        default?: DeadlineLabModuleFactory;
        createDeadlineLabModule?: DeadlineLabModuleFactory;
      };
      const factory = candidate.default ?? candidate.createDeadlineLabModule;
      if (typeof factory !== "function") {
        throw new Error("The DeadlineLab module does not export its Emscripten factory.");
      }
      return factory({
        locateFile: (path) => new URL(path, resolved).href,
      });
    })
    .then((module) => {
      if (typeof module.runDeadlineLab !== "function") {
        throw new Error("The DeadlineLab module is missing runDeadlineLab().");
      }
      return module;
    })
    .catch((error: unknown) => {
      modulePromise = null;
      loadedModuleUrl = "";
      throw error;
    });
  return modulePromise;
}

function isEnvelope(value: unknown): value is EngineEnvelope {
  if (!value || typeof value !== "object") return false;
  const envelope = value as Partial<EngineEnvelope>;
  if (envelope.ok === true) return "result" in envelope;
  if (envelope.ok === false) return "error" in envelope;
  return false;
}

function countOutputs(result: RunResult): number {
  const slices = Array.isArray(result.simulation?.slices) ? result.simulation.slices.length : 0;
  const events = Array.isArray(result.simulation?.events) ? result.simulation.events.length : 0;
  return slices + events;
}

function post(requestId: number, envelope: EngineEnvelope): void {
  const response: WorkerResponseMessage = { kind: "result", requestId, envelope };
  workerScope.postMessage(response);
}

workerScope.onmessage = async (event: MessageEvent<WorkerRequestMessage>) => {
  const message = event.data;
  if (message.kind === "cancel") {
    cancelledRequests.add(message.requestId);
    return;
  }

  latestRequestId = Math.max(latestRequestId, message.requestId);
  try {
    const module = await loadModule(message.moduleUrl);
    if (cancelledRequests.has(message.requestId) || message.requestId !== latestRequestId) return;

    const rawEnvelope = module.runDeadlineLab(message.payload);
    if (!isEnvelope(rawEnvelope)) {
      post(
        message.requestId,
        failure("PROTOCOL_ERROR", "The WebAssembly engine returned an invalid response.", false),
      );
      return;
    }
    if (rawEnvelope.ok && countOutputs(rawEnvelope.result) > ENGINE_LIMITS.maximumOutputs) {
      post(
        message.requestId,
        failure(
          "OUTPUT_LIMIT",
          `The engine returned more than ${ENGINE_LIMITS.maximumOutputs.toLocaleString()} timeline records.`,
        ),
      );
      return;
    }
    if (!cancelledRequests.has(message.requestId) && message.requestId === latestRequestId) {
      post(message.requestId, rawEnvelope);
    }
  } catch (error) {
    if (!cancelledRequests.has(message.requestId) && message.requestId === latestRequestId) {
      post(
        message.requestId,
        failure(
          modulePromise ? "ENGINE_ERROR" : "MODULE_LOAD_ERROR",
          errorMessage(error),
          true,
        ),
      );
    }
  } finally {
    cancelledRequests.delete(message.requestId);
  }
};

export {};
