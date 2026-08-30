import { POLICY_META, type StudioPolicy } from "../model";
import {
  formatPercent,
  outcomeTone,
  type ComparisonView,
  type ResultView,
} from "../viewModel";

interface ResultsPanelProps {
  policy: StudioPolicy;
  selected: ResultView | null;
  comparison: Record<StudioPolicy, ComparisonView>;
  running: boolean;
}

function displayNumber(value: number | null, suffix = ""): string {
  return value == null ? "—" : `${value.toLocaleString()}${suffix}`;
}

function ResultSkeleton() {
  return (
    <div className="empty-result" role="status">
      <span className="spinner" aria-hidden="true" />
      <div>
        <strong>Running the C++ analysis engine…</strong>
        <p>Computing proof tests, WCET headroom and a bounded schedule.</p>
      </div>
    </div>
  );
}

function ProofPanel({ result }: { result: ResultView }) {
  const tone = outcomeTone(result.analysis.outcome);
  const limiting = result.analysis.perTask.find((item) => item.schedulable === false);
  const methodLabel = result.analysis.method === "analytical" ? "Analytical" : result.analysis.method;
  return (
    <section className="result-card proof-card" aria-labelledby="proof-heading">
      <div className="result-card-header">
        <div>
          <p className="eyebrow">Question 01 · proof</p>
          <h3 id="proof-heading">Can every job meet its deadline?</h3>
        </div>
        <span className={`status-pill ${tone}`} data-testid="proof-outcome">
          <span className="status-dot" aria-hidden="true" />
          {result.analysis.outcome}
        </span>
      </div>
      <p className="result-explanation">{result.analysis.explanation}</p>
      <dl className="metric-grid compact-metrics">
        <div className="metric-card">
          <dt>Total utilization</dt>
          <dd>{formatPercent(result.analysis.utilization)}</dd>
        </div>
        <div className="metric-card">
          <dt>Proof method</dt>
          <dd>{methodLabel}</dd>
        </div>
        <div className="metric-card">
          <dt>Limiting task</dt>
          <dd>{limiting?.taskName ?? "None"}</dd>
        </div>
      </dl>
      {(result.analysis.rmTest || result.analysis.edfTest) && (
        <div className="proof-tests" aria-label="Sufficient tests">
          {[result.analysis.rmTest, result.analysis.edfTest]
            .filter((test): test is NonNullable<typeof test> => test != null)
            .map((test, index) => (
              <div key={index} className="proof-test">
                <span className={`mini-status ${outcomeTone(test.outcome)}`}>{test.outcome}</span>
                <p>{test.explanation}</p>
              </div>
            ))}
        </div>
      )}
      {result.analysis.perTask.length > 0 && (
        <details className="detail-disclosure">
          <summary>Per-task analytical evidence</summary>
          <div className="table-scroll">
            <table className="result-table">
              <thead>
                <tr>
                  <th scope="col">Task</th>
                  <th scope="col">Response bound</th>
                  <th scope="col">Deadline</th>
                  <th scope="col">Slack</th>
                  <th scope="col">Status</th>
                </tr>
              </thead>
              <tbody>
                {result.analysis.perTask.map((task) => (
                  <tr key={task.taskName}>
                    <th scope="row"><code>{task.taskName}</code></th>
                    <td>{displayNumber(task.responseTime)}</td>
                    <td>{displayNumber(task.deadline)}</td>
                    <td>
                      {task.responseTime != null && task.deadline != null
                        ? displayNumber(task.deadline - task.responseTime)
                        : "—"}
                    </td>
                    <td><span className={`mini-status ${outcomeTone(task.status)}`}>{task.status}</span></td>
                  </tr>
                ))}
              </tbody>
            </table>
          </div>
        </details>
      )}
    </section>
  );
}

