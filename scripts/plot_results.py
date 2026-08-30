#!/usr/bin/env python3
"""Regenerate all DeadlineLab figures from experiment CSV files.

The script deliberately keeps data processing in the Python standard library;
Matplotlib is used only for rendering.  Scheduling and analysis remain in C++.
"""

from __future__ import annotations

import argparse
import csv
import json
import math
from pathlib import Path
from typing import Dict, Iterable, List, Mapping, Sequence, Tuple

import matplotlib

matplotlib.use("Agg")

import matplotlib.pyplot as plt
from matplotlib.lines import Line2D
from matplotlib.patches import Patch
from matplotlib.ticker import PercentFormatter


PAPER = "#FCFBF7"
INK = "#102A43"
INK_SECONDARY = "#334E68"
INK_QUIET = "#486581"
AXIS_RULE = "#627D98"
GRID = "#D9E2EC"

# A dark, color-vision-friendly technical palette keeps semantic fills above
# 3:1 contrast against the paper background. The intentionally pale "ready"
# state uses a dark outline and stipple instead. Identity is redundant: charts
# also use labels, markers, line styles, outlines, and hatching so the argument
# survives grayscale printing.
BLUE = "#0B4F6C"
ORANGE = "#8A5200"
GREEN = "#006D77"
RED = "#A61B1B"
PURPLE = "#654A83"
GRAY = "#52606D"
READY = "#E4E7EB"

POINT_MARKERS = ("o", "s", "^", "D", "P", "X")
TASK_COLORS = {
    "imu_sampling": BLUE,
    "control_loop": ORANGE,
    "motor_communication": PURPLE,
    "safety_monitor": RED,
    "telemetry_logging": GREEN,
}
TASK_HATCHES = {
    "imu_sampling": "//",
    "control_loop": "\\\\",
    "motor_communication": "xx",
    "safety_monitor": "..",
    "telemetry_logging": "++",
}

FIGURE_SIZE = (10.0, 6.0)


def configure_style() -> None:
    """Use a small, conventional style suitable for technical reports."""

    plt.rcdefaults()
    plt.rcParams.update(
        {
            "figure.facecolor": PAPER,
            "axes.facecolor": PAPER,
            "axes.edgecolor": AXIS_RULE,
            "axes.labelcolor": INK,
            "axes.titlecolor": INK,
            "axes.linewidth": 0.7,
            "axes.grid": True,
            "axes.axisbelow": True,
            "axes.titlepad": 7,
            "axes.labelpad": 6,
            "grid.color": GRID,
            "grid.alpha": 0.8,
            "grid.linewidth": 0.6,
            "font.family": "sans-serif",
            "font.sans-serif": ["DejaVu Sans"],
            "font.monospace": ["DejaVu Sans Mono"],
            "font.size": 9.0,
            "legend.frameon": False,
            "lines.linewidth": 1.5,
            "savefig.facecolor": PAPER,
            "xtick.color": INK_SECONDARY,
            "ytick.color": INK_SECONDARY,
            "xtick.direction": "out",
            "ytick.direction": "out",
            "xtick.major.size": 3.0,
            "ytick.major.size": 3.0,
        }
    )


def create_figure(
    *,
    number: int,
    title: str,
    caption: str,
    source_note: str,
) -> plt.Figure:
    """Create a numbered technical figure with a literal data provenance."""

    fig = plt.figure(figsize=FIGURE_SIZE, facecolor=PAPER)
    fig.suptitle(
        f"Figure {number}. {title}",
        x=0.08,
        y=0.965,
        ha="left",
        color=INK,
        fontsize=11.5,
        fontweight="semibold",
        va="top",
    )
    fig.text(
        0.08,
        0.915,
        caption,
        color=INK_SECONDARY,
        fontsize=8.5,
        va="top",
    )
    fig.text(
        0.08,
        0.025,
        source_note,
        color=INK_QUIET,
        fontsize=7.6,
        va="center",
    )
    return fig


