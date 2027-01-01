# Copyright (C) 2026 Sacrappy

r"""hl/app/RecordStep.h (path A of 0x80210ae0's record update; NATIVE batch 2 rescue 10) against the REAL lifted function: random scenes (an owner with a table of
0x4c-byte records, an entity picking one by a signed byte, a dirty-mask style update of float fields) go through both; every byte the guest could have written (the
whole window but its stack frame) must agree after the native's stores are applied, and the callee-saved registers and d8 must come back as the epilogue leaves
them. Scenes where the guest reaches a callee (stubbed: the call jumps out of the function, indirect calls too) or faults on a record the scene does not build must be
declined by the native. The lifted text is copied at run time from the lift's work folder (HL_GEN, default E:\OOT\builder-work\sa\gen; HL_GEN_TEXT names more,
os.pathsep separated) into a temporary folder: nothing of the game stays in the repo. No lift, or no such function in it: SKIP, success.

python -I -B tests/test_record_oracle.py --cc <clang> --cxx <clang++> [--runs 20000]     (TMP/TEMP on E:; llvm-mingw's clang on PATH)
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
FUNC = "f_80210ae0"


def lifted(gen, name):
    head = "void %s(Ctx *__restrict A64_NOESC c) {\n" % name
    for p in sorted(gen.glob("code_*.c")):
        s = p.read_text(encoding="utf-8", errors="replace")
        i = s.find("\n" + head)
        if i >= 0:
            m = re.compile(r"^void f_[0-9a-f]{8}\(Ctx \*__restrict", re.M).search(s, i + len(head) + 1)
            text = s[i + 1:(m.start() if m else len(s))]
            return re.sub(r"^.*/\* hl gate [0-9a-f]{8} \*/\n", "", text, flags=re.M)
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="clang")
    parser.add_argument("--cxx", default="clang++")
    parser.add_argument("--runs", type=int, default=20000)
    parser.add_argument("--src", default=None, help="another RecordStep.cpp (mutants)")
    parser.add_argument("--seed", default="1")
    args = parser.parse_args()
    if os.name != "nt":
        print("SKIP: the oracle maps the guest window with VirtualAlloc")
        return 0
    gen = Path(os.environ.get("HL_GEN", r"E:\OOT\builder-work\sa\gen"))
    if not gen.is_dir():
        print("SKIP: no lift work folder (HL_GEN)")
        return 0
    main_text = None
    for d in [gen] + [Path(x) for x in os.environ.get("HL_GEN_TEXT", "").split(os.pathsep) if x]:
        main_text = lifted(d, FUNC) if d.is_dir() else None
        if main_text:
            break
    if main_text is None or not (gen / "a64_suyu.c").exists() or not (gen / "a64_fpx.h").exists():
        print("SKIP: %s or the lift's runtime is not in that lift" % FUNC)
        return 0
    kit = ROOT / "third_party/a64-kit/rt"
    nat = ROOT / "native"
    flags = ["-O1", "-march=x86-64-v3", "-ffp-contract=off", "-w", "-DA64_NAT_NO_FOLLOW"]
    with tempfile.TemporaryDirectory(prefix="hl-record-") as temp:
        temp = Path(temp)
        (temp / "f_80210ae0.h").write_text(main_text, encoding="utf-8")
        inc = ["-I" + str(kit), "-I" + str(gen), "-I" + str(temp)]
        objs = []
        for src, name in ((gen / "a64_suyu.c", "suyu.o"), (ROOT / "tests/record_oracle_lift.c", "lift.o")):
            subprocess.run([args.cc, "-std=gnu11", *flags, *inc, "-c", str(src), "-o", str(temp / name)], check=True)
            objs.append(str(temp / name))
        exe = temp / "record_oracle.exe"
        kernel = args.src or str(nat / "src/app/RecordStep.cpp")
        subprocess.run([args.cxx, "-std=c++20", *flags, "-I" + str(nat / "include"), str(ROOT / "tests/record_oracle_drv.cpp"),
                        kernel, *objs, "-o", str(exe)], check=True)
        rc = 0
        for fz in (0, 1):   # FPCR.FZ off, then on
            r = subprocess.run([str(exe), str(args.runs), args.seed, str(fz)], timeout=900, capture_output=True, text=True)
            sys.stdout.write(r.stdout[-3000:])
            if r.returncode:
                sys.stdout.write(r.stderr[-500:])
            rc = rc or r.returncode
        return rc


if __name__ == "__main__":
    sys.exit(main())