function SimulationPanel({ result }: { result: ResultView }) {
  const misses = result.simulation.deadlineMisses;
  const maximumLateness = result.simulation.maximumLateness;
  return (
    <section className="result-card simulation-card" aria-labelledby="simulation-heading">
      <div className="result-card-header">
        <div>
          <p className="eyebrow">Question 02 · observation</p>
          <h3 id="simulation-heading">What happens inside this horizon?</h3>
        </div>
        <span className={`status-pill ${misses > 0 ? "bad" : "good"}`}>
          <span className="status-dot" aria-hidden="true" />
          {misses > 0 ? "Miss observed" : "No miss observed"}
        </span>
      </div>
      <p className="result-explanation">
        This is a bounded deterministic simulation through t={result.simulation.horizon.toLocaleString()}.
        A clean run is evidence, not a schedulability proof.
      </p>
      <dl className="metric-grid compact-metrics">
        <div className={`metric-card ${misses > 0 ? "metric-danger" : ""}`}>
          <dt>Deadline misses</dt>
          <dd data-testid="miss-count">{misses.toLocaleString()}</dd>
        </div>
        <div className="metric-card">
          <dt>Preemptions</dt>
          <dd>{result.simulation.preemptions.toLocaleString()}</dd>
        </div>
        <div className="metric-card">
          <dt>Context switches</dt>
          <dd>{result.simulation.contextSwitches.toLocaleString()}</dd>
        </div>
        <div className="metric-card">
          <dt>Maximum lateness</dt>
          <dd>{displayNumber(maximumLateness)}</dd>
        </div>
      </dl>
      <div className="run-footnote">
        <span>{result.simulation.terminationReason}</span>
        <span>{result.simulation.slices.length.toLocaleString()} execution slices</span>
        {result.simulation.pendingJobs > 0 && (
          <span className="warning-text">{result.simulation.pendingJobs} pending jobs at horizon</span>
        )}
        {result.simulation.truncated && <span className="warning-text">Trace output truncated</span>}
      </div>
    </section>
  );
}

function ComparisonTable({ comparison }: { comparison: Record<StudioPolicy, ComparisonView> }) {
  const policies: StudioPolicy[] = ["rm", "edf", "fp", "fcfs"];
  return (
    <section className="panel comparison-panel" aria-labelledby="comparison-heading">
      <div className="section-heading">
        <div>
          <p className="eyebrow">Policy laboratory</p>
          <h2 id="comparison-heading">Same workload. Four scheduling decisions.</h2>
        </div>
        <p className="section-note comparison-note">Proof and observation remain intentionally separate.</p>
      </div>
      <div className="table-scroll">
        <table className="comparison-table">
          <thead>
            <tr>
              <th scope="col">Policy</th>
              <th scope="col">Analytical outcome</th>
              <th scope="col">Observed misses</th>
              <th scope="col">Preemptions</th>
              <th scope="col">Switches</th>
              <th scope="col">Max lateness</th>
            </tr>
          </thead>
          <tbody>
            {policies.map((policy) => {
              const item = comparison[policy];
              const result = item.result;
              return (
                <tr key={policy}>
                  <th scope="row">
                    <span className="policy-code">{POLICY_META[policy].short}</span>
                    <span>{POLICY_META[policy].label}</span>
                  </th>
                  {item.status === "running" ? (
                    <td colSpan={5}><span className="inline-loading">Computing…</span></td>
                  ) : !result ? (
                    <td colSpan={5} className="muted-cell">{item.error ?? "Not run"}</td>
                  ) : (
                    <>
                      <td><span className={`mini-status ${outcomeTone(result.analysis.outcome)}`}>{result.analysis.outcome}</span></td>
                      <td className={result.simulation.deadlineMisses > 0 ? "danger-number" : "good-number"}>{result.simulation.deadlineMisses}</td>
                      <td>{result.simulation.preemptions}</td>
                      <td>{result.simulation.contextSwitches}</td>
                      <td>{displayNumber(result.simulation.maximumLateness)}</td>
                    </>
                  )}
                </tr>
              );
            })}
          </tbody>
        </table>
      </div>
    </section>
  );
}

export function ResultsPanel({ policy, selected, comparison, running }: ResultsPanelProps) {
  return (
    <>
      <div className="results-heading">
        <div>
          <p className="eyebrow">Current policy · {POLICY_META[policy].short}</p>
          <h2>Two kinds of evidence</h2>
        </div>
        <p>Proof covers the model. Simulation makes its behavior inspectable.</p>
      </div>
      {running && !selected ? (
        <ResultSkeleton />
      ) : selected ? (
        <div className="result-card-grid">
          <ProofPanel result={selected} />
          <SimulationPanel result={selected} />
        </div>
      ) : (
        <div className="empty-result">
          <div>
            <strong>No result yet.</strong>
            <p>Resolve the input problem, then run the engine again.</p>
          </div>
        </div>
      )}
      <ComparisonTable comparison={comparison} />
    </>
  );
}