def data_axis(fig: plt.Figure, bounds=(0.10, 0.13, 0.68, 0.66)):
    """Create an uncluttered data axis inside a numbered figure."""

    axis = fig.add_axes(bounds)
    axis.set_facecolor(PAPER)
    axis.spines["top"].set_visible(False)
    axis.spines["right"].set_visible(False)
    axis.spines["left"].set_color(AXIS_RULE)
    axis.spines["bottom"].set_color(AXIS_RULE)
    return axis


def add_figure_legend(
    fig: plt.Figure,
    handles: Sequence[object],
    labels: Sequence[str],
    *,
    anchor: Tuple[float, float] = (0.81, 0.56),
) -> None:
    """Place a restrained, unboxed legend alongside the plotting field."""

    fig.legend(
        handles,
        labels,
        loc="center left",
        bbox_to_anchor=anchor,
        borderaxespad=0.0,
        handlelength=2.0,
        handletextpad=0.8,
        labelspacing=0.7,
        fontsize=8.0,
    )


def read_csv(path: Path, required_columns: Iterable[str]) -> List[Dict[str, str]]:
    """Read a CSV and normalize header names while retaining useful errors."""

    if not path.is_file():
        raise FileNotFoundError(f"required input CSV does not exist: {path}")

    with path.open("r", encoding="utf-8-sig", newline="") as stream:
        reader = csv.DictReader(stream)
        if reader.fieldnames is None:
            raise ValueError(f"CSV has no header: {path}")

        normalized_headers = {
            header.strip().lower() for header in reader.fieldnames if header
        }
        missing = set(required_columns) - normalized_headers
        if missing:
            names = ", ".join(sorted(missing))
            raise ValueError(f"{path} is missing required column(s): {names}")

        rows: List[Dict[str, str]] = []
        for row_number, raw_row in enumerate(reader, start=2):
            if raw_row.get(None):
                raise ValueError(f"{path}:{row_number} has too many fields")
            row = {
                (key or "").strip().lower(): (value or "").strip()
                for key, value in raw_row.items()
            }
            if any(row.values()):
                row["__row__"] = str(row_number)
                rows.append(row)
    return rows


def number(row: Mapping[str, str], key: str, path: Path) -> float:
    value = row.get(key, "")
    try:
        parsed = float(value)
    except ValueError as error:
        location = row.get("__row__", "?")
        raise ValueError(
            f"{path}:{location} has non-numeric {key!r}: {value!r}"
        ) from error
    if not math.isfinite(parsed):
        location = row.get("__row__", "?")
        raise ValueError(f"{path}:{location} has non-finite {key!r}")
    return parsed


def save_figure(fig: plt.Figure, path: Path) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    fig.savefig(
        path,
        dpi=180,
        bbox_inches=None,
        pad_inches=0,
        metadata={"Software": "DeadlineLab"},
    )
    plt.close(fig)


def first_seen(values: Iterable[str]) -> List[str]:
    seen = set()
    ordered: List[str] = []
    for value in values:
        if value not in seen:
            seen.add(value)
            ordered.append(value)
    return ordered


