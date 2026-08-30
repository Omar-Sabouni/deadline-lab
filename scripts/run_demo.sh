#!/usr/bin/env bash
set -euo pipefail

project_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${project_dir}/build"
python_bin="${PYTHON:-python3}"

if ! command -v "${python_bin}" >/dev/null 2>&1; then
    echo "DeadlineLab's pinned figure pipeline requires Python 3.12+." >&2
    echo "Install Python, then run: python3 -m pip install -r ${project_dir}/requirements.txt" >&2
    exit 2
fi

if ! "${python_bin}" -c 'import sys; raise SystemExit(0 if sys.version_info >= (3, 12) else 1)' ; then
    echo "DeadlineLab's pinned figure pipeline requires Python 3.12 or newer." >&2
    exit 2
fi

if ! renderer_status="$("${python_bin}" - "${project_dir}/requirements.txt" <<'PY'
from importlib.metadata import PackageNotFoundError, version
from pathlib import Path
import sys

problems = []
for raw_line in Path(sys.argv[1]).read_text(encoding="utf-8").splitlines():
    requirement = raw_line.strip()
    if not requirement or requirement.startswith("#"):
        continue
    name, expected = requirement.split("==", maxsplit=1)
    try:
        actual = version(name)
    except PackageNotFoundError:
        actual = "not installed"
    if actual != expected:
        problems.append(f"{name}: expected {expected}, found {actual}")
if problems:
    print("; ".join(problems))
    raise SystemExit(1)
PY
)"; then
    echo "DeadlineLab's pinned figure renderer is not ready:" >&2
    echo "  ${renderer_status}" >&2
    echo "Install the verified rendering stack with:" >&2
    echo "  ${python_bin} -m pip install -r ${project_dir}/requirements.txt" >&2
    exit 2
fi

cmake -S "${project_dir}" -B "${build_dir}" -DCMAKE_BUILD_TYPE=Release
cmake --build "${build_dir}" --parallel
ctest --test-dir "${build_dir}" --output-on-failure
cmake --build "${build_dir}" --target charts

"${build_dir}/deadlinelab" analyze \
    --input "${project_dir}/examples/robotics_synthetic.csv" \
    --policy rm \
    --horizon 200 \
    --report "${build_dir}/robotics-report.json"

echo "Demo complete."
echo "  Timeline: ${project_dir}/results/figures/robotics_timeline.png"
echo "  CLI report: ${build_dir}/robotics-report.json"
