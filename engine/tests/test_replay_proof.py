# Copyright (C) 2026 Sacrappy

"""REPLAY2 proof unit: host/hl_replay_proof.c (guest 0x81920000) replayed against the REAL lifted text of that function. The text is copied at run time
from the lift's work folder (HL_GEN, default E:\\OOT\\builder-work\\sa\\gen) into a temporary header: nothing of the game stays in the repo. No lift here:
the test says SKIP and succeeds. Also prints the gate hash of that lift next to the one in the unit.

python -I -B tests/test_replay_proof.py [--cc gcc]     (TMP/TEMP on E:)
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "nx2"), str(ROOT / "third_party/a64-kit/lift")]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="gcc")
    args = parser.parse_args()
    gen = Path(os.environ.get("HL_GEN", r"E:\OOT\builder-work\sa\gen"))
    if not gen.is_dir():
        gen = Path("/mnt/e/OOT/builder-work/sa/gen")
    if not gen.is_dir():
        print("SKIP: no lift work folder (HL_GEN)")
        return 0
    head = "void f_81920000(Ctx *__restrict A64_NOESC c) {\n"
    text = None
    for p in sorted(gen.glob("code_*.c")):
        s = p.read_text(encoding="utf-8", errors="replace")
        i = s.find("\n" + head)
        if i >= 0:
            m = re.compile(r"^void f_[0-9a-f]{8}\(Ctx \*__restrict", re.M).search(s, i + len(head) + 1)
            text = s[i + 1:(m.start() if m else len(s))]
            break
    if text is None:
        print("SKIP: f_81920000 is not in that lift")
        return 0
    import rtgen
    with tempfile.TemporaryDirectory(prefix="hl-proof-test-") as temp:
        temp = Path(temp)
        # (the gates' lines are not part of the function the unit was written against)
        text = re.sub(r"^.*/\* hl gate [0-9a-f]{8} \*/\n", "", text, flags=re.M)
        (temp / "hl_proof_gen.h").write_text(text, encoding="utf-8")
        (temp / "hl_alog.h").write_text(rtgen.ALOG_OVERRIDE, encoding="utf-8")
        exe = temp / ("proof.exe" if os.name == "nt" else "proof")
        subprocess.run([args.cc, "-std=gnu11", "-O1", "-Wall", "-Wno-unused-function", "-Wno-unused-variable", "-Wno-unused-but-set-variable", "-DHL_REPLAY_TEST",
                        "-DA64_STORE_LOG", "-DA64_LIFT_ATOMIC_LOG", "-I" + str(temp), "-I" + str(ROOT / "tests"), "-I" + str(ROOT / "host"),
                        str(ROOT / "tests/hl_replay_proof_test.c"), str(ROOT / "host/hl_replay.c"), "-o", str(exe)], check=True)
        r = subprocess.run([str(exe)], timeout=300, capture_output=True, text=True)
        sys.stdout.write(r.stdout[-2500:])
        if r.returncode:
            sys.stdout.write(r.stderr[-500:])
        return r.returncode


if __name__ == "__main__":
    sys.exit(main())
