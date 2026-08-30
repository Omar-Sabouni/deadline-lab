export type StudioPolicy = "rm" | "edf" | "fp" | "fcfs";

export interface StudioTask {
  id: string;
  name: string;
  executionTime: number;
  period: number;
  relativeDeadline: number;
  releaseOffset: number;
  fixedPriority: number | null;
}

export interface ScenarioState {
  version: 1;
  title: string;
  tasks: StudioTask[];
  policy: StudioPolicy;
  horizon: number;
}

export interface StudioPreset {
  id: "robotics" | "harmonic" | "deadline-miss";
  label: string;
  shortLabel: string;
  description: string;
  horizon: number;
  policy: StudioPolicy;
  tasks: Omit<StudioTask, "id">[];
}

export const POLICY_META: Record<
  StudioPolicy,
  { label: string; short: string; description: string }
> = {
  rm: {
    label: "Rate monotonic",
    short: "RM",
    description: "Shorter periods receive higher priority.",
  },
  edf: {
    label: "Earliest deadline first",
    short: "EDF",
    description: "The closest absolute deadline runs first.",
  },
  fp: {
    label: "Fixed priority",
    short: "FP",
    description: "Lower numeric priority values run first.",
  },
  fcfs: {
    label: "First come, first served",
    short: "FCFS",
    description: "Jobs run in release order without preemption.",
  },
};

const roboticsTasks: StudioPreset["tasks"] = [
  {
    name: "IMU_sampling",
    executionTime: 1,
    period: 10,
    relativeDeadline: 10,
    releaseOffset: 0,
    fixedPriority: 2,
  },
  {
    name: "control_loop",
    executionTime: 2,
    period: 20,
    relativeDeadline: 20,
    releaseOffset: 0,
    fixedPriority: 3,
  },
  {
    name: "motor_communication",
    executionTime: 2,
    period: 25,
    relativeDeadline: 25,
    releaseOffset: 0,
    fixedPriority: 4,
  },
  {
    name: "safety_monitor",
    executionTime: 1,
    period: 50,
    relativeDeadline: 50,
    releaseOffset: 0,
    fixedPriority: 1,
  },
  {
    name: "telemetry_logging",
    executionTime: 4,
    period: 100,
    relativeDeadline: 100,
    releaseOffset: 7,
    fixedPriority: 5,
  },
];

export const PRESETS: StudioPreset[] = [
  {
    id: "robotics",
    label: "Robotics control stack",
    shortLabel: "Robotics",
    description:
      "A synthetic five-task control workload with sensing, actuation, safety and telemetry.",
    horizon: 200,
    policy: "rm",
    tasks: roboticsTasks,
  },
  {
    id: "harmonic",
    label: "Above the simple RM bound",
    shortLabel: "90% harmonic",
    description:
      "A harmonic 90% workload that exceeds the sufficient bound but remains provable with response-time analysis.",
    horizon: 200,
    policy: "rm",
    tasks: [
      {
        name: "fast_control",
        executionTime: 20,
        period: 50,
        relativeDeadline: 50,
        releaseOffset: 0,
        fixedPriority: 1,
      },
      {
        name: "mid_rate",
        executionTime: 25,
        period: 100,
        relativeDeadline: 100,
        releaseOffset: 0,
        fixedPriority: 2,
      },
      {
        name: "slow_service",
        executionTime: 50,
        period: 200,
        relativeDeadline: 200,
        releaseOffset: 0,
        fixedPriority: 3,
      },
    ],
  },
  {
    id: "deadline-miss",
    label: "Known overload",
    shortLabel: "Known miss",
    description:
      "A deliberately overloaded pair used to inspect deadline misses and growing backlog.",
    horizon: 40,
    policy: "rm",
    tasks: [
      {
        name: "overloaded_fast",
        executionTime: 3,
        period: 4,
        relativeDeadline: 4,
        releaseOffset: 0,
        fixedPriority: 1,
      },
      {
        name: "overloaded_slow",
        executionTime: 3,
        period: 5,
        relativeDeadline: 5,
        releaseOffset: 0,
        fixedPriority: 2,
      },
    ],
  },
];

let idSequence = 0;

export function createTaskId(name = "task"): string {
  idSequence += 1;
  return `${name.toLowerCase().replace(/[^a-z0-9]+/g, "-")}-${Date.now().toString(36)}-${idSequence}`;
}

export function materializePreset(preset: StudioPreset): StudioTask[] {
  return preset.tasks.map((task) => ({ ...task, id: createTaskId(task.name) }));
}

export function cloneTasks(tasks: StudioTask[]): StudioTask[] {
  return tasks.map((task) => ({ ...task, id: createTaskId(task.name) }));
}

export function policySupportsProof(policy: StudioPolicy): boolean {
  return policy !== "fcfs";
}

