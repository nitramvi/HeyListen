# Copyright (C) 2026 Sacrappy

"""RESCUE8: the recorder table of the 0x83647b20 unit (host/hl_b2r8_rec.h), game-free; also that the gate file wires the switch and the placeholder gate.

python -I -B tests/test_b2r8_rec.py [--cc clang]
"""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="clang")
    args = parser.parse_args()
    src = (ROOT / "host/hl_b2r8.c").read_text(encoding="utf-8")
    for part in ('HL_GATE(83647b20, "', "HL_B2R8_REC", "hl_gate_on_83647b20 = rec_on", "return 0;"):
        if part not in src:
            raise SystemExit("FAIL: host/hl_b2r8.c lacks: " + part)
    with tempfile.TemporaryDirectory(prefix="hl-b2r8-rec-") as temp:
        exe = Path(temp) / ("t.exe" if os.name == "nt" else "t")
        subprocess.run([args.cc, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-I" + str(ROOT / "host"), str(ROOT / "tests/hl_b2r8_rec_test.c"), "-o", str(exe)], check=True)
        r = subprocess.run([str(exe)], timeout=60, capture_output=True, text=True)
        sys.stdout.write(r.stdout)
        if r.returncode:
            sys.stdout.write(r.stderr[-500:])
        return r.returncode


if __name__ == "__main__":
    sys.exit(main())
