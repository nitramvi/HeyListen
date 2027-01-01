"""The process's memory leaves the working set once at the title on an integrated GPU (gpu/vk/start_trim.h, RX_VK_START_TRIM):
the rule (tests/start_trim_test.cpp) and its wiring in vk_draw.cpp.
python -I -B tests/test_start_trim.py [--cxx c++]
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
sys.path.insert(0, str(Path(__file__).resolve().parent))   # (tests/srccut.py: python -I leaves this folder off the path)
from srccut import block   # noqa: E402

RUN_ALL_ARGS = ["--cxx", "{cxx}"]

ROOT = Path(__file__).resolve().parents[1]


def check_sources():
    draw = (ROOT / "gpu" / "vk" / "vk_draw.cpp").read_text(encoding="utf-8")
    problems = []
    if '#include "start_trim.h"' not in draw:
        problems.append("vk_draw.cpp does not include start_trim.h")
    later = block(draw, "void start_trim_later() {")
    if 'getenv("RX_VK_START_TRIM")' not in later or "start_trim::worth(" not in later or "K32EmptyWorkingSet" not in later \
            or "start_trim::scope(" not in later or "VirtualUnlock(" not in later:
        problems.append("start_trim_later does not ask RX_VK_START_TRIM and start_trim::worth")
    fin = block(draw, "void precompile_finished(Pre* pre) {")
    if "start_trim_later()" not in fin or "!pre->background" not in fin:
        problems.append("precompile_finished does not start it, or does so in play")
    return problems


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default=os.environ.get("CXX", "c++"))
    args = parser.parse_args()
    cxx = shutil.which(args.cxx)
    if not cxx:
        raise SystemExit("C++ compiler not found: " + args.cxx)
    problems = check_sources()
    with tempfile.TemporaryDirectory(prefix="start-trim-") as folder:
        exe = Path(folder) / "t"
        r = subprocess.run([cxx, "-std=c++17", "-O0", "-Wall", "-Wextra", "-Werror", str(ROOT / "tests" / "start_trim_test.cpp"),
                            "-o", str(exe)], capture_output=True, text=True, timeout=120)
        if r.returncode:
            raise SystemExit("FAIL: start_trim_test.cpp does not compile\n" + r.stdout + r.stderr)
        r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
        print(r.stdout, end="")
        if r.returncode:
            problems.append("start_trim_test failed")
    if problems:
        raise SystemExit("FAIL:\n  " + "\n  ".join(problems))
    print("PASS: the memory leaves the working set once, at the title, on an integrated GPU")


if __name__ == "__main__":
    main()