def plot_schedule_timeline(input_path: Path, output_path: Path) -> None:
    rows = read_csv(input_path, {"time", "event", "detail"})
    if not rows:
        raise ValueError(f"{input_path} contains no trace rows")

    # The C++ writer uses the first name in each tuple.  Short aliases are
    # accepted so older/generated fixture data remains straightforward to use.
    trace_columns = {
        "task": ("task_name", "task"),
        "job_id": ("job_number", "job_id"),
        "release": ("release_time", "release"),
        "deadline": ("absolute_deadline", "deadline"),
        "remaining": ("remaining_time", "remaining"),
    }
    available_columns = set(rows[0])
    for canonical, aliases in trace_columns.items():
        source = next((name for name in aliases if name in available_columns), None)
        if source is None:
            accepted = " or ".join(repr(name) for name in aliases)
            raise ValueError(f"{input_path} is missing required column {accepted}")
        for row in rows:
            row[canonical] = row[source]

    execution_rows = [
        row for row in rows if row["event"].strip().lower().endswith("execute")
    ]
    if not execution_rows:
        raise ValueError(f"{input_path} contains no EXECUTE events to plot")

    raw_slices: List[Tuple[float, float, str, str]] = []
    for row in execution_rows:
        start = number(row, "time", input_path)
        if row.get("end"):
            end = number(row, "end", input_path)
        elif row.get("duration"):
            end = start + number(row, "duration", input_path)
        else:
            # DeadlineLab's discrete simulator emits one EXECUTE event per unit.
            end = start + 1.0
        if end <= start:
            location = row.get("__row__", "?")
            raise ValueError(f"{input_path}:{location} has a non-positive slice")
        raw_slices.append((start, end, row["task"], row["job_id"]))

    raw_slices.sort(key=lambda item: (item[0], item[2], item[3]))
    tasks = first_seen(item[2] for item in raw_slices)
    merged: List[List[object]] = []
    for start, end, task, job_id in raw_slices:
        if (
            merged
            and merged[-1][2] == task
            and merged[-1][3] == job_id
            and math.isclose(float(merged[-1][1]), start, abs_tol=1.0e-9)
        ):
            merged[-1][1] = end
        else:
            merged.append([start, end, task, job_id])

    # Keep the CPU dispatch visible as a separate lane, then repeat each slice
    # on its task lane so release/deadline relationships can be read directly.
    y_positions = {
        task: len(tasks) - index - 1 for index, task in enumerate(tasks)
    }
    cpu_y = len(tasks)
    release_count = sum(
        row["event"].strip().lower().endswith("release") for row in rows
    )
    completion_count = sum(
        row["event"].strip().lower().endswith("completion") for row in rows
    )
    busy_time = sum(end - start for start, end, _, _ in raw_slices)
    deadline_misses = sum(
        "deadline_miss" in row["event"].strip().lower() for row in rows
    )
    horizon = max(end for _, end, _, _ in raw_slices)
    utilization = busy_time / horizon if horizon else 0.0
    summary_path = input_path.with_name("summary.json")
    if summary_path.is_file():
        try:
            with summary_path.open("r", encoding="utf-8") as stream:
                summary = json.load(stream)
            horizon = float(summary["horizon"])
            utilization = float(summary["cpu_utilization"])
            deadline_misses = int(summary["deadline_misses"])
        except (KeyError, TypeError, ValueError, json.JSONDecodeError) as error:
            raise ValueError(
                f"{summary_path} has an invalid simulation summary"
            ) from error
    fig = create_figure(
        number=1,
        title="RM schedule for the synthetic robotics task set",
        caption=(
            f"Horizon {horizon:g} time units; {release_count} releases; "
            f"{completion_count} completions; {deadline_misses} misses; "
            f"observed CPU utilization {utilization:.1%}."
        ),
        source_note=(
            "Data: results/schedule_trace.csv, results/summary.json | "
            "generator: deadlinelab_experiments --sets 200 --seed 20260811"
        ),
    )
    axis = data_axis(fig, (0.17, 0.14, 0.60, 0.68))

    for start, end, task, _job_id in merged:
        y = y_positions[str(task)]
        width = float(end) - float(start)
        normalized_task = str(task).lower()
        color = TASK_COLORS.get(normalized_task, GRAY)
        hatch = TASK_HATCHES.get(normalized_task, "")
        axis.broken_barh(
            [(float(start), width)],
            (y - 0.22, 0.44),
            facecolors=color,
            edgecolors=INK,
            linewidth=0.35,
            hatch=hatch,
        )
        axis.broken_barh(
            [(float(start), width)],
            (cpu_y - 0.31, 0.62),
            facecolors=color,
            edgecolors=INK,
            linewidth=0.35,
            hatch=hatch,
        )
    for row in rows:
        event = row["event"].strip().lower()
        task = row.get("task", "")
        if task not in y_positions:
            continue
        y = y_positions[task]
        if event.endswith("release"):
            release = number(row, "time", input_path)
            axis.scatter(
                [release],
                [y - 0.31],
                marker="^",
                s=18,
                facecolors=PAPER,
                edgecolors=INK,
                linewidths=0.75,
                zorder=4,
                clip_on=False,
            )
            deadline = number(row, "deadline", input_path)
            if deadline <= horizon:
                axis.scatter(
                    [deadline],
                    [y + 0.31],
                    marker="v",
                    s=18,
                    facecolors=PAPER,
                    edgecolors=INK,
                    linewidths=0.75,
                    zorder=4,
                    clip_on=False,
                )
        elif event.endswith("preemption"):
            axis.scatter(
                [number(row, "time", input_path)],
                [y],
                marker="x",
                s=24,
                color=INK,
                linewidths=0.9,
                zorder=5,
            )

    ordered_for_axis = list(reversed(tasks)) + ["CPU"]
    axis.set_yticks(range(len(ordered_for_axis)), ordered_for_axis)
    axis.set_ylim(-0.65, cpu_y + 0.55)
    axis.set_xlim(
        left=min(0.0, min(item[0] for item in raw_slices)), right=horizon
    )
    axis.set_xlabel("Time (simulation units)")
    axis.set_ylabel("Execution lane")
    axis.grid(axis="x")
    axis.grid(axis="y", visible=False)

    task_handles = [
        Patch(
            facecolor=TASK_COLORS.get(task.lower(), GRAY),
            hatch=TASK_HATCHES.get(task.lower(), ""),
            edgecolor=INK,
            linewidth=0.5,
        )
        for task in tasks
    ]
    marker_handles = [
        Line2D(
            [0],
            [0],
            marker="^",
            linestyle="none",
            markerfacecolor=PAPER,
            markeredgecolor=INK,
            markersize=5,
        ),
        Line2D(
            [0],
            [0],
            marker="v",
            linestyle="none",
            markerfacecolor=PAPER,
            markeredgecolor=INK,
            markersize=5,
        ),
        Line2D(
            [0],
            [0],
            marker="x",
            linestyle="none",
            color=INK,
            markersize=5,
        ),
    ]
    add_figure_legend(
        fig,
        task_handles + marker_handles,
        [task.replace("_", " ") for task in tasks]
        + ["Release", "Absolute deadline", "Preemption"],
        anchor=(0.79, 0.52),
    )
    save_figure(fig, output_path)


