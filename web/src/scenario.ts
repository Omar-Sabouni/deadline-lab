import { createTaskId, type ScenarioState, type StudioPolicy, type StudioTask } from "./model";

const MAX_SHARE_LENGTH = 8_192;
const NUMBER_LIMIT = 1_000_000_000;

export class ScenarioError extends Error {
  constructor(message: string) {
    super(message);
    this.name = "ScenarioError";
  }
}

function finiteInteger(value: unknown, field: string, minimum: number): number {
  const numeric = typeof value === "number" ? value : Number(value);
  if (!Number.isSafeInteger(numeric) || numeric < minimum || numeric > NUMBER_LIMIT) {
    throw new ScenarioError(
      `${field} must be a whole number from ${minimum.toLocaleString()} to ${NUMBER_LIMIT.toLocaleString()}.`,
    );
  }
  return numeric;
}

function validPolicy(value: unknown): value is StudioPolicy {
  return value === "rm" || value === "edf" || value === "fp" || value === "fcfs";
}

export function validateTasks(tasks: StudioTask[], policy?: StudioPolicy): string[] {
  const problems: string[] = [];
  if (tasks.length === 0) problems.push("Add at least one task.");
  if (tasks.length > 32) problems.push("Browser scenarios are limited to 32 tasks.");

  const names = new Set<string>();
  const priorities = new Set<number>();
  tasks.forEach((task, index) => {
    const label = task.name.trim() || `Task ${index + 1}`;
    if (!task.name.trim()) problems.push(`Task ${index + 1} needs a name.`);
    if (names.has(task.name.trim())) problems.push(`Task names must be unique: ${label}.`);
    names.add(task.name.trim());

    const checks: Array<[number, string, number]> = [
      [task.executionTime, "execution time", 1],
      [task.period, "period", 1],
      [task.relativeDeadline, "deadline", 1],
      [task.releaseOffset, "offset", 0],
    ];
    checks.forEach(([value, field, min]) => {
      if (!Number.isSafeInteger(value) || value < min || value > NUMBER_LIMIT) {
        problems.push(`${label}: ${field} must be an integer from ${min} to ${NUMBER_LIMIT}.`);
      }
    });
    if (policy === "fp") {
      if (!Number.isSafeInteger(task.fixedPriority) || Number(task.fixedPriority) < 1) {
        problems.push(`${label}: fixed priority must be a positive integer for FP.`);
      } else if (priorities.has(Number(task.fixedPriority))) {
        problems.push(`Fixed priorities must be unique; ${task.fixedPriority} is repeated.`);
      } else {
        priorities.add(Number(task.fixedPriority));
      }
    }
  });

  return [...new Set(problems)];
}

function parseCsvRow(line: string): string[] {
  const cells: string[] = [];
  let value = "";
  let quoted = false;
  for (let index = 0; index < line.length; index += 1) {
    const character = line[index];
    if (character === '"') {
      if (quoted && line[index + 1] === '"') {
        value += '"';
        index += 1;
      } else {
        quoted = !quoted;
      }
    } else if (character === "," && !quoted) {
      cells.push(value.trim());
      value = "";
    } else {
      value += character;
    }
  }
  if (quoted) throw new ScenarioError("CSV contains an unterminated quoted field.");
  cells.push(value.trim());
  return cells;
}

export function parseTaskCsv(text: string): StudioTask[] {
  const lines = text
    .replace(/^\uFEFF/, "")
    .split(/\r?\n/)
    .map((line) => line.trim())
    .filter((line) => line && !line.startsWith("#"));
  if (lines.length < 2) throw new ScenarioError("CSV needs a header and at least one task row.");

  const headers = parseCsvRow(lines[0]!).map((cell) => cell.toLowerCase());
  type CsvField = "name" | "executionTime" | "period" | "relativeDeadline" | "releaseOffset" | "fixedPriority";
  const aliases: Record<CsvField, readonly string[]> = {
    name: ["name", "task"],
    executionTime: ["c", "execution", "execution_time", "executiontime", "wcet"],
    period: ["t", "period"],
    relativeDeadline: ["d", "deadline", "relative_deadline", "relativedeadline"],
    releaseOffset: ["offset", "release_offset", "releaseoffset"],
    fixedPriority: ["priority", "fixed_priority", "fixedpriority"],
  };
  const indexOf = (key: CsvField): number =>
    headers.findIndex((header) => aliases[key].includes(header));
  const required: CsvField[] = ["name", "executionTime", "period", "relativeDeadline"];
  required.forEach((field) => {
    if (indexOf(field) < 0) throw new ScenarioError(`CSV is missing the ${aliases[field][0]!} column.`);
  });

  const tasks = lines.slice(1).map((line, rowIndex) => {
    const row = parseCsvRow(line);
    const name = row[indexOf("name")]?.trim();
    if (!name) throw new ScenarioError(`CSV row ${rowIndex + 2} needs a task name.`);
    const optional = (field: "releaseOffset" | "fixedPriority", fallback: number): number => {
      const position = indexOf(field);
      return position < 0 || row[position] === ""
        ? fallback
        : finiteInteger(row[position], `${name} ${aliases[field][0]!}`, field === "releaseOffset" ? 0 : 1);
    };
    return {
      id: createTaskId(name),
      name,
      executionTime: finiteInteger(row[indexOf("executionTime")], `${name} execution time`, 1),
      period: finiteInteger(row[indexOf("period")], `${name} period`, 1),
      relativeDeadline: finiteInteger(row[indexOf("relativeDeadline")], `${name} deadline`, 1),
      releaseOffset: optional("releaseOffset", 0),
      fixedPriority: optional("fixedPriority", rowIndex + 1),
    } satisfies StudioTask;
  });
  const errors = validateTasks(tasks);
  if (errors.length) throw new ScenarioError(errors[0]!);
  return tasks;
}

