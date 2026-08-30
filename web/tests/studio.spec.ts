import { readFile, writeFile } from "node:fs/promises";
import { fileURLToPath } from "node:url";
import { resolve } from "node:path";
import { spawnSync } from "node:child_process";

import AxeBuilder from "@axe-core/playwright";
import { expect, test, type Download, type Page } from "@playwright/test";

type JsonRecord = Record<string, unknown>;

function asRecord(value: unknown): JsonRecord {
  expect(value).not.toBeNull();
  expect(typeof value).toBe("object");
  return value as JsonRecord;
}

function normalizeParityNumbers(value: unknown): unknown {
  if (typeof value === "number" && !Number.isInteger(value)) {
    return Number(value.toPrecision(15));
  }
  if (Array.isArray(value)) {
    return value.map(normalizeParityNumbers);
  }
  if (value !== null && typeof value === "object") {
    return Object.fromEntries(
      Object.entries(value as JsonRecord).map(([key, item]) => [
        key,
        normalizeParityNumbers(item),
      ]),
    );
  }
  return value;
}

function parityProjection(report: JsonRecord) {
  const input = asRecord(report.input);
  const analysis = asRecord(report.analysis);
  const simulation = asRecord(report.simulation);

  return {
    schemaVersion: report.schema_version,
    engineVersion: report.engine_version,
    policy: report.policy,
    tasks: input.tasks,
    analyticalOutcome: analysis.outcome,
    utilizationTest: analysis.utilization_test,
    responseTimes: analysis.response_time_analysis,
    wcetHeadroom: analysis.wcet_headroom,
    simulation: {
      horizon: simulation.horizon,
      simulatedUntil: simulation.simulated_until,
      terminationReason: simulation.termination_reason,
      truncated: simulation.truncated,
      cpuUtilization: simulation.cpu_utilization,
      preemptions: simulation.preemptions,
      contextSwitches: simulation.context_switches,
      deadlineMisses: simulation.deadline_misses,
      maximumLateness: simulation.maximum_lateness,
      pendingJobs: simulation.pending_jobs,
      oldestPendingAge: simulation.oldest_pending_age,
      maximumPendingTardiness: simulation.maximum_pending_tardiness,
      tasks: simulation.tasks,
    },
  };
}

async function parseDownload(download: Download): Promise<JsonRecord> {
  const downloadPath = await download.path();
  expect(downloadPath).not.toBeNull();
  return asRecord(JSON.parse(await readFile(downloadPath!, "utf8")));
}

async function downloadReport(page: Page): Promise<JsonRecord> {
  const downloadPromise = page.waitForEvent("download");
  await page.getByTestId("export-json").click();
  return parseDownload(await downloadPromise);
}

async function openStudio(page: Page) {
  await page.emulateMedia({ reducedMotion: "reduce" });
  await page.goto("/");
  await expect(
    page.getByRole("heading", { name: /DeadlineLab Studio/i }),
  ).toBeVisible();
  await expect(page.getByTestId("studio-status")).toContainText(
    "Analysis complete",
    { timeout: 30_000 },
  );
  await expect(page.getByTestId("proof-outcome")).toBeVisible();
}

async function runWith(
  page: Page,
  policy: "rm" | "edf" | "fp" | "fcfs",
  controlLoopExecution: number,
) {
  await page.getByTestId("policy-select").selectOption(policy);

  const executionInput = page.getByTestId("task-execution-control_loop");
  await executionInput.fill(String(controlLoopExecution));
  await executionInput.blur();

  await page.getByTestId("run-analysis").click();
}

