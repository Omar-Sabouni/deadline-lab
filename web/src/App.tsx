import {
  useCallback,
  useEffect,
  useMemo,
  useRef,
  useState,
  type ChangeEvent,
} from "react";

import {
  createDeadlineLabClient,
  DeadlineLabClientError,
  type DeadlineLabClient,
  type RunRequest,
} from "./engine/client";
import { PolicyPicker } from "./components/PolicyPicker";
import { PriorityInversion } from "./components/PriorityInversion";
import { ResultsPanel } from "./components/ResultsPanel";
import { StressPanel } from "./components/StressPanel";
import { TaskEditor } from "./components/TaskEditor";
import { Timeline } from "./components/Timeline";
import {
  POLICY_META,
  PRESETS,
  cloneTasks,
  materializePreset,
  type ScenarioState,
  type StudioPolicy,
  type StudioTask,
} from "./model";
import {
  decodeScenario,
  downloadText,
  encodeScenario,
  parseScenarioJson,
  parseTaskCsv,
  scenarioDigest,
  validateTasks,
} from "./scenario";
import { normalizeResult, type ComparisonView, type ResultView } from "./viewModel";

const policyOrder: StudioPolicy[] = ["rm", "edf", "fp", "fcfs"];
const baselinePreset = PRESETS[0]!;

interface InitialStudioState {
  title: string;
  tasks: StudioTask[];
  policy: StudioPolicy;
  horizon: number;
  source: string;
  warning: string | null;
}

function initialStudioState(): InitialStudioState {
  const fallback: InitialStudioState = {
    title: baselinePreset.label,
    tasks: materializePreset(baselinePreset),
    policy: baselinePreset.policy,
    horizon: baselinePreset.horizon,
    source: "Built-in robotics preset",
    warning: null,
  };
  const encoded = new URLSearchParams(window.location.search).get("s");
  if (!encoded) return fallback;
  try {
    const scenario = decodeScenario(encoded);
    return {
      title: scenario.title,
      tasks: scenario.tasks,
      policy: scenario.policy,
      horizon: scenario.horizon,
      source: "Versioned share link",
      warning: null,
    };
  } catch (error) {
    return {
      ...fallback,
      warning: error instanceof Error
        ? `${error.message} The robotics baseline was restored.`
        : "The shared scenario was invalid. The robotics baseline was restored.",
    };
  }
}

function blankComparison(status: ComparisonView["status"] = "ready"): Record<StudioPolicy, ComparisonView> {
  return {
    rm: { policy: "rm", status, result: null },
    edf: { policy: "edf", status, result: null },
    fp: { policy: "fp", status, result: null },
    fcfs: { policy: "fcfs", status, result: null },
  };
}

function cleanCsvCell(value: string | number): string {
  let text = String(value);
  if (/^[=+\-@\t\r]/.test(text)) text = `'${text}`;
  return `"${text.replace(/"/g, '""')}"`;
}

function scenarioObject(
  title: string,
  tasks: StudioTask[],
  policy: StudioPolicy,
  horizon: number,
): ScenarioState {
  return {
    version: 1,
    title,
    tasks: tasks.map((task) => ({ ...task })),
    policy,
    horizon,
  };
}

function errorDescription(error: unknown): { title: string; detail: string } {
  if (error instanceof DeadlineLabClientError) {
    switch (error.code) {
      case "MODULE_LOAD_ERROR":
        return {
          title: "The WebAssembly engine could not load",
          detail: "Check that the Studio build includes web/dist/wasm/deadlinelab.js and .wasm, then reload.",
        };
      case "TIMEOUT":
        return { title: "The engine exceeded its time limit", detail: "Reduce the horizon or task count and run again." };
      case "OUTPUT_LIMIT":
        return { title: "The trace exceeded the browser limit", detail: "Reduce the simulation horizon and run again." };
      case "VALIDATION_ERROR":
        return { title: "The task model is not valid", detail: error.message };
      default:
        return { title: "The analysis engine stopped", detail: error.message };
    }
  }
  return {
    title: "The analysis could not finish",
    detail: error instanceof Error ? error.message : "An unexpected browser error occurred.",
  };
}