function normalizeScenario(value: unknown): ScenarioState {
  if (!value || typeof value !== "object") throw new ScenarioError("Scenario JSON must be an object.");
  const source = value as Partial<ScenarioState> & { tasks?: unknown[] };
  if (!Array.isArray(source.tasks)) throw new ScenarioError("Scenario JSON is missing a tasks array.");
  if (!validPolicy(source.policy)) throw new ScenarioError("Scenario policy must be rm, edf, fp, or fcfs.");
  const tasks = source.tasks.map((item, index) => {
    if (!item || typeof item !== "object") throw new ScenarioError(`Task ${index + 1} must be an object.`);
    const task = item as Partial<StudioTask>;
    const name = String(task.name ?? "").trim();
    if (!name) throw new ScenarioError(`Task ${index + 1} needs a name.`);
    return {
      id: createTaskId(name),
      name,
      executionTime: finiteInteger(task.executionTime, `${name} execution time`, 1),
      period: finiteInteger(task.period, `${name} period`, 1),
      relativeDeadline: finiteInteger(task.relativeDeadline, `${name} deadline`, 1),
      releaseOffset: finiteInteger(task.releaseOffset ?? 0, `${name} offset`, 0),
      fixedPriority:
        task.fixedPriority == null
          ? null
          : finiteInteger(task.fixedPriority, `${name} priority`, 1),
    } satisfies StudioTask;
  });
  const errors = validateTasks(tasks, source.policy);
  if (errors.length) throw new ScenarioError(errors[0]!);
  return {
    version: 1,
    title: String(source.title || "Imported scenario").slice(0, 100),
    tasks,
    policy: source.policy,
    horizon: finiteInteger(source.horizon ?? 200, "Horizon", 1),
  };
}

export function parseScenarioJson(text: string): ScenarioState {
  try {
    return normalizeScenario(JSON.parse(text));
  } catch (error) {
    if (error instanceof ScenarioError) throw error;
    throw new ScenarioError(error instanceof Error ? `Invalid JSON: ${error.message}` : "Invalid JSON.");
  }
}

function base64UrlEncode(value: string): string {
  const bytes = new TextEncoder().encode(value);
  let binary = "";
  bytes.forEach((byte) => {
    binary += String.fromCharCode(byte);
  });
  return btoa(binary).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/g, "");
}

function base64UrlDecode(value: string): string {
  const padded = value.replace(/-/g, "+").replace(/_/g, "/").padEnd(Math.ceil(value.length / 4) * 4, "=");
  const binary = atob(padded);
  return new TextDecoder().decode(Uint8Array.from(binary, (character) => character.charCodeAt(0)));
}

export function encodeScenario(scenario: ScenarioState): string {
  const encoded = base64UrlEncode(JSON.stringify(scenario));
  if (encoded.length > MAX_SHARE_LENGTH) {
    throw new ScenarioError("This scenario is too large for a reliable share link (8 KB maximum).");
  }
  return encoded;
}

export function decodeScenario(encoded: string): ScenarioState {
  if (encoded.length > MAX_SHARE_LENGTH) throw new ScenarioError("Shared scenario exceeds the 8 KB limit.");
  try {
    return normalizeScenario(JSON.parse(base64UrlDecode(encoded)));
  } catch (error) {
    if (error instanceof ScenarioError) throw error;
    throw new ScenarioError("The shared scenario link is invalid or corrupted.");
  }
}

export function downloadText(filename: string, text: string, type: string): void {
  const blob = new Blob([text], { type });
  const link = document.createElement("a");
  const url = URL.createObjectURL(blob);
  link.href = url;
  link.download = filename;
  link.click();
  window.setTimeout(() => URL.revokeObjectURL(url), 0);
}

export async function scenarioDigest(scenario: ScenarioState): Promise<string> {
  const bytes = new TextEncoder().encode(JSON.stringify(scenario));
  if (!crypto.subtle) return "unavailable";
  const digest = await crypto.subtle.digest("SHA-256", bytes);
  return Array.from(new Uint8Array(digest))
    .slice(0, 6)
    .map((byte) => byte.toString(16).padStart(2, "0"))
    .join("");
}