def plot_schedulability(input_path: Path, output_path: Path) -> None:
    rows = read_csv(
        input_path,
        {
            "target_utilization",
            "mean_realized_utilization",
            "rm_schedulable_fraction",
            "edf_schedulable_fraction",
            "sample_count",
        },
    )
    if not rows:
        raise ValueError(f"{input_path} contains no experiment rows")

    points = []
    for row in rows:
        points.append(
            (
                number(row, "target_utilization", input_path),
                number(row, "mean_realized_utilization", input_path),
                number(row, "rm_schedulable_fraction", input_path),
                number(row, "edf_schedulable_fraction", input_path),
                number(row, "sample_count", input_path),
            )
        )
    points.sort(key=lambda point: point[0])

    utilization_scale = 100.0 if max(abs(point[0]) for point in points) <= 1.5 else 1.0
    # Each fraction aggregates sets generated for one requested-utilization bin.
    # Plotting the fraction at its mean realized utilization is misleading near
    # U=1 because rounded individual sets can straddle the capacity boundary.
    x_values = [point[0] * utilization_scale for point in points]
    rm_fraction = [point[2] for point in points]
    edf_fraction = [point[3] for point in points]

    for value in rm_fraction + edf_fraction:
        if value < -1.0e-9 or value > 1.0 + 1.0e-9:
            raise ValueError(
                f"{input_path} contains a schedulable fraction outside [0, 1]"
            )

    sample_counts = {int(point[4]) for point in points}
    if len(sample_counts) != 1:
        raise ValueError(f"{input_path} has inconsistent sample counts across bins")
    samples_per_bin = sample_counts.pop()
    total_sets = int(sum(point[4] for point in points))

    fig = create_figure(
        number=2,
        title="Schedulability versus requested utilization",
        caption=(
            f"{samples_per_bin} five-task sets per point. RM: response-time "
            "analysis. EDF: implicit-deadline utilization test. Execution "
            "times are integer-quantized."
        ),
        source_note=(
            "Data: results/schedulability.csv | generator: UUniFast, "
            f"seed 20260811, {total_sets:,} task sets"
        ),
    )
    axis = data_axis(fig)
    axis.plot(
        x_values,
        rm_fraction,
        color=ORANGE,
        marker="o",
        markeredgecolor=PAPER,
        markeredgewidth=0.8,
        markersize=5.2,
        label="Rate Monotonic",
    )
    axis.plot(
        x_values,
        edf_fraction,
        color=BLUE,
        linestyle=(0, (5, 2)),
        marker="s",
        markerfacecolor=PAPER,
        markeredgecolor=BLUE,
        markeredgewidth=1.0,
        markersize=5.0,
        label="Earliest Deadline First",
    )
    axis.axvline(100.0, color=GRAY, linewidth=1.0, linestyle=(0, (3, 3)))
    axis.set_ylim(-0.03, 1.03)
    axis.yaxis.set_major_formatter(PercentFormatter(xmax=1.0))
    axis.set_xlabel("Requested total utilization (%)")
    axis.set_ylabel("Schedulable task sets")
    axis.grid(True)
    legend_handles = [
        Line2D(
            [0], [0], color=ORANGE, marker="o", markersize=4.5, linewidth=1.5
        ),
        Line2D(
            [0],
            [0],
            color=BLUE,
            linestyle=(0, (5, 2)),
            marker="s",
            markerfacecolor=PAPER,
            markeredgecolor=BLUE,
            markersize=4.5,
            linewidth=1.5,
        ),
        Line2D([0], [0], color=GRAY, linestyle=(0, (3, 3)), linewidth=1.0),
    ]
    add_figure_legend(
        fig,
        legend_handles,
        ["Rate Monotonic", "Earliest Deadline First", "100% processor capacity"],
    )
    save_figure(fig, output_path)


