# Copyright (C) 2026 Sacrappy

r"""The p14 range kernel (hl_b2p14_range, 0x8168d7c0) and the p06 clone kernel (hl/p06/Clone.h, 0x80561a20) against the REAL lifted functions: random worlds go through both and
the written memory (over a 0xAB pattern) and the range's result must agree byte for byte; the p10 scan's frame (the registers the emit is called with) is probed on the lifted 0x8027ce80. The lifted text is copied at run time from the lift's work folder (HL_GEN, default
E:\OOT\builder-work\sa\gen) into a temporary folder: nothing of the game stays in the repo. No lift, or a function missing in it: SKIP, success.

python -I -B tests/test_p14fix_oracle.py --cc <clang> --cxx <clang++> [--runs 20000]     (TMP/TEMP on E:; llvm-mingw's clang)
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
    texts = {a: lifted(gen, "f_" + a) for a in ("8168d7c0", "80561a20", "8027ce80")}
    if any(t is None for t in texts.values()) or not (gen / "a64_suyu.c").exists() or not (gen / "a64_fpx.h").exists():
        print("SKIP: f_8168d7c0, f_80561a20, f_8027ce80 or the lift's runtime is not in that lift")
        return 0
    kit = ROOT / "third_party/a64-kit/rt"
    nat = ROOT / "native"
    flags = ["-O1", "-march=x86-64-v3", "-ffp-contract=off", "-w", "-DA64_NAT_NO_FOLLOW"]
    with tempfile.TemporaryDirectory(prefix="hl-p14fix-") as temp:
        temp = Path(temp)
        for a, t in texts.items():
            (temp / ("f_%s.h" % a)).write_text(t, encoding="utf-8")
        inc = ["-I" + str(kit), "-I" + str(gen), "-I" + str(temp)]
        objs = []
        for src, name in ((gen / "a64_suyu.c", "suyu.o"), (ROOT / "tests/p14fix_oracle_lift.c", "lift.o")):
            subprocess.run([args.cc, "-std=gnu11", *flags, *inc, "-c", str(src), "-o", str(temp / name)], check=True)
            objs.append(str(temp / name))
        exe = temp / "p14fix_oracle.exe"
        subprocess.run([args.cxx, "-std=c++20", *flags, "-I" + str(nat / "include"), str(ROOT / "tests/p14fix_oracle_drv.cpp"),
                        str(nat / "src/math/RangeKernels.cpp"), str(nat / "src/c/hl_b2p14.cpp"), *objs, "-o", str(exe)], check=True)
        r = subprocess.run([str(exe), str(args.runs), "1"], timeout=900, capture_output=True, text=True)
        sys.stdout.write(r.stdout[-2500:])
        if r.returncode:
            sys.stdout.write(r.stderr[-500:])
        return r.returncode


if __name__ == "__main__":
    sys.exit(main())
