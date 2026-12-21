# Copyright (C) 2026 Sacrappy
# Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

"""(heylisten-arc) The Insert menu's Games tab (gpu/vk/gamesmenu_core.h, gpu/vk/gamesmenu.cpp): recomps.ini read, hookshot_env.txt's
switches found and toggled one line at a time with every other byte kept, two presses to start another game or restore a backup,
and the backup and restore of a save folder made here.

python -I -B tests/test_gamesmenu_core.py [--cxx g++]
"""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default="g++")
    a = ap.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "gamesmenu_test.exe"
        subprocess.run([a.cxx, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-Wno-deprecated-declarations", "-O1",
                        "-o", str(exe), str(ROOT / "tests" / "gamesmenu_test.cpp")], check=True)
        r = subprocess.run([str(exe), str(Path(tmp) / "games")], capture_output=True, text=True)
        sys.stdout.write(r.stdout)
        if r.returncode:
            raise SystemExit("FAIL: gamesmenu_test: " + r.stderr.strip())


if __name__ == "__main__":
    main()
