# Copyright (C) 2026 Sacrappy

"""RESCUE2: the powf unit (0x85751000: host/hl_b2r2_body.h over native/src/math/PowfKernel.cpp) replayed against the REAL lifted function and the
game's real tables (oracle_lib.py: nothing of the game is kept in the repo). SKIP (success) without the lift or the dump. Also runs the mutation:
a table with one coefficient changed must make the replay report mismatches.

python -I -B tests/test_powf_oracle.py     (llvm-mingw clang first on PATH; TMP/TEMP on E:)
"""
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
    header = lift.header(lift.closure(["85751000"]))
    srcs = [ol.ROOT / "native/src/math/PowfKernel.cpp", ol.ROOT / "native/src/c/hl_b2r2.cpp"]
    rc = ol.build_and_run("powf_oracle", HERE / "powf_oracle_test.c", header, seg, srcs, [])
    if rc:
        return rc
    return ol.build_and_run("powf_oracle", HERE / "powf_oracle_test.c", header, seg, srcs, ["mutate"])


if __name__ == "__main__":
    sys.exit(main())
