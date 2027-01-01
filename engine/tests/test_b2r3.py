# Copyright (C) 2026 Sacrappy

"""Rescue-3 units (host/hl_r3_*.c) replayed against the REAL lifted text of their guest functions. The text is copied at run time from the lift's
work folder (HL_GEN, default E:\\OOT\\builder-work\\sa\\gen) into a temporary header: nothing of the game stays in the repo. No lift here: the test
says SKIP and succeeds. Each unit also runs its MUTANTS: a copy of the unit's source with one semantic change, which the replay must catch (the
test fails if a mutant is CLEAN).

python -I -B tests/test_b2r3.py [--cc clang] [--unit workloop] [--no-mutants]     (TMP/TEMP on E:)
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

# unit name -> (test file, unit file, guest functions to copy from the lift, mutants: (what, old text, new text))
UNITS = {
    "workloop": ("b2r3_workloop_test.c", "hl_r3_workloop.c", ["80049280"], [
        ("unsigned count compare", "(int32_t)(ticket - G32(list + 0x34)) >= 0", "ticket >= G32(list + 0x34)"),
        ("ticket past the size picks the last item", "ticket < size ? ticket : 0", "ticket < size ? ticket : size - 1"),
        ("wrapped argument", "arg = item + 16;", "arg = item + 8;"),
        ("claim step", "HLA_ADD, 1);\n    for", "HLA_ADD, 2);\n    for"),
        ("logical shift of the adjustment", "(uint64_t)((int64_t)adj >> 1)", "(adj >> 1)"),
        ("return address of a direct call", "lr = 0x80049350ULL; }", "lr = 0x80049354ULL; }"),
        ("callee frame", "const uint64_t fsp = esp - FRAME;", "const uint64_t fsp = esp - 64;"),
        ("the table slot of a virtual task", "fn = G64(G64(obj) + fn);", "fn = G64(G64(obj) + fn + 8);"),
        ("item size", "* 0x30);\n        uint64_t target", "* 0x28);\n        uint64_t target"),
    ]),
}


def lifted(gen, addrs):
    out = []
    for a in addrs:
        head = "void f_%s(Ctx *__restrict A64_NOESC c) {\n" % a
        text = None
        for p in sorted(gen.glob("code_*.c")):
            s = p.read_text(encoding="utf-8", errors="replace")
            i = s.find("\n" + head)
            if i >= 0:
                m = re.compile(r"^void f_[0-9a-f]{8}\(Ctx \*__restrict", re.M).search(s, i + len(head) + 1)
                text = s[i + 1:(m.start() if m else len(s))]
                break
        if text is None:
            return None
        # (the gates' lines are not part of the function the unit was written against)
        out.append(re.sub(r"^.*/\* hl gate [0-9a-f]{8} \*/\n", "", text, flags=re.M))
    return "\n".join(out)


def build_and_run(cc, temp, test, unit_src, tag, timeout=600):
    exe = temp / ("t_%s.exe" % tag if os.name == "nt" else "t_" + tag)
    cmd = [cc, "-std=gnu11", "-O1", "-Wall", "-Wno-unused-function", "-Wno-unused-variable", "-Wno-unused-but-set-variable", "-Wno-unused-label",
           "-D_CRT_SECURE_NO_WARNINGS", "-DHL_REPLAY_TEST", "-DA64_STORE_LOG", "-DA64_LIFT_ATOMIC_LOG", "-I" + str(temp), "-I" + str(ROOT / "tests"), "-I" + str(temp / "host"),
           "-I" + str(ROOT / "host"), str(test), str(ROOT / "host/hl_replay.c"), "-o", str(exe)]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        return None, r.stderr[-1500:]
    try:
        r = subprocess.run([str(exe)], timeout=timeout, capture_output=True, text=True)
    except subprocess.TimeoutExpired:
        return 99, "timeout (a mutant that loops is caught too)"
    return r.returncode, (r.stdout + r.stderr)[-2500:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="clang")
    parser.add_argument("--unit", default="all")
    parser.add_argument("--no-mutants", action="store_true")
    args = parser.parse_args()
    gen = Path(os.environ.get("HL_GEN", r"E:\OOT\builder-work\sa\gen"))
    if not gen.is_dir():
        gen = Path("/mnt/e/OOT/builder-work/sa/gen")
    if not gen.is_dir():
        print("SKIP: no lift work folder (HL_GEN)")
        return 0
    import rtgen
    bad = 0
    for name, (test, unit, addrs, mutants) in UNITS.items():
        if args.unit not in ("all", name):
            continue
        text = lifted(gen, addrs)
        if text is None:
            print("SKIP %s: a function of it is not in that lift" % name)
            continue
        with tempfile.TemporaryDirectory(prefix="hl-r3-test-") as t:
            temp = Path(t)
            (temp / "hl_r3_gen.h").write_text(text, encoding="utf-8")
            (temp / "hl_alog.h").write_text(rtgen.ALOG_OVERRIDE, encoding="utf-8")
            (temp / "host").mkdir()
            src = (ROOT / "host" / unit).read_text(encoding="utf-8")
            # the test includes ../host/<unit>: the clean source and, for a mutant, a copy of the whole test beside its mutated unit
            code, out = build_and_run(args.cc, temp, ROOT / "tests" / test, None, "clean")
            sys.stdout.write("[%s] %s" % (name, out if code is not None else "BUILD FAILED\n" + out) + "\n")
            if code != 0:
                bad += 1
            if args.no_mutants:
                continue
            for what, old, new in mutants:
                if src.count(old) < 1:
                    print("[%s] MUTANT NOT APPLICABLE (%s): pattern not found" % (name, what))
                    bad += 1
                    continue
                mtest = (ROOT / "tests" / test).read_text(encoding="utf-8").replace('#include "../host/%s"' % unit, '#include "host/%s"' % unit)
                (temp / "host" / unit).write_text(src.replace(old, new), encoding="utf-8")
                (temp / "mutant_test.c").write_text(mtest, encoding="utf-8")
                code, out = build_and_run(args.cc, temp, temp / "mutant_test.c", None, "mut", 40)
                if code is None:
                    print("[%s] mutant '%s': BUILD FAILED\n%s" % (name, what, out))
                    bad += 1
                elif code == 0:
                    print("[%s] mutant '%s': SURVIVED (the replay did not catch it)" % (name, what))
                    bad += 1
                else:
                    print("[%s] mutant '%s': caught" % (name, what))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
