#!/usr/bin/env python3
"""Behavior checks for the CSV-to-PNG experiment renderer."""

from __future__ import annotations

import argparse
import struct
import subprocess
import sys
import tempfile
from pathlib import Path


EXPECTED = (
    "robotics_timeline.png",
    "schedulability_ratio.png",
    "response_time_comparison.png",
    "priority_inversion.png",
)


def png_dimensions(path: Path) -> tuple[int, int]:
    content = path.read_bytes()
    if content[:8] != b"\x89PNG\r\n\x1a\n" or content[12:16] != b"IHDR":
        raise AssertionError(f"renderer did not write a valid PNG: {path}")
    return struct.unpack(">II", content[16:24])


def run_renderer(source_root: Path, output_dir: Path) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [
            sys.executable,
            str(source_root / "scripts" / "plot_results.py"),
            "--input-dir",
            str(source_root / "results"),
            "--output-dir",
            str(output_dir),
        ],
        cwd=source_root,
        text=True,
        encoding="utf-8",
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )


def test_renderer(source_root: Path) -> None:
    with tempfile.TemporaryDirectory(prefix="deadlinelab-figures-") as directory:
        temporary = Path(directory)
        first = temporary / "first"
        second = temporary / "second"

        result = run_renderer(source_root, first)
        if result.returncode != 0:
            raise AssertionError(
                f"renderer failed\nstdout:\n{result.stdout}\nstderr:\n{result.stderr}"
            )
        assert "Generated 4 report figures" in result.stdout
        for number, filename in enumerate(EXPECTED, start=1):
            assert f"  {number}. {first / filename}" in result.stdout
            width, height = png_dimensions(first / filename)
            assert width >= 1400, (filename, width)
            assert height >= 800, (filename, height)

        repeated = run_renderer(source_root, second)
        if repeated.returncode != 0:
            raise AssertionError(repeated.stderr)
        for filename in EXPECTED:
            assert (first / filename).read_bytes() == (second / filename).read_bytes(), (
                f"{filename} is not deterministic"
            )

        missing = subprocess.run(
            [
                sys.executable,
                str(source_root / "scripts" / "plot_results.py"),
                "--input-dir",
                str(temporary / "missing"),
                "--output-dir",
                str(temporary / "invalid"),
            ],
            cwd=source_root,
            text=True,
            encoding="utf-8",
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            check=False,
        )
        assert missing.returncode == 2
        assert "required input CSV does not exist" in missing.stderr


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--source-root", type=Path, required=True)
    arguments = parser.parse_args()
    test_renderer(arguments.source_root.resolve())
    print("DeadlineLab figure renderer scenarios passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
