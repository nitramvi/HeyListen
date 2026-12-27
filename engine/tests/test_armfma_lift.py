# Copyright (C) 2026 Sacrappy

r"""hl/math/ArmFma.h (the total Arm FMADD of NATIVE batch 2 rescue 1) against the lift runtime's own exact FMADD (a64_suyu.c's recomp_fpe_fma32, from the lift
folder HL_GEN, default E:\OOT\builder-work\sa\gen): the same bits and FPSR flags (IXC apart) on 4 million operand triples, FZ off and on. Nothing of the game
is copied. No lift: SKIP, success.

python -I -B tests/test_armfma_lift.py [--cc clang] [--cxx clang++]     (TMP/TEMP on E:)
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
    parser.add_argument("--cxx", default="clang++")
    args = parser.parse_args()
    gen = Path(os.environ.get("HL_GEN", r"E:\OOT\builder-work\sa\gen"))
    if not (gen / "a64_suyu.c").exists() or not (gen / "a64_fpx.h").exists():
        print("SKIP: no lift runtime (HL_GEN)")
        return 0
    flags = ["-O1", "-march=x86-64-v3", "-ffp-contract=off", "-w", "-DA64_NAT_NO_FOLLOW"]
    inc = ["-I" + str(ROOT / "third_party/a64-kit/rt"), "-I" + str(gen)]
    with tempfile.TemporaryDirectory(prefix="hl-armfma-") as temp:
        temp = Path(temp)
        subprocess.run([args.cc, "-std=gnu11", *flags, *inc, "-c", str(gen / "a64_suyu.c"), "-o", str(temp / "suyu.o")], check=True)
        subprocess.run([args.cc, "-std=gnu11", *flags, *inc, "-c", str(ROOT / "tests/armfma_lift_cmp.c"), "-o", str(temp / "cmp.o")], check=True)
        subprocess.run([args.cxx, "-std=c++20", *flags, "-I" + str(ROOT / "native/include"), "-c", str(ROOT / "tests/armfma_lift_wrap.cpp"),
                        "-o", str(temp / "wrap.o")], check=True)
        exe = temp / "cmp.exe"
        subprocess.run([args.cxx, str(temp / "cmp.o"), str(temp / "wrap.o"), str(temp / "suyu.o"), "-o", str(exe)], check=True)
        r = subprocess.run([str(exe)], timeout=900, capture_output=True, text=True)
        sys.stdout.write(r.stdout[-2000:])
        return r.returncode


if __name__ == "__main__":
    sys.exit(main())
