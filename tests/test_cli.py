#!/usr/bin/env python3
"""Integration coverage for DeadlineLab's public command-line contract."""

from __future__ import annotations

import argparse
import csv
import json
import os
import subprocess
import tempfile
from pathlib import Path
from typing import Sequence


def run(binary: Path, cwd: Path, *arguments: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [str(binary), *arguments],
        cwd=cwd,
        text=True,
        encoding="utf-8",
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )


def expect_status(
    result: subprocess.CompletedProcess[str], expected: int, label: str
) -> None:
    if result.returncode != expected:
        raise AssertionError(
            f"{label}: expected exit {expected}, got {result.returncode}\n"
            f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}"
        )


def write_tasks(path: Path, rows: Sequence[Sequence[object]], priority: bool) -> None:
    header = ["name", "C", "T", "D", "offset"]
    if priority:
        header.append("priority")
    with path.open("w", encoding="utf-8", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(header)
        writer.writerows(rows)


def test_cli(binary: Path) -> None:
    with tempfile.TemporaryDirectory(prefix="deadlinelab-cli-") as directory:
        root = Path(directory)

        version = run(binary, root, "--version")
        expect_status(version, 0, "version")
        assert version.stdout.strip() == "DeadlineLab 2.0.0"

        top_level_help = run(binary, root, "--help")
        expect_status(top_level_help, 0, "top-level help")
        assert "analyze --input" in top_level_help.stdout
        assert "--version" in top_level_help.stdout

        implicit = root / "implicit.csv"
        write_tasks(implicit, [("fast", 1, 4, 4, 0), ("slow", 1, 5, 5, 0)], False)

        analysis_only = run(
            binary, root, "analyze", "--input", str(implicit), "--policy", "rm"
        )
        expect_status(analysis_only, 0, "RM analysis-only")
        if "Analysis: schedulable" not in analysis_only.stdout:
            raise AssertionError(f"RM text output lacks conclusion:\n{analysis_only.stdout}")
        if (root / "report.json").exists() or (root / "schedule_trace.csv").exists():
            raise AssertionError("analysis-only unexpectedly created default artifacts")

        report = root / "combined.json"
        trace = root / "combined.csv"
        combined = run(
            binary,
            root,
            "analyze",
            "--input",
            str(implicit),
            "--policy",
            "rm",
            "--horizon",
            "40",
            "--trace",
            str(trace),
            "--report",
            str(report),
        )
        expect_status(combined, 0, "combined RM analysis")
        report_text = report.read_text(encoding="utf-8")
        document = json.loads(report_text)
        assert document["schema_version"] == 2
        assert document["tool_version"] == "2.0.0"
        assert document["engine_version"] == "2.0.0"
        assert document["policy"] == "RM"
        assert document["input"]["path"] == implicit.name
        assert document["input"]["source_label"] == implicit.name
        assert document["input"]["absolute_paths_included"] is False
        assert str(root) not in report_text
        assert document["input"]["priority_column_present"] is False
        assert document["input"]["priority_interpretation"] == "derived_rate_monotonic"
        assert all(
            task["fixed_priority"] is None for task in document["input"]["tasks"]
        )
        assert document["analysis"]["outcome"] == "schedulable"
        assert document["analysis"]["response_time_analysis"]
        assumptions = " ".join(document["analysis"]["assumptions"])
        assert "zero release jitter" in assumptions
        assert "release offsets" in assumptions
        headroom = document["analysis"]["wcet_headroom"]
        assert headroom["applicable"] is True
        assert len(headroom["tasks"]) == 2
        assert document["simulation"]["horizon"] == 40
        assert document["simulation"]["trace_level"] == "full"
        assert document["simulation"]["termination_reason"] == "horizon_reached"
        assert document["simulation"]["truncated"] is False
        assert document["simulation"]["run_slices"]
        assert document["simulation"]["deadline_misses"] == 0
        assert document["artifacts"]["trace"] == trace.name
        assert document["artifacts"]["report"] == report.name
        with trace.open("r", encoding="utf-8", newline="") as stream:
            assert next(csv.reader(stream))[0:3] == ["time", "event", "task_name"]

        absolute_report = root / "absolute-paths.json"
        absolute_paths = run(
            binary,
            root,
            "analyze",
            "--input",
            str(implicit),
            "--policy",
            "rm",
            "--report",
            str(absolute_report),
            "--include-absolute-paths",
        )
        expect_status(absolute_paths, 0, "absolute-path report opt-in")
        absolute_document = json.loads(absolute_report.read_text(encoding="utf-8"))
        assert absolute_document["input"]["absolute_paths_included"] is True
        reported_input = Path(absolute_document["input"]["path"])
        reported_report = Path(absolute_document["artifacts"]["report"])
        assert reported_input.is_absolute()
        assert reported_input.samefile(implicit)
        assert reported_report.is_absolute()
        assert reported_report.samefile(absolute_report)

        overloaded = root / "overloaded.csv"
        write_tasks(overloaded, [("a", 3, 4, 4, 0), ("b", 3, 5, 5, 0)], False)
        edf_failure_report = root / "edf-failure.json"
        edf_failure = run(
            binary,
            root,
            "analyze",
            "--input",
            str(overloaded),
            "--policy",
            "edf",
            "--report",
            str(edf_failure_report),
        )
        expect_status(edf_failure, 1, "EDF infeasibility")
        assert json.loads(edf_failure_report.read_text(encoding="utf-8"))["analysis"][
            "outcome"
        ] == "unschedulable"

        constrained = root / "constrained.csv"
        write_tasks(constrained, [("a", 1, 5, 4, 0)], False)
        edf_unknown_report = root / "edf-unknown.json"
        edf_unknown = run(
            binary,
            root,
            "analyze",
            "--input",
            str(constrained),
            "--policy",
            "edf",
            "--report",
            str(edf_unknown_report),
        )
        expect_status(edf_unknown, 3, "EDF not-applicable")
        assert json.loads(edf_unknown_report.read_text(encoding="utf-8"))["analysis"][
            "outcome"
        ] == "not_applicable"

        bounded_failure = root / "bounded-failure.csv"
        write_tasks(bounded_failure, [("late", 3, 10, 1, 0)], False)
        bounded_failure_report = root / "bounded-failure.json"
        bounded_miss = run(
            binary,
            root,
            "analyze",
            "--input",
            str(bounded_failure),
            "--policy",
            "edf",
            "--horizon",
            "1",
            "--report",
            str(bounded_failure_report),
        )
        expect_status(bounded_miss, 1, "simulated miss overrides not-applicable")
        bounded_document = json.loads(
            bounded_failure_report.read_text(encoding="utf-8")
        )
        assert bounded_document["analysis"]["outcome"] == "not_applicable"
        assert bounded_document["simulation"]["trace_level"] == "metrics_only"
        assert bounded_document["simulation"]["trace_event_count"] == 0
        assert bounded_document["simulation"]["pending_jobs"] == 1
        assert bounded_document["simulation"]["deadline_misses"] == 1

        fp_missing = run(
            binary, root, "analyze", "--input", str(implicit), "--policy", "fp"
        )
        expect_status(fp_missing, 2, "FP missing priority")

        fixed = root / "fixed.csv"
        write_tasks(
            fixed,
            [("low", 3, 20, 20, 0, 2), ("high", 1, 5, 5, 1, 1)],
            True,
        )
        fp_report = root / "fp.json"
        fp = run(
            binary,
            root,
            "analyze",
            "--input",
            str(fixed),
            "--policy",
            "fp",
            "--horizon",
            "8",
            "--report",
            str(fp_report),
        )
        expect_status(fp, 0, "FP combined analysis")
        fp_document = json.loads(fp_report.read_text(encoding="utf-8"))
        assert fp_document["input"]["priority_column_present"] is True
        assert fp_document["analysis"]["utilization_test"] is None
        assert len(fp_document["analysis"]["response_time_analysis"]) == 2

        staggered = root / "staggered.csv"
        write_tasks(
            staggered,
            [("high", 5, 10, 5, 5, 1), ("low", 5, 10, 5, 0, 2)],
            True,
        )
        staggered_report = root / "staggered.json"
        staggered_result = run(
            binary,
            root,
            "analyze",
            "--input",
            str(staggered),
            "--policy",
            "fp",
            "--horizon",
            "40",
            "--report",
            str(staggered_report),
        )
        expect_status(staggered_result, 3, "staggered-offset RTA failure")
        staggered_document = json.loads(
            staggered_report.read_text(encoding="utf-8")
        )
        assert staggered_document["analysis"]["outcome"] == "inconclusive"
        assert staggered_document["simulation"]["deadline_misses"] == 0
        assert any(
            result["status"] == "deadline_exceeded"
            for result in staggered_document["analysis"]["response_time_analysis"]
        )

        duplicate = root / "duplicate.csv"
        write_tasks(
            duplicate,
            [("a", 1, 5, 5, 0, 1), ("b", 1, 7, 7, 0, 1)],
            True,
        )
        fp_duplicate = run(
            binary, root, "analyze", "--input", str(duplicate), "--policy", "fp"
        )
        expect_status(fp_duplicate, 2, "FP duplicate priority")

        duplicate_arbitrary = root / "duplicate-arbitrary.csv"
        write_tasks(
            duplicate_arbitrary,
            [("a", 1, 5, 6, 0, 1), ("b", 1, 7, 8, 0, 1)],
            True,
        )
        fp_duplicate_arbitrary = run(
            binary,
            root,
            "analyze",
            "--input",
            str(duplicate_arbitrary),
            "--policy",
            "fp",
        )
        expect_status(
            fp_duplicate_arbitrary, 2, "FP duplicate priority outside RTA model"
        )

        fcfs = run(
            binary, root, "analyze", "--input", str(implicit), "--policy", "fcfs"
        )
        expect_status(fcfs, 3, "FCFS not-applicable")

        trace_without_horizon = run(
            binary,
            root,
            "analyze",
            "--input",
            str(implicit),
            "--trace",
            str(root / "invalid.csv"),
        )
        expect_status(trace_without_horizon, 2, "trace without horizon")

        help_result = run(binary, root, "analyze", "--help")
        expect_status(help_result, 0, "analyze help")
        assert "Exit status" in help_result.stdout
        unknown_argument = run(binary, root, "analyze", "--unknown")
        expect_status(unknown_argument, 2, "unknown analyze argument")

        original = implicit.read_bytes()
        collision = run(
            binary,
            root,
            "analyze",
            "--input",
            str(implicit),
            "--report",
            str(implicit),
        )
        expect_status(collision, 2, "input/report collision")
        assert implicit.read_bytes() == original

        case_probe = root / "CaseSensitivityProbe"
        case_probe.write_text("probe", encoding="utf-8")
        case_insensitive = (root / "casesensitivityprobe").exists()
        case_probe.unlink()
        case_trace = root / "CaseArtifact"
        case_report = root / "caseartifact"
        case_collision = run(
            binary,
            root,
            "analyze",
            "--input",
            str(implicit),
            "--horizon",
            "10",
            "--trace",
            str(case_trace),
            "--report",
            str(case_report),
        )
        expect_status(
            case_collision,
            2 if case_insensitive else 0,
            "native case-sensitive path handling",
        )
        if case_insensitive:
            assert not case_trace.exists()
            assert not case_report.exists()
        else:
            json.loads(case_report.read_text(encoding="utf-8"))

        hardlink = root / "hardlink-report.json"
        try:
            os.link(implicit, hardlink)
        except OSError:
            hardlink = None
        if hardlink is not None:
            hardlink_collision = run(
                binary,
                root,
                "analyze",
                "--input",
                str(implicit),
                "--report",
                str(hardlink),
            )
            expect_status(hardlink_collision, 2, "hard-link input/report collision")
            assert implicit.read_bytes() == original

        symlink_trace = root / "dangling-trace.csv"
        symlink_report = root / "dangling-report.json"
        try:
            os.symlink(symlink_report.name, symlink_trace)
        except OSError:
            symlink_trace = None
        if symlink_trace is not None:
            symlink_collision = run(
                binary,
                root,
                "analyze",
                "--input",
                str(implicit),
                "--horizon",
                "10",
                "--trace",
                str(symlink_trace),
                "--report",
                str(symlink_report),
            )
            expect_status(symlink_collision, 2, "dangling output symlink")
            assert not symlink_report.exists()

            unique_target = root / "unique-report-target.json"
            unique_link = root / "unique-report-link.json"
            os.symlink(unique_target.name, unique_link)
            unique_symlink = run(
                binary,
                root,
                "analyze",
                "--input",
                str(implicit),
                "--report",
                str(unique_link),
            )
            expect_status(unique_symlink, 0, "unique output symlink")
            json.loads(unique_target.read_text(encoding="utf-8"))

            symlink_target = root / "symlink-target"
            symlink_nested = symlink_target / "nested"
            symlink_nested.mkdir(parents=True)
            component_link = root / "component-link"
            os.symlink(symlink_nested, component_link)
            component_trace = component_link / ".." / "component-artifact"
            component_report = symlink_target / "component-artifact"
            component_collision = run(
                binary,
                root,
                "analyze",
                "--input",
                str(implicit),
                "--horizon",
                "10",
                "--trace",
                str(component_trace),
                "--report",
                str(component_report),
            )
            expect_status(
                component_collision,
                2,
                "symlink component followed by parent traversal",
            )
            assert not component_report.exists()

        legacy_trace = root / "legacy.csv"
        legacy_summary = root / "legacy.json"
        legacy = run(
            binary,
            root,
            "--input",
            str(implicit),
            "--policy",
            "rm",
            "--horizon",
            "10",
            "--trace",
            str(legacy_trace),
            "--summary",
            str(legacy_summary),
        )
        expect_status(legacy, 0, "legacy simulation with optional priority")
        json.loads(legacy_summary.read_text(encoding="utf-8"))

        legacy_miss = run(
            binary,
            root,
            "--input",
            str(bounded_failure),
            "--policy",
            "rm",
            "--horizon",
            "1",
            "--trace",
            str(root / "legacy-miss.csv"),
            "--summary",
            str(root / "legacy-miss.json"),
        )
        expect_status(legacy_miss, 1, "legacy observed deadline miss")

        formula_tasks = root / "formula.csv"
        write_tasks(formula_tasks, [("=2+3", 1, 5, 5, 0)], False)
        safe_formula_trace = root / "formula-safe.csv"
        safe_formula_summary = root / "formula-safe.json"
        safe_formula = run(
            binary,
            root,
            "--input",
            str(formula_tasks),
            "--horizon",
            "2",
            "--trace",
            str(safe_formula_trace),
            "--summary",
            str(safe_formula_summary),
        )
        expect_status(safe_formula, 0, "spreadsheet-safe trace")
        with safe_formula_trace.open("r", encoding="utf-8", newline="") as stream:
            safe_rows = list(csv.DictReader(stream))
        assert safe_rows and all(row["task_name"] == "'=2+3" for row in safe_rows)
        assert "=2+3" in json.loads(
            safe_formula_summary.read_text(encoding="utf-8")
        )["tasks"]

        raw_formula_trace = root / "formula-raw.csv"
        raw_formula = run(
            binary,
            root,
            "--input",
            str(formula_tasks),
            "--horizon",
            "2",
            "--trace",
            str(raw_formula_trace),
            "--summary",
            str(root / "formula-raw.json"),
            "--raw-trace",
        )
        expect_status(raw_formula, 0, "explicit raw trace")
        with raw_formula_trace.open("r", encoding="utf-8", newline="") as stream:
            raw_rows = list(csv.DictReader(stream))
        assert raw_rows and all(row["task_name"] == "=2+3" for row in raw_rows)

        unicode_tasks = root / "unicode.csv"
        write_tasks(unicode_tasks, [("contrôle", 1, 5, 5, 0)], False)
        unicode_report = root / "unicode.json"
        unicode_result = run(
            binary,
            root,
            "analyze",
            "--input",
            str(unicode_tasks),
            "--report",
            str(unicode_report),
        )
        expect_status(unicode_result, 0, "UTF-8 task name")
        unicode_document = json.loads(unicode_report.read_text(encoding="utf-8"))
        assert unicode_document["input"]["tasks"][0]["name"] == "contrôle"

        control_name = root / "control-name.csv"
        control_name.write_bytes(
            b"name,C,T,D,offset\nunsafe-\x1bname,1,5,5,0\n"
        )
        control_report = root / "control-name.json"
        control_result = run(
            binary,
            root,
            "analyze",
            "--input",
            str(control_name),
            "--report",
            str(control_report),
        )
        expect_status(control_result, 2, "terminal control in task name")
        assert "\x1b" not in control_result.stdout
        assert "\x1b" not in control_result.stderr
        assert not control_report.exists()

        invalid_utf8 = root / "invalid-utf8.csv"
        invalid_utf8.write_bytes(b"name,C,T,D,offset\ninvalid-\xff,1,5,5,0\n")
        invalid_report = root / "invalid-utf8.json"
        invalid_result = run(
            binary,
            root,
            "analyze",
            "--input",
            str(invalid_utf8),
            "--report",
            str(invalid_report),
        )
        expect_status(invalid_result, 2, "invalid UTF-8 task name")
        assert not invalid_report.exists()

        invalid_field = root / "invalid-field.csv"
        invalid_field.write_bytes(b"name,C,T,D,offset\na,\xff,5,5,0\n")
        invalid_field_result = run(
            binary, root, "analyze", "--input", str(invalid_field)
        )
        expect_status(invalid_field_result, 2, "invalid UTF-8 numeric field")
        assert "input must be valid UTF-8" in invalid_field_result.stderr

        full_device = Path("/dev/full")
        if full_device.exists():
            write_failure = run(
                binary,
                root,
                "--input",
                str(implicit),
                "--horizon",
                "10",
                "--trace",
                str(full_device),
                "--summary",
                str(root / "full-device-summary.json"),
            )
            expect_status(write_failure, 2, "trace close failure")


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path, required=True)
    return parser


def main() -> int:
    arguments = build_parser().parse_args()
    test_cli(arguments.binary.resolve())
    print("CLI integration scenarios passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
