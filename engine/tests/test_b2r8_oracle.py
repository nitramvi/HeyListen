# Copyright (C) 2026 Sacrappy

"""RESCUE8: the body of the 0x83647b20 unit (host/hl_b2r8_body.h) replayed against the REAL lifted function over a made-up world (oracle_lib.py: nothing of the
game is kept in the repo). SKIP (success) without the lift or the dump. Then each mutant of the body must be found by the replay.

python -I -B tests/test_b2r8_oracle.py [--no-mutants]    (llvm-mingw clang first on PATH; TMP/TEMP on E:)
"""
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import oracle_lib as ol   # noqa: E402

MUTANTS = [1, 2, 3, 4, 5, 6, 7]
GATE_LINE = re.compile(r"^.*/\* hl gate [0-9a-f]{8} \*/\n", re.M)
CALL = re.compile(r"\bf_([0-9a-f]{8})\b")
MOCKED = {"851095f0", "85106270"}   # host functions the test mocks


def closure(lift, root):
    """The lift's functions reachable from root by direct calls, and the addresses the lift text calls that have no body in the code files (host functions)."""
    seen, missing, work = {}, set(), [root]
    while work:
        a = work.pop()
        if a in seen or a in missing:
            continue
        t = lift.index.get(a)
        if t is None:
            missing.add(a)
            continue
        seen[a] = GATE_LINE.sub("", t)
        work.extend(CALL.findall(seen[a]))
    return seen, missing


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
    funcs, missing = closure(lift, "83647b20")
    decls = "".join("void f_%s(Ctx *A64_NOESC);\n" % a for a in sorted(missing))
    # (a host function reached on a path the test world does not make: it must not run)
    stubs = "".join('void f_%s(Ctx *A64_NOESC c) { (void)c; fprintf(stderr, "oracle: unmocked host function %s\\n"); exit(2); }\n' % (a, a)
                    for a in sorted(missing - MOCKED))
    header = lift.header(funcs, decls + stubs)
    rc = ol.build_and_run("b2r8_oracle", HERE / "b2r8_oracle_test.c", header, seg, [], [])
    if rc:
        return rc
    if "--no-mutants" in sys.argv:
        return 0
    for m in MUTANTS:
        rc = ol.build_and_run("b2r8_oracle", HERE / "b2r8_oracle_test.c", header, seg, [], ["mutant", str(m)])
        if rc:
            return rc
    return 0


if __name__ == "__main__":
    sys.exit(main())
