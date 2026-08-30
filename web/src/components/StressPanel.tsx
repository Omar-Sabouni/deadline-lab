import type { StudioTask } from "../model";
import { outcomeTone, type ResultView } from "../viewModel";

interface StressPanelProps {
  tasks: StudioTask[];
  result: ResultView | null;
  selectedTaskId: string;
  onSelectedTaskIdChange: (id: string) => void;
  onExecutionTimeChange: (id: string, executionTime: number) => void;
  onRun: () => void;
  dirty: boolean;
}

export function StressPanel({
  tasks,
  result,
  selectedTaskId,
  onSelectedTaskIdChange,
  onExecutionTimeChange,
  onRun,
  dirty,
}: StressPanelProps) {
  const selected = tasks.find((task) => task.id === selectedTaskId) ?? tasks[0];
  if (!selected) return null;
  const headroom = result?.headroom.perTask.find((item) => item.taskName === selected.name);
  const maximumProven = headroom?.maximumProvenExecutionTime ?? null;
  const firstUnproven = headroom?.firstUnprovenExecutionTime ?? null;
  const sliderMaximum = Math.max(
    selected.executionTime + 1,
    firstUnproven ?? 0,
    maximumProven ?? 0,
    Math.min(selected.period * 2, 1_000),
  );

  return (
    <section className="panel stress-panel" aria-labelledby="stress-heading">
      <div className="section-heading">
        <div>
          <p className="eyebrow">Robustness probe</p>
          <h2 id="stress-heading">How much WCET can the proof absorb?</h2>
        </div>
        {result?.headroom.applicable ? (
          <span className="status-pill neutral">Integer proof search</span>
        ) : (
          <span className="status-pill warning">Not available</span>
        )}
      </div>
      <p className="section-note">
        Increase one task’s modeled worst-case execution time while holding the rest constant. This is proof
        headroom—not a hardware measurement.
      </p>
      <div className="stress-layout">
        <div className="stress-controls">
          <label className="field-label" htmlFor="stress-task">Task to stress</label>
          <select
            id="stress-task"
            value={selected.id}
            onChange={(event) => onSelectedTaskIdChange(event.currentTarget.value)}
          >
            {tasks.map((task) => <option key={task.id} value={task.id}>{task.name || "Unnamed task"}</option>)}
          </select>
          <div className="range-label-row">
            <label className="field-label" htmlFor="wcet-stress">Modeled WCET</label>
            <output htmlFor="wcet-stress">C = {selected.executionTime}</output>
          </div>
          <input
            id="wcet-stress"
            className="stress-range"
            type="range"
            min={1}
            max={sliderMaximum}
            step={1}
            value={Math.min(selected.executionTime, sliderMaximum)}
            onChange={(event) => onExecutionTimeChange(selected.id, Number(event.currentTarget.value))}
          />
          <div className="range-scale" aria-hidden="true"><span>1</span><span>{sliderMaximum}</span></div>
          <button className="button primary" type="button" onClick={onRun} disabled={!dirty}>
            Test this budget
          </button>
        </div>
        <div className="headroom-readout">
          <div className="headroom-line" aria-hidden="true">
            <span className="headroom-safe" style={{ width: `${maximumProven == null ? 0 : Math.min(100, (maximumProven / sliderMaximum) * 100)}%` }} />
            {firstUnproven != null && <span className="headroom-marker" style={{ left: `${Math.min(100, (firstUnproven / sliderMaximum) * 100)}%` }} />}
          </div>
          <dl className="headroom-stats">
            <div>
              <dt>Current budget</dt>
              <dd>{selected.executionTime}</dd>
            </div>
            <div>
              <dt>Last proven</dt>
              <dd>{maximumProven ?? "—"}</dd>
            </div>
            <div>
              <dt>First proof loss</dt>
              <dd>{firstUnproven ?? "—"}</dd>
            </div>
          </dl>
          {headroom ? (
            <p className={`boundary-note ${outcomeTone(headroom.boundaryOutcome)}`}>
              Boundary outcome: <strong>{headroom.boundaryOutcome}</strong>
            </p>
          ) : (
            <p className="boundary-note neutral">{result?.headroom.explanation ?? "Run the analysis to calculate proof headroom."}</p>
          )}
          {firstUnproven != null && selected.executionTime !== firstUnproven && (
            <button
              type="button"
              className="text-button"
              onClick={() => onExecutionTimeChange(selected.id, firstUnproven)}
            >
              Jump to first proof loss →
            </button>
          )}
        </div>
      </div>
    </section>
  );
}