test.describe("DeadlineLab Studio", () => {
  test("opens with a proven baseline and an accessible execution timeline", async ({
    page,
  }) => {
    await openStudio(page);

    await expect(page.getByTestId("proof-outcome")).toContainText(
      /schedulable/i,
    );
    await expect(page.getByTestId("miss-count")).toContainText(/\b0\b/);
    await expect(page.getByTestId("timeline")).toBeVisible();

    const timeline = page.getByRole("group", { name: "Execution timeline" });
    await expect(timeline).toBeVisible();

    const semanticTimeline = page.getByRole("table", {
      name: "Timeline events",
    });
    await expect(semanticTimeline).toBeVisible();
    expect(await semanticTimeline.locator("tbody tr").count()).toBeGreaterThan(0);
    await expect(
      semanticTimeline.getByRole("cell", { name: "Execution", exact: true }).first(),
    ).toBeVisible();

    const accessibilityScan = await new AxeBuilder({ page })
      .withTags(["wcag2a", "wcag2aa"])
      .analyze();
    const severeViolations = accessibilityScan.violations
      .filter(({ impact }) => impact === "serious" || impact === "critical")
      .map(
        ({ id, help, nodes }) =>
          `${id}: ${help} (${nodes.length} affected node${nodes.length === 1 ? "" : "s"})`,
      );

    expect(severeViolations).toEqual([]);
  });

  test("reproduces the guided FCFS and RM deadline failures", async ({ page }) => {
    await openStudio(page);

    await runWith(page, "fcfs", 12);
    await expect(page.getByTestId("miss-count")).toContainText(/\b2\b/);

    await runWith(page, "rm", 16);
    await expect(page.getByTestId("miss-count")).toContainText(/\b3\b/);
    await expect(page.getByTestId("proof-outcome")).toContainText(
      /inconclusive|proof lost|unschedulable/i,
    );
  });

  test("exports the current evidence as a schema-v2 JSON report", async ({
    page,
  }) => {
    await openStudio(page);

    const downloadPromise = page.waitForEvent("download");
    await page.getByTestId("export-json").click();
    const download = await downloadPromise;

    expect(download.suggestedFilename()).toMatch(/\.json$/i);
    const report = await parseDownload(download);
    expect(String(report.schema_version ?? report.schemaVersion)).toMatch(
      /^2(?:\.0)?$/,
    );
    expect(Object.keys(report).length).toBeGreaterThan(2);
  });

  test("keeps native and WebAssembly reports in semantic parity @parity", async ({
    browserName,
    page,
  }, testInfo) => {
    const configuredCli = process.env.DEADLINELAB_NATIVE_CLI;
    test.skip(browserName !== "chromium", "One browser is sufficient for engine parity.");
    test.skip(!configuredCli, "Set DEADLINELAB_NATIVE_CLI to the native 2.0 CLI.");
    if (!configuredCli) return;

    const repositoryRoot = fileURLToPath(new URL("../..", import.meta.url));
    const nativeCli = resolve(repositoryRoot, configuredCli);
    const baselineCsv = await readFile(
      resolve(repositoryRoot, "examples/robotics_synthetic.csv"),
      "utf8",
    );
    const scenarios = [
      { executionTime: 2, policy: "rm" as const },
      { executionTime: 12, policy: "fcfs" as const },
      { executionTime: 16, policy: "rm" as const },
    ];

    await openStudio(page);
    for (const [index, scenario] of scenarios.entries()) {
      if (index > 0) {
        await runWith(page, scenario.policy, scenario.executionTime);
        await expect(page.getByTestId("studio-status")).toContainText(
          "Analysis complete",
        );
      }
      const wasmReport = await downloadReport(page);

      const inputPath = testInfo.outputPath(
        `parity-c${scenario.executionTime}-${scenario.policy}.csv`,
      );
      const reportPath = testInfo.outputPath(
        `native-c${scenario.executionTime}-${scenario.policy}.json`,
      );
      await writeFile(
        inputPath,
        baselineCsv.replace(
          /^control_loop,2,/m,
          `control_loop,${scenario.executionTime},`,
        ),
        "utf8",
      );
      const nativeRun = spawnSync(
        nativeCli,
        [
          "analyze",
          "--input",
          inputPath,
          "--policy",
          scenario.policy,
          "--horizon",
          "200",
          "--report",
          reportPath,
        ],
        { encoding: "utf8" },
      );
      const nativeDiagnostics = [nativeRun.stdout, nativeRun.stderr]
        .filter(Boolean)
        .join("\n");
      expect(nativeRun.error, nativeDiagnostics).toBeUndefined();
      expect([0, 1, 3], nativeDiagnostics).toContain(nativeRun.status);

      const nativeReport = asRecord(
        JSON.parse(await readFile(reportPath, "utf8")),
      );
      expect(
        normalizeParityNumbers(parityProjection(wasmReport)),
        `Native/WASM mismatch for control_loop C=${scenario.executionTime}, ${scenario.policy.toUpperCase()}`,
      ).toEqual(normalizeParityNumbers(parityProjection(nativeReport)));
    }
  });
});
