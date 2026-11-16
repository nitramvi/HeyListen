"""BRA's .DIV/.CONV convergence modes (the offset's two low bits) and CALL.REL.NOINC in the capture: before, the mode
bits read as a misaligned target, so those programs were dropped. Compiles tests/lower_branch_modes_test.cpp against the
real capture and lowering headers; no game, GPU or SDK.

python -I -B tests/test_lower_branch_modes.py [--cxx clang++]
"""
import argparse
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--cxx", default="clang++")
    a = p.parse_args()
    with tempfile.TemporaryDirectory(prefix="lower-branch-modes-") as tmp:
        exe = Path(tmp) / "lower_branch_modes_test"
        # (the lowering header is not warning-clean; nx2/lower_test.py builds it with -Wno-everything as well)
        subprocess.run([a.cxx, "-std=c++20", "-O1", "-w",
                        "-I" + str(ROOT / "gpu/vk/eden"), "-I" + str(ROOT / "gpu/vk/compat"),
                        str(ROOT / "tests/lower_branch_modes_test.cpp"), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    main()
