# Copyright (C) 2026 Sacrappy

"""The generic write-log replay (host/hl_replay.c, docs/native-engine/replay.md), game-free: tests/hl_replay_test.c on made-up translated
functions that log their stores as the lift does and made-up natives (right, a byte off, a store outside the set, a callee-saved register,
FPSR, result registers, a decline, dead stack, the nesting rule, the control mode), built with -DHL_REPLAY_TEST -DA64_STORE_LOG; then the
HL_REPLAY list read from the environment ("all", a list with and without 0x, off); the shape of the wiring (HL_GATE declines while a replay
runs, a normal build has nothing); and that host/hl_integrate.c uses the module.

python -I -B tests/test_hl_replay.py [--cc gcc]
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
    parser.add_argument("--cc", default="gcc")
    args = parser.parse_args()
    host = (ROOT / "host/hl_host.h").read_text(encoding="utf-8")
    for part in ("if (hl_replay_nested_gate(0x##addr##ULL, c)) return 1; hl_replay_nested_note(); return 0; }", "defined(A64_STORE_LOG)"):
        if part not in host:
            raise SystemExit("FAIL: hl_host.h lacks: " + part)
    integ = (ROOT / "host/hl_integrate.c").read_text(encoding="utf-8")
    for part in ("HL_REPLAY_UNIT(replay_unit, 0x8003d320ULL", "hl_replay_gate(&replay_unit, c)", "hl_replay_store(a, p, n)"):
        if part not in integ:
            raise SystemExit("FAIL: hl_integrate.c does not use the module: " + part)
    if "do_replay" in integ:
        raise SystemExit("FAIL: hl_integrate.c still has its own replay")
    with tempfile.TemporaryDirectory(prefix="hl-replay-test-") as temp:
        exe = Path(temp) / ("hl_replay_test.exe" if os.name == "nt" else "hl_replay_test")
        subprocess.run([args.cc, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Wno-unused-function", "-DHL_REPLAY_TEST", "-DA64_STORE_LOG",
                        "-I" + str(ROOT / "tests"), "-I" + str(ROOT / "host"), str(ROOT / "tests/hl_replay_test.c"), str(ROOT / "host/hl_replay.c"),
                        "-o", str(exe)], check=True)
        runs = [("none", {}), ("list", {"HL_REPLAY": "0x8003d320,80000003"}), ("list", {"HL_REPLAY": "8003D320; 0x80000003 "}),
                ("all", {"HL_REPLAY": "all"}), ("off", {"HL_REPLAY": ""}), ("listctl", {"HL_REPLAY": "0x8003d320 80000003", "HL_REPLAY_CONTROL": "1"})]
        runs[4] = ("none", {"HL_REPLAY": ""})
        for how, env in runs:
            e = dict(os.environ)
            e.pop("HL_REPLAY", None)
            e.pop("HL_REPLAY_CONTROL", None)
            e.update(env)
            r = subprocess.run([str(exe), how], timeout=120, capture_output=True, text=True, env=e)
            sys.stdout.write(r.stdout[-1500:])
            if r.returncode:
                sys.stdout.write(r.stderr[-500:])
                return r.returncode
    # (a normal build: the header leaves nothing but a plain store)
    with tempfile.TemporaryDirectory(prefix="hl-replay-test-") as temp:
        src = Path(temp) / "n.c"
        src.write_text('#include "hl_replay.h"\nuint8_t *rt_mem;\nvoid hos_log(const char *f, ...) { (void)f; }\nint64_t hos_now_ns(void) { return 0; }\n'
                       'A64Fn hl_translated(uint64_t g) { (void)g; return 0; }\nint hl_supported_build(void) { return 1; }\n'
                       'static int nat(Ctx *c, void *u) { (void)c; (void)u; return 1; }\nHL_REPLAY_UNIT(u, 1, "u", nat, 0, 0, 0, 0, 0)\nHL_REPLAY_BOUNDS(bb, 0);\nHL_REPLAY_UNIT_B(u2, 2, "u2", nat, 0, 0, 0, 0, 0, bb)\n'
                       'int main(void) { static uint8_t m[16]; rt_mem = m; Ctx c; uint32_t v = 5; hl_replay_store(4, &v, 4);\n'
                       'uint32_t w = 10; memcpy(m + 8, &w, 4); uint64_t old = 0;\n'
                       'int atom = hl_replay_atomic_rmw(8, 4, HLA_ADD, 5) == 10 && hl_replay_atomic_cas(8, 4, 15, 20, &old) == 1 && old == 15 && hl_replay_atomic_load(8, 4) == 20;\n'
                       'return !(atom && m[4] == 5 && !hl_replay_wanted(&u) && !hl_replay_gate(&u, &c) && !HL_REPLAY_NESTED()); }\n', encoding="utf-8")
        exe = Path(temp) / ("n.exe" if os.name == "nt" else "n")
        subprocess.run([args.cc, "-std=gnu11", "-O1", "-Wall", "-DHL_REPLAY_TEST", "-I" + str(ROOT / "tests"), "-I" + str(ROOT / "host"), str(src),
                        str(ROOT / "host/hl_replay.c"), "-o", str(exe)], check=True)
        if subprocess.run([str(exe)], timeout=60).returncode:
            raise SystemExit("FAIL: a normal build's replay calls are not inert")
    print("OK: normal build inert")
    return 0


if __name__ == "__main__":
    sys.exit(main())
