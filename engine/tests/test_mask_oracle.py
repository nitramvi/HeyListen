# Copyright (C) 2026 Sacrappy

r"""hl/math/MaskKernels.h (0x835c1d10's query mask: stage 1 and the occlusion walk of stage 2; NATIVE batch 2 rescue 5) against the REAL lifted function: random
scenes (a record, objects with planes and rows, an occlusion object with level tables and cell grids) go through both, and the record page must agree byte for byte;
a native answer must never come with one of the two translated fillers (occlusion modes 1 and 2) reached. The lifted text is copied at run time from the lift's work
folder (HL_GEN, default E:\OOT\builder-work\sa\gen; HL_GEN_TEXT names more folders, os.pathsep separated, to search for the function) into a temporary folder:
nothing of the game stays in the repo. No lift, or no such function in it: SKIP, success.

python -I -B tests/test_mask_oracle.py --cc <clang> --cxx <clang++> [--runs 20000]     (TMP/TEMP on E:; llvm-mingw's clang)
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]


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
        main_text = lifted(d, "f_835c1d10") if d.is_dir() else None
        if main_text:
            break
    if main_text is None or not (gen / "a64_suyu.c").exists() or not (gen / "a64_fpx.h").exists():
        print("SKIP: f_835c1d10 or the lift's runtime is not in that lift")
        return 0
    kit = ROOT / "third_party/a64-kit/rt"
    nat = ROOT / "native"
    flags = ["-O1", "-march=x86-64-v3", "-ffp-contract=off", "-w", "-DA64_NAT_NO_FOLLOW"]
    with tempfile.TemporaryDirectory(prefix="hl-mask-") as temp:
        temp = Path(temp)
        (temp / "f_835c1d10.h").write_text(main_text, encoding="utf-8")
        inc = ["-I" + str(kit), "-I" + str(gen), "-I" + str(temp)]
        objs = []
        for src, name in ((gen / "a64_suyu.c", "suyu.o"), (ROOT / "tests/mask_oracle_lift.c", "lift.o")):
            subprocess.run([args.cc, "-std=gnu11", *flags, *inc, "-c", str(src), "-o", str(temp / name)], check=True)
            objs.append(str(temp / name))
        exe = temp / "mask_oracle.exe"
        subprocess.run([args.cxx, "-std=c++20", *flags, "-I" + str(nat / "include"), str(ROOT / "tests/mask_oracle_drv.cpp"),
                        str(nat / "src/math/MaskKernels.cpp"), *objs, "-o", str(exe)], check=True)
        rc = 0
        for fz in (0, 1):   # FPCR.FZ off, then on (the host's MXCSR flush flags follow it around the lifted call)
            r = subprocess.run([str(exe), str(args.runs), "1", str(fz)], timeout=900, capture_output=True, text=True)
            sys.stdout.write(r.stdout[-2500:])
            if r.returncode:
                sys.stdout.write(r.stderr[-500:])
            rc = rc or r.returncode
        return rc


if __name__ == "__main__":
    sys.exit(main())