def plot_response_times(input_path: Path, output_path: Path) -> None:
    rows = read_csv(
        input_path,
        {"task_set", "task", "predicted_response", "simulated_response", "deadline"},
    )
    if not rows:
        raise ValueError(f"{input_path} contains no response-time rows")

    points = []
    for row in rows:
        points.append(
            {
                "task_set": row["task_set"],
                "task": row["task"],
                "predicted": number(row, "predicted_response", input_path),
                "simulated": number(row, "simulated_response", input_path),
                "deadline": number(row, "deadline", input_path),
            }
        )

    task_sets = first_seen(str(point["task_set"]) for point in points)
    marker_for_set = {
        task_set: POINT_MARKERS[index % len(POINT_MARKERS)]
        for index, task_set in enumerate(task_sets)
    }

    agreement_count = sum(
        math.isclose(
            float(point["predicted"]),
            float(point["simulated"]),
            rel_tol=0.0,
            abs_tol=1.0e-9,
        )
        for point in points
    )
    if agreement_count == len(points):
        agreement_text = (
            "Analytical response time equals the maximum observed over two "
            "hyperperiods for every task."
        )
    else:
        agreement_text = (
            f"The values agree for {agreement_count} of {len(points)} tasks over "
            "two simulated hyperperiods."
        )
    fig = create_figure(
        number=3,
        title="RM response time: analysis and bounded simulation",
        caption=(
            f"{len(points)} tasks from {len(task_sets)} synchronous, "
            f"implicit-deadline sets. {agreement_text}"
        ),
        source_note=(
            "Data: results/response_times.csv | methods: RM response-time "
            "analysis and two-hyperperiod discrete-time simulation"
        ),
    )
    axis = data_axis(fig, (0.19, 0.13, 0.55, 0.66))
    for task_set in task_sets:
        group = [point for point in points if point["task_set"] == task_set]
        axis.scatter(
            [float(point["predicted"]) for point in group],
            [float(point["simulated"]) for point in group],
            s=48,
            marker=marker_for_set[task_set],
            facecolor=PAPER,
            edgecolor=INK,
            linewidth=1.35,
            zorder=3,
        )

    maximum = max(
        1.0,
        max(
            max(float(point["predicted"]), float(point["simulated"]))
            for point in points
        ),
    )
    limit = maximum * 1.08
    axis.plot(
        [0.0, limit],
        [0.0, limit],
        color=INK,
        linestyle=(0, (3, 3)),
        linewidth=1.2,
    )

    if len(points) <= 15:
        for point in points:
            axis.annotate(
                str(point["task"]),
                (float(point["predicted"]), float(point["simulated"])),
                xytext=(4, 4),
                textcoords="offset points",
                fontsize=6.5,
                family="monospace",
                color=INK_SECONDARY,
            )

    axis.set_xlim(0.0, limit)
    axis.set_ylim(0.0, limit)
    axis.set_aspect("equal", adjustable="box")
    axis.set_xlabel("Analytical worst-case response (time units)")
    axis.set_ylabel("Maximum simulated response (time units)")
    legend_handles = [
        Line2D(
            [0],
            [0],
            marker=marker_for_set[task_set],
            color="none",
            markerfacecolor=PAPER,
            markeredgecolor=INK,
            markersize=6,
        )
        for task_set in task_sets
    ]
    legend_handles.append(
        Line2D([0], [0], color=GRAY, linestyle=(0, (3, 3)), linewidth=1.2)
    )
    add_figure_legend(
        fig,
        legend_handles,
        [task_set.replace("_", " ").title() for task_set in task_sets]
        + ["Exact agreement"],
        anchor=(0.79, 0.55),
    )
    save_figure(fig, output_path)


