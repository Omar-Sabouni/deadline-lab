import { createTaskId, type StudioPolicy, type StudioTask } from "../model";

interface TaskEditorProps {
  tasks: StudioTask[];
  policy: StudioPolicy;
  disabled?: boolean;
  onChange: (tasks: StudioTask[]) => void;
}

type NumericTaskField =
  | "executionTime"
  | "period"
  | "relativeDeadline"
  | "releaseOffset"
  | "fixedPriority";

function testIdName(name: string): string {
  return name.replace(/[^a-zA-Z0-9_-]/g, "_");
}

export function TaskEditor({ tasks, policy, disabled = false, onChange }: TaskEditorProps) {
  const update = (id: string, patch: Partial<StudioTask>): void => {
    onChange(tasks.map((task) => (task.id === id ? { ...task, ...patch } : task)));
  };

  const updateNumber = (id: string, field: NumericTaskField, rawValue: string): void => {
    const parsed = rawValue === "" ? Number.NaN : Number(rawValue);
    update(id, { [field]: field === "fixedPriority" && rawValue === "" ? null : parsed });
  };

  const addTask = (): void => {
    const index = tasks.length + 1;
    onChange([
      ...tasks,
      {
        id: createTaskId(`task-${index}`),
        name: `task_${index}`,
        executionTime: 1,
        period: 20,
        relativeDeadline: 20,
        releaseOffset: 0,
        fixedPriority: index,
      },
    ]);
  };

  return (
    <div className="task-editor">
      <div className="section-heading compact-heading">
        <div>
          <p className="eyebrow">Workload</p>
          <h2>Task model</h2>
        </div>
        <button
          className="button quiet small"
          type="button"
          onClick={addTask}
          disabled={disabled || tasks.length >= 32}
        >
          <span aria-hidden="true">＋</span> Add task
        </button>
      </div>
      <p className="section-note">
        Integer time units. WCET (C), period (T), and relative deadline (D) use the same unit.
      </p>
      <div className="table-scroll task-table-wrap" role="region" tabIndex={0} aria-label="Editable task model">
        <table className="task-table">
          <thead>
            <tr>
              <th scope="col">Task</th>
              <th scope="col"><abbr title="Worst-case execution time">C</abbr></th>
              <th scope="col"><abbr title="Period">T</abbr></th>
              <th scope="col"><abbr title="Relative deadline">D</abbr></th>
              <th scope="col">Offset</th>
              <th scope="col">Priority</th>
              <th scope="col"><span className="sr-only">Actions</span></th>
            </tr>
          </thead>
          <tbody>
            {tasks.map((task, index) => {
              const cleanName = testIdName(task.name);
              return (
                <tr key={task.id}>
                  <td data-label="Task">
                    <label className="sr-only" htmlFor={`task-name-${task.id}`}>
                      Task {index + 1} name
                    </label>
                    <input
                      id={`task-name-${task.id}`}
                      className="table-input task-name-input"
                      value={task.name}
                      maxLength={80}
                      disabled={disabled}
                      onChange={(event) => update(task.id, { name: event.currentTarget.value })}
                    />
                  </td>
                  {(
                    [
                      ["executionTime", "WCET", 1],
                      ["period", "Period", 1],
                      ["relativeDeadline", "Deadline", 1],
                      ["releaseOffset", "Release offset", 0],
                    ] as const
                  ).map(([field, label, minimum]) => (
                    <td key={field} data-label={label}>
                      <label className="sr-only" htmlFor={`${field}-${task.id}`}>
                        {task.name || `Task ${index + 1}`} {label}
                      </label>
                      <input
                        id={`${field}-${task.id}`}
                        className="table-input numeric-input"
                        data-testid={field === "executionTime" ? `task-execution-${cleanName}` : undefined}
                        type="number"
                        inputMode="numeric"
                        min={minimum}
                        max={1_000_000_000}
                        step={1}
                        value={Number.isNaN(task[field]) ? "" : task[field]}
                        disabled={disabled}
                        onChange={(event) => updateNumber(task.id, field, event.currentTarget.value)}
                      />
                    </td>
                  ))}
                  <td data-label="Priority">
                    <label className="sr-only" htmlFor={`priority-${task.id}`}>
                      {task.name || `Task ${index + 1}`} fixed priority
                    </label>
                    <input
                      id={`priority-${task.id}`}
                      className="table-input numeric-input"
                      type="number"
                      inputMode="numeric"
                      min={1}
                      max={1_000_000_000}
                      step={1}
                      value={task.fixedPriority ?? ""}
                      disabled={disabled}
                      aria-required={policy === "fp"}
                      onChange={(event) => updateNumber(task.id, "fixedPriority", event.currentTarget.value)}
                    />
                  </td>
                  <td className="row-action">
                    <button
                      className="icon-button danger-hover"
                      type="button"
                      disabled={disabled || tasks.length === 1}
                      aria-label={`Remove ${task.name || `task ${index + 1}`}`}
                      title="Remove task"
                      onClick={() => onChange(tasks.filter((candidate) => candidate.id !== task.id))}
                    >
                      <span aria-hidden="true">×</span>
                    </button>
                  </td>
                </tr>
              );
            })}
          </tbody>
        </table>
      </div>
    </div>
  );
}