function App() {
  const initial = useMemo(initialStudioState, []);
  const [title, setTitle] = useState(initial.title);
  const [tasks, setTasks] = useState(initial.tasks);
  const [policy, setPolicy] = useState<StudioPolicy>(initial.policy);
  const [horizon, setHorizon] = useState(initial.horizon);
  const [source, setSource] = useState(initial.source);
  const [comparison, setComparison] = useState<Record<StudioPolicy, ComparisonView>>(blankComparison);
  const [isRunning, setIsRunning] = useState(false);
  const [dirty, setDirty] = useState(false);
  const [error, setError] = useState<{ title: string; detail: string } | null>(null);
  const [notice, setNotice] = useState<string | null>(initial.warning);
  const [lastRuntime, setLastRuntime] = useState<number | null>(null);
  const [scenarioHash, setScenarioHash] = useState("calculating…");
  const [selectedStressTaskId, setSelectedStressTaskId] = useState(
    initial.tasks.find((task) => task.name === "control_loop")?.id ?? initial.tasks[0]?.id ?? "",
  );
  const [showDiagnostics, setShowDiagnostics] = useState(false);
  const engineRef = useRef<DeadlineLabClient | null>(null);
  const runTokenRef = useRef(0);
  const importRef = useRef<HTMLInputElement>(null);

  const selectedResult = comparison[policy].result;
  const taskProblems = useMemo(() => validateTasks(tasks, policy), [tasks, policy]);
  const fpProblems = useMemo(() => validateTasks(tasks, "fp"), [tasks]);
  const horizonValid = Number.isSafeInteger(horizon) && horizon >= 1 && horizon <= 100_000;
  const currentScenario = useMemo(
    () => scenarioObject(title, tasks, policy, horizon),
    [horizon, policy, tasks, title],
  );

  useEffect(() => {
    let cancelled = false;
    scenarioDigest(currentScenario).then((digest) => {
      if (!cancelled) setScenarioHash(digest);
    });
    return () => {
      cancelled = true;
    };
  }, [currentScenario]);

  const executeScenario = useCallback(
    async (
      nextTasks: StudioTask[],
      nextPolicy: StudioPolicy,
      nextHorizon: number,
      explicitClient?: DeadlineLabClient,
    ): Promise<void> => {
      const client = explicitClient ?? engineRef.current;
      if (!client) {
        setError({ title: "The engine is still starting", detail: "Wait a moment, then run the analysis again." });
        return;
      }
      const problems = validateTasks(nextTasks);
      if (!Number.isSafeInteger(nextHorizon) || nextHorizon < 1 || nextHorizon > 100_000) {
        problems.push("Simulation horizon must be a whole number from 1 to 100,000.");
      }
      if (problems.length) {
        setError({ title: "Fix the task model before running", detail: problems[0]! });
        return;
      }

      const token = ++runTokenRef.current;
      const start = performance.now();
      setIsRunning(true);
      setDirty(false);
      setError(null);
      setNotice(null);
      setComparison(blankComparison("running"));

      let firstFailure: { title: string; detail: string } | null = null;
      for (const candidatePolicy of policyOrder) {
        if (token !== runTokenRef.current) return;
        const policyValidation = validateTasks(nextTasks, candidatePolicy);
        if (policyValidation.length) {
          setComparison((previous) => ({
            ...previous,
            [candidatePolicy]: {
              policy: candidatePolicy,
              status: "error",
              result: null,
              error: policyValidation[0],
            },
          }));
          continue;
        }

        const request: RunRequest = {
          tasks: nextTasks.map(({ id: _id, ...task }) => task),
          policy: candidatePolicy,
          horizon: nextHorizon,
          includeEvents: true,
        };
        try {
          const runResult = await client.run(request, { timeoutMs: 15_000 });
          if (token !== runTokenRef.current) return;
          setComparison((previous) => ({
            ...previous,
            [candidatePolicy]: {
              policy: candidatePolicy,
              status: "ready",
              result: normalizeResult(runResult),
            },
          }));
        } catch (runError) {
          if (token !== runTokenRef.current) return;
          if (runError instanceof DeadlineLabClientError && (runError.code === "STALE_REQUEST" || runError.code === "ABORTED")) {
            return;
          }
          const description = errorDescription(runError);
          firstFailure ??= description;
          setComparison((previous) => ({
            ...previous,
            [candidatePolicy]: {
              policy: candidatePolicy,
              status: "error",
              result: null,
              error: description.title,
            },
          }));
        }
      }

      if (token === runTokenRef.current) {
        setLastRuntime(performance.now() - start);
        setIsRunning(false);
        if (firstFailure) setError(firstFailure);
      }
    },
    [],
  );

  useEffect(() => {
    const client = createDeadlineLabClient({
      moduleUrl: new URL("wasm/deadlinelab.js", document.baseURI).href,
    });
    engineRef.current = client;
    void executeScenario(initial.tasks, initial.policy, initial.horizon, client);
    return () => {
      runTokenRef.current += 1;
      client.dispose();
      if (engineRef.current === client) engineRef.current = null;
    };
    // The initial scenario is intentionally run once for each mounted Studio instance.
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [executeScenario]);

  const runCurrent = (): void => {
    void executeScenario(tasks, policy, horizon);
  };

  const applyScenario = (
    nextTitle: string,
    nextTasks: StudioTask[],
    nextPolicy: StudioPolicy,
    nextHorizon: number,
    nextSource: string,
    run = true,
  ): void => {
    setTitle(nextTitle);
    setTasks(nextTasks);
    setPolicy(nextPolicy);
    setHorizon(nextHorizon);
    setSource(nextSource);
    setSelectedStressTaskId(
      nextTasks.find((task) => task.name === "control_loop")?.id ?? nextTasks[0]?.id ?? "",
    );
    setDirty(!run);
    setError(null);
    if (run) void executeScenario(nextTasks, nextPolicy, nextHorizon);
  };

  const loadPreset = (presetId: string): void => {
    const preset = PRESETS.find((candidate) => candidate.id === presetId) ?? baselinePreset;
    applyScenario(
      preset.label,
      materializePreset(preset),
      preset.policy,
      preset.horizon,
      `Built-in ${preset.shortLabel} preset`,
    );
  };

  const runGuidedStep = (executionTime: number, nextPolicy: StudioPolicy): void => {
    const nextTasks = materializePreset(baselinePreset).map((task) =>
      task.name === "control_loop" ? { ...task, executionTime } : task,
    );
    applyScenario(
      `Robotics control stack · control_loop C=${executionTime}`,
      nextTasks,
      nextPolicy,
      200,
      `Guided robotics step C=${executionTime}`,
    );
    window.setTimeout(() => document.getElementById("evidence")?.scrollIntoView({ behavior: "smooth", block: "start" }), 80);
  };

  const updateTasks = (nextTasks: StudioTask[]): void => {
    setTasks(nextTasks);
    setTitle("Custom task set");
    setSource("Edited in Studio");
    setDirty(true);
    setNotice(null);
    if (!nextTasks.some((task) => task.id === selectedStressTaskId)) {
      setSelectedStressTaskId(nextTasks[0]?.id ?? "");
    }
  };

  const updateStressExecution = (id: string, executionTime: number): void => {
    updateTasks(tasks.map((task) => (task.id === id ? { ...task, executionTime } : task)));
  };

  const handleImport = async (event: ChangeEvent<HTMLInputElement>): Promise<void> => {
    const file = event.currentTarget.files?.[0];
    event.currentTarget.value = "";
    if (!file) return;
    try {
      const contents = await file.text();
      if (file.name.toLowerCase().endsWith(".json")) {
        const scenario = parseScenarioJson(contents);
        applyScenario(scenario.title, scenario.tasks, scenario.policy, scenario.horizon, `Imported ${file.name}`);
      } else {
        const importedTasks = parseTaskCsv(contents);
        applyScenario(file.name.replace(/\.csv$/i, ""), importedTasks, policy, horizon, `Imported ${file.name}`);
      }
      setNotice(`${file.name} imported and validated.`);
    } catch (importError) {
      setError({
        title: "The scenario could not be imported",
        detail: importError instanceof Error ? importError.message : "The selected file is invalid.",
      });
    }
  };

  const exportReport = (): void => {
    if (!selectedResult) return;
    const reportJson = (selectedResult.raw as { reportJson?: unknown })?.reportJson;
    if (typeof reportJson !== "string") {
      setError({
        title: "Canonical report export is unavailable",
        detail: "This engine build did not include the shared native schema-v2 serializer. Rebuild the WebAssembly target and retry.",
      });
      return;
    }
    try {
      const parsed = JSON.parse(reportJson) as { schema_version?: unknown };
      if (parsed.schema_version !== 2) throw new Error("Expected report schema version 2.");
    } catch (reportError) {
      setError({
        title: "The engine returned an invalid report",
        detail: reportError instanceof Error ? reportError.message : "Canonical report JSON could not be validated.",
      });
      return;
    }
    downloadText("deadline-lab-report.json", reportJson.endsWith("\n") ? reportJson : `${reportJson}\n`, "application/json");
    setNotice("Schema-v2 JSON evidence downloaded.");
  };

  const exportTrace = (): void => {
    if (!selectedResult) return;
    const rows = [
      ["time", "event", "task", "job", "detail"],
      ...selectedResult.simulation.events.map((event) => [
        event.time,
        event.type,
        event.taskName,
        event.jobNumber,
        event.detail,
      ]),
    ];
    downloadText(
      "deadline-lab-trace.csv",
      `${rows.map((row) => row.map(cleanCsvCell).join(",")).join("\n")}\n`,
      "text/csv;charset=utf-8",
    );
    setNotice("Spreadsheet-safe event trace downloaded.");
  };

  const exportTimeline = (): void => {
    const svg = document.querySelector<SVGSVGElement>('[data-testid="timeline"] svg');
    if (!svg) {
      setError({ title: "Timeline export is unavailable", detail: "Run a valid scenario before exporting the timeline." });
      return;
    }
    const copy = svg.cloneNode(true) as SVGSVGElement;
    copy.setAttribute("xmlns", "http://www.w3.org/2000/svg");
    downloadText("deadline-lab-timeline.svg", new XMLSerializer().serializeToString(copy), "image/svg+xml");
    setNotice("Standalone SVG timeline downloaded.");
  };

  const shareScenario = async (): Promise<void> => {
    try {
      const encoded = encodeScenario(currentScenario);
      const url = new URL(window.location.href);
      url.searchParams.set("s", encoded);
      window.history.replaceState(null, "", url);
      try {
        await navigator.clipboard.writeText(url.href);
        setNotice("Versioned scenario link copied to the clipboard.");
      } catch {
        setNotice("Share link is ready in the address bar. Copy it from there.");
      }
    } catch (shareError) {
      setError({
        title: "A share link could not be created",
        detail: shareError instanceof Error ? shareError.message : "The scenario could not be encoded.",
      });
    }
  };

  const statusText = isRunning
    ? "Analysis in progress"
    : error
      ? error.title
      : dirty
        ? "Inputs changed; results are stale"
        : "Analysis complete";

  const inversionResult = selectedResult?.priorityInversion;
  const buildCommit = import.meta.env.VITE_BUILD_COMMIT || "local build";

  return (
    <div className="app-shell">
      <a className="skip-link" href="#studio-workspace">Skip to task model</a>
      <header className="topbar">
        <a className="brand" href="#top" aria-label="DeadlineLab Studio home">
          <img src={`${import.meta.env.BASE_URL}mark.svg`} alt="" width="28" height="28" />
          <span>DeadlineLab <strong>Studio</strong></span>
        </a>
        <nav aria-label="Page sections">
          <a href="#studio-workspace">Model</a>
          <a href="#evidence">Evidence</a>
          <a href="#timeline-section">Timeline</a>
        </nav>
        <div className="engine-state" data-testid="studio-status" aria-live="polite">
          <span className={isRunning ? "pulse-dot" : error ? "error-dot" : "ready-dot"} aria-hidden="true" />
          {statusText}
        </div>
      </header>

      <main id="top">
        <section className="hero" aria-labelledby="page-title">
          <div className="hero-copy">
            <p className="eyebrow">Interactive real-time timing assurance</p>
            <h1 id="page-title">DeadlineLab Studio</h1>
            <p className="hero-thesis">Prove the schedule. Stress the assumptions. See the miss.</p>
            <p className="hero-detail">
              Edit a modeled control workload and run the same C++20 engine in your browser. Analytical
              guarantees stay separate from bounded simulation evidence—because “it worked once” is not a proof.
            </p>
            <div className="hero-actions">
              <button className="button primary" type="button" onClick={() => runGuidedStep(2, "rm")}>Run the guided case</button>
              <a className="button secondary" href="#studio-workspace">Build a task set</a>
            </div>
            <div className="trust-strip" aria-label="Project capabilities">
              <span><strong>C++20</strong> engine</span>
              <span><strong>WebAssembly</strong> worker</span>
              <span><strong>Deterministic</strong> reports</span>
            </div>
          </div>
          <aside className="hero-demo" aria-labelledby="guided-heading">
            <div className="hero-demo-header">
              <div>
                <p className="eyebrow">60-second guided failure</p>
                <h2 id="guided-heading">One task. Three turning points.</h2>
              </div>
              <span className="synthetic-label">Synthetic workload</span>
            </div>
            <ol className="guided-steps">
              <li>
                <button type="button" onClick={() => runGuidedStep(2, "rm")}>
                  <span className="step-number">01</span>
                  <span><strong>Establish the proof</strong><small>control_loop C=2 · RM · zero observed misses</small></span>
                  <span className="step-action">Run</span>
                </button>
              </li>
              <li>
                <button type="button" onClick={() => runGuidedStep(12, "fcfs")}>
                  <span className="step-number">02</span>
                  <span><strong>Expose policy risk</strong><small>control_loop C=12 · FCFS · two bounded misses</small></span>
                  <span className="step-action">Stress</span>
                </button>
              </li>
              <li>
                <button type="button" onClick={() => runGuidedStep(16, "rm")}>
                  <span className="step-number">03</span>
                  <span><strong>Cross the proof boundary</strong><small>control_loop C=16 · RM · proof lost + three misses</small></span>
                  <span className="step-action">Break</span>
                </button>
              </li>
            </ol>
          </aside>
        </section>

        <div className="scope-banner" role="note">
          <span aria-hidden="true">◇</span>
          <p><strong>Model, not measurement.</strong> All included workloads and execution times are synthetic and illustrative. Results are not hardware validation or safety certification.</p>
        </div>

        <section id="studio-workspace" className="workspace-grid" aria-labelledby="workspace-heading">
          <div className="panel editor-panel">
            <div className="workspace-toolbar">
              <div>
                <p className="eyebrow">Scenario builder</p>
                <h2 id="workspace-heading">Describe the workload</h2>
              </div>
              <div className="toolbar-actions">
                <label className="compact-field" htmlFor="preset-select">
                  <span>Preset</span>
                  <select id="preset-select" value={PRESETS.some((preset) => preset.label === title) ? PRESETS.find((preset) => preset.label === title)?.id : "custom"} onChange={(event) => loadPreset(event.currentTarget.value)}>
                    <option value="custom" disabled>Custom scenario</option>
                    {PRESETS.map((preset) => <option key={preset.id} value={preset.id}>{preset.shortLabel}</option>)}
                  </select>
                </label>
                <button className="button quiet small" type="button" onClick={() => importRef.current?.click()}>Import</button>
                <input ref={importRef} className="visually-hidden-input" type="file" aria-label="Import scenario file" accept=".csv,.json,text/csv,application/json" onChange={(event) => void handleImport(event)} />
              </div>
            </div>
            <TaskEditor tasks={tasks} policy={policy} disabled={isRunning} onChange={updateTasks} />
          </div>

          <aside className="panel run-panel" aria-labelledby="run-heading">
            <div>
              <p className="eyebrow">Engine controls</p>
              <h2 id="run-heading">Choose the decision rule</h2>
            </div>
            <PolicyPicker
              value={policy}
              disabled={isRunning}
              fpAvailable={fpProblems.length === 0}
              onChange={(nextPolicy) => {
                setPolicy(nextPolicy);
                setDirty(comparison[nextPolicy].result == null);
                setError(null);
              }}
            />
            <label className="field horizon-field" htmlFor="horizon-input">
              <span className="field-label">Simulation horizon</span>
              <span className="number-with-unit">
                <input
                  id="horizon-input"
                  type="number"
                  inputMode="numeric"
                  min={1}
                  max={100_000}
                  value={Number.isNaN(horizon) ? "" : horizon}
                  disabled={isRunning}
                  aria-invalid={!horizonValid}
                  onChange={(event) => {
                    setHorizon(event.currentTarget.value === "" ? Number.NaN : Number(event.currentTarget.value));
                    setDirty(true);
                  }}
                />
                <span>units</span>
              </span>
            </label>
            {taskProblems.length > 0 && (
              <div className="validation-summary" role="alert">
                <strong>Check the model</strong>
                <ul>{taskProblems.slice(0, 3).map((problem) => <li key={problem}>{problem}</li>)}</ul>
              </div>
            )}
            <button
              className="button primary run-button"
              type="button"
              data-testid="run-analysis"
              disabled={isRunning || taskProblems.length > 0 || !horizonValid}
              onClick={runCurrent}
            >
              {isRunning ? <><span className="spinner light" aria-hidden="true" /> Running C++ engine…</> : dirty ? "Run updated model" : "Run analysis"}
            </button>
            <p className="run-limit">Up to 32 tasks · 100,000 time units · 15 s browser limit</p>
            <dl className="mini-diagnostics">
              <div><dt>Input</dt><dd>{tasks.length} tasks</dd></div>
              <div><dt>Engine</dt><dd>{selectedResult?.engineVersion ?? "starting"}</dd></div>
              <div><dt>Scenario</dt><dd><code>{scenarioHash}</code></dd></div>
            </dl>
          </aside>
        </section>

        {(error || notice || dirty) && (
          <div className={`feedback-banner ${error ? "error" : dirty ? "warning" : "success"}`} role={error ? "alert" : "status"}>
            <span className="feedback-icon" aria-hidden="true">{error ? "!" : dirty ? "↻" : "✓"}</span>
            <div>
              <strong>{error?.title ?? (dirty ? "Inputs changed" : "Ready")}</strong>
              <p>{error?.detail ?? (dirty ? "The evidence below describes the previous run. Run the updated model to refresh it." : notice)}</p>
            </div>
            <button className="icon-button" type="button" aria-label="Dismiss message" onClick={() => { setError(null); setNotice(null); }}>×</button>
          </div>
        )}

        <section id="evidence" className={`evidence-section ${dirty ? "stale-results" : ""}`} aria-labelledby="evidence-heading" aria-busy={isRunning}>
          <h2 id="evidence-heading" className="sr-only">Scheduling evidence</h2>
          <ResultsPanel policy={policy} selected={selectedResult} comparison={comparison} running={isRunning} />
        </section>

        <StressPanel
          tasks={tasks}
          result={selectedResult}
          selectedTaskId={selectedStressTaskId}
          onSelectedTaskIdChange={setSelectedStressTaskId}
          onExecutionTimeChange={updateStressExecution}
          onRun={runCurrent}
          dirty={dirty && !isRunning && taskProblems.length === 0 && horizonValid}
        />

        <section id="timeline-section" className="panel timeline-panel" aria-label="Schedule timeline evidence">
          <Timeline
            slices={selectedResult?.simulation.slices ?? []}
            events={selectedResult?.simulation.events ?? []}
            horizon={selectedResult?.simulation.horizon ?? horizon}
            tasks={tasks.map((task) => task.name)}
          />
        </section>

        <PriorityInversion
          withoutInheritance={inversionResult?.withoutInheritance}
          withInheritance={inversionResult?.withInheritance}
        />

        <section className="panel evidence-export" aria-labelledby="export-heading">
          <div>
            <p className="eyebrow">Portable evidence</p>
            <h2 id="export-heading">Take the result with you.</h2>
            <p>Reports include the task model, analytical outcome, bounded simulation and synthetic-data label. No local filesystem paths are included.</p>
          </div>
          <div className="export-actions">
            <button className="button primary" type="button" data-testid="export-json" disabled={!selectedResult} onClick={exportReport}>Export JSON report</button>
            <button className="button secondary" type="button" disabled={!selectedResult} onClick={exportTrace}>Trace CSV</button>
            <button className="button secondary" type="button" disabled={!selectedResult} onClick={exportTimeline}>Timeline SVG</button>
            <button className="button secondary" type="button" data-testid="share-scenario" onClick={() => void shareScenario()}>Share scenario</button>
          </div>
        </section>

        <section className="diagnostics-section">
          <button
            className="diagnostics-toggle"
            type="button"
            aria-expanded={showDiagnostics}
            aria-controls="diagnostics-drawer"
            onClick={() => setShowDiagnostics((current) => !current)}
          >
            <span><span aria-hidden="true">⌁</span> Run diagnostics</span>
            <span aria-hidden="true">{showDiagnostics ? "−" : "+"}</span>
          </button>
          {showDiagnostics && (
            <div id="diagnostics-drawer" className="diagnostics-drawer">
              <dl>
                <div><dt>Engine version</dt><dd>{selectedResult?.engineVersion ?? "Unavailable"}</dd></div>
                <div><dt>Report schema</dt><dd>{selectedResult?.schemaVersion ?? "2"}</dd></div>
                <div><dt>Build commit</dt><dd><code>{buildCommit}</code></dd></div>
                <div><dt>Scenario digest</dt><dd><code>{scenarioHash}</code></dd></div>
                <div><dt>Input provenance</dt><dd>{source}</dd></div>
                <div><dt>Run duration</dt><dd>{lastRuntime == null ? "—" : `${lastRuntime.toFixed(1)} ms (four-policy comparison)`}</dd></div>
                <div><dt>Trace records</dt><dd>{selectedResult ? selectedResult.simulation.events.length + selectedResult.simulation.slices.length : 0}</dd></div>
                <div><dt>Termination</dt><dd>{selectedResult?.simulation.terminationReason ?? "—"}</dd></div>
              </dl>
            </div>
          )}
        </section>
      </main>

      <footer>
        <div><strong>DeadlineLab Studio</strong><span>C++ timing assurance, made inspectable.</span></div>
        <p>Synthetic workloads · Deterministic analysis · No hardware-validation claim</p>
      </footer>
    </div>
  );
}

export default App;