def normalized_state(value: str) -> str:
    return value.strip().lower().replace(" ", "_").replace("-", "_")


def plot_priority_inversion(input_path: Path, output_path: Path) -> None:
    rows = read_csv(
        input_path,
        {"mode", "start", "end", "actor", "state", "blocking_time"},
    )
    if not rows:
        raise ValueError(f"{input_path} contains no timeline rows")

    parsed = []
    for row in rows:
        start = number(row, "start", input_path)
        end = number(row, "end", input_path)
        if end <= start:
            location = row.get("__row__", "?")
            raise ValueError(f"{input_path}:{location} has a non-positive slice")
        parsed.append(
            {
                "mode": row["mode"],
                "start": start,
                "end": end,
                "actor": row["actor"],
                "state": normalized_state(row["state"]),
                "blocking": number(row, "blocking_time", input_path),
            }
        )

    observed_modes = first_seen(str(row["mode"]) for row in parsed)
    preferred_modes = ["normal", "priority_inheritance"]
    modes = [mode for mode in preferred_modes if mode in observed_modes]
    modes.extend(mode for mode in observed_modes if mode not in modes)

    state_styles = {
        "ready": (READY, ".."),
        "blocked_mutex": (RED, "////"),
        "running": (BLUE, ""),
        "running_mutex": (ORANGE, "\\\\"),
        "running_inherited": (GREEN, "xx"),
    }
    state_labels = {
        "ready": "Ready",
        "blocked_mutex": "Blocked on mutex",
        "running": "Running",
        "running_mutex": "Running with mutex",
        "running_inherited": "Running (inherited)",
    }

    all_actors = first_seen(str(row["actor"]) for row in parsed)
    preferred_actors = ["Low", "Medium", "High"]
    actors = [actor for actor in preferred_actors if actor in all_actors]
    actors.extend(actor for actor in all_actors if actor not in actors)
    y_positions = {actor: index for index, actor in enumerate(actors)}

    blocking_by_mode: Dict[str, float] = {}
    for mode in modes:
        values = sorted(
            {float(row["blocking"]) for row in parsed if row["mode"] == mode}
        )
        if len(values) != 1:
            raise ValueError(
                f"{input_path} has inconsistent blocking_time values for {mode}"
            )
        blocking_by_mode[mode] = values[0]

    normal_blocking = blocking_by_mode.get("normal")
    inherited_blocking = blocking_by_mode.get("priority_inheritance")

    fig = create_figure(
        number=4,
        title="Fixed-priority mutex blocking",
        caption=(
            "The same synthetic H/M/L release sequence is replayed in both "
            "modes. High is blocked for "
            f"{normal_blocking:g} time units with a normal mutex and "
            f"{inherited_blocking:g} with priority inheritance."
            if normal_blocking is not None and inherited_blocking is not None
            else "The fixed trace compares mutex blocking across protocols."
        ),
        source_note=(
            "Data: results/priority_inversion.csv | model: synthetic three-task, "
            "preemptive fixed-priority trace"
        ),
    )
    mode_gap = 0.075 if len(modes) > 1 else 0.0
    mode_height = (0.66 - mode_gap * (len(modes) - 1)) / len(modes)
    axes = [
        data_axis(
            fig,
            (
                0.11,
                0.79 - (index + 1) * mode_height - index * mode_gap,
                0.67,
                mode_height,
            ),
        )
        for index in range(len(modes))
    ]

    maximum_end = max(float(row["end"]) for row in parsed)

    for axis, mode in zip(axes, modes):
        mode_rows = [row for row in parsed if row["mode"] == mode]
        for row in mode_rows:
            state = str(row["state"])
            color, hatch = state_styles.get(state, (GRAY, ""))
            axis.broken_barh(
                [(float(row["start"]), float(row["end"]) - float(row["start"]))],
                (y_positions[str(row["actor"])] - 0.34, 0.68),
                facecolors=color,
                edgecolors=INK,
                linewidth=0.6,
                hatch=hatch,
                alpha=1.0,
            )

        readable_mode = (
            "Normal mutex"
            if mode == "normal"
            else "Priority inheritance"
            if mode == "priority_inheritance"
            else mode.replace("_", " ").title()
        )
        axis.set_title(
            f"{readable_mode}: high-priority blocking "
            f"{blocking_by_mode[mode]:g} units",
            loc="left",
            fontsize=8.5,
        )
        axis.set_yticks(range(len(actors)), actors)
        axis.set_ylim(-0.65, len(actors) - 0.35)
        axis.set_xlim(0.0, maximum_end)
        axis.grid(axis="x")
        axis.grid(axis="y", visible=False)
    axes[-1].set_xlabel("Time (simulation units)")
    for axis in axes[:-1]:
        axis.tick_params(labelbottom=False)

    present_states = first_seen(str(row["state"]) for row in parsed)
    legend_handles = [
        Patch(
            facecolor=state_styles.get(state, (GRAY, ""))[0],
            hatch=state_styles.get(state, (GRAY, ""))[1],
            edgecolor=INK,
            linewidth=0.6,
        )
        for state in present_states
    ]
    add_figure_legend(
        fig,
        legend_handles,
        [
            state_labels.get(state, state.replace("_", " ").title())
            for state in present_states
        ],
        anchor=(0.80, 0.55),
    )
    save_figure(fig, output_path)


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=(
            "Render the complete DeadlineLab experiment report from reproducible "
            "CSV outputs."
        ),
        epilog=(
            "The renderer reads data only; scheduling results are produced by the "
            "C++ experiment runner."
        ),
    )
    parser.add_argument(
        "--input-dir",
        type=Path,
        default=Path("results"),
        help="directory containing experiment CSVs (default: results)",
    )
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=Path("figures"),
        help="directory for generated PNG files (default: figures)",
    )
    return parser


def main(argv: Sequence[str] | None = None) -> int:
    parser = build_parser()
    arguments = parser.parse_args(argv)
    input_dir: Path = arguments.input_dir
    output_dir: Path = arguments.output_dir

    configure_style()
    jobs = (
        (plot_schedule_timeline, "schedule_trace.csv", "robotics_timeline.png"),
        (plot_schedulability, "schedulability.csv", "schedulability_ratio.png"),
        (plot_response_times, "response_times.csv", "response_time_comparison.png"),
        (plot_priority_inversion, "priority_inversion.csv", "priority_inversion.png"),
    )

    generated: List[Path] = []
    try:
        for plotter, input_name, output_name in jobs:
            destination = output_dir / output_name
            plotter(input_dir / input_name, destination)
            generated.append(destination)
    except (OSError, ValueError) as error:
        parser.error(str(error))

    print("DeadlineLab figure pipeline")
    print(f"Generated {len(generated)} report figures:")
    for index, path in enumerate(generated, start=1):
        print(f"  {index}. {path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
