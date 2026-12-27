# Copyright (C) 2026 Sacrappy

"""RESCUE6: the EPA unit (0x8173b340: host/hl_epa_body.h) replayed against the REAL lifted function and its helpers (0x81738fa0 GJK, 0x8173a220, 0x8173a5c0,
0x8173ae00 and what they call), shapes mocked (tests/epa_oracle_test.c). SKIP (success) without the lift or the dump.

python -I -B tests/test_epa_oracle.py [trials]     (llvm-mingw clang first on PATH; TMP/TEMP on E:)
"""
import os
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import oracle_lib as ol   # noqa: E402


def main():
    gen = ol.find_gen()
    if gen is None or ol.find_rt(gen) is None:
        print("SKIP: no lift work folder (HL_GEN / HL_RT)")
        return 0
    seg = ol.image_segments()
    if seg is None:
        print("SKIP: no dump (OOT_EXEFS / OOT_DUMP)")
        return 0
    lift = ol.Lift(gen)
    header = lift.header(lift.closure(["8173b340"]))
    args = ["run", sys.argv[1] if len(sys.argv) > 1 else "20000"]
    rc = ol.build_and_run("epa_oracle", HERE / "epa_oracle_test.c", header, seg, [], args)
    for m in sys.argv[2:]:   # mutant ids (host/hl_epa_body.h EPA_MUT(n)), each must be found by the replay
        if rc:
            break
        os.environ["HL_ORACLE_CFLAGS"] = "-DEPA_MUTANT=" + m
        print("-- mutant", m)
        rc = ol.build_and_run("epa_oracle", HERE / "epa_oracle_test.c", header, seg, [], ["mutate" + m, "6000"])
        if rc & 0xffffffff >= 0xc0000000:   # (a mutated native can leave a state the translated helpers fault on: that is a find too)
            print("mutant %s: the program faulted (exit %#x): found" % (m, rc & 0xffffffff))
            rc = 0
    return rc


if __name__ == "__main__":
    sys.exit(main())
