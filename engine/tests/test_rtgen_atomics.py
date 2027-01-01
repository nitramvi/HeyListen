# Copyright (C) 2026 Sacrappy

"""REPLAY2, game-free: nx2/rtgen.py's atomic and indirect-call hooks for the write-log replay. The generated runtime (a64.h, a64_rt.c) is made twice, with
RX_STORE_LOG unset and set: every hook must be in a64_rt.c as a macro that is nothing without A64_STORE_LOG, the indirect-call hook (a64_slog_icall) must be
in a64.h only for the check build's generation, and a normal generation must not mention it. Needs the a64-kit in third_party.

python -I -B tests/test_rtgen_atomics.py
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def gen(out, check):
    env = dict(os.environ)
    env.pop("RX_STORE_LOG", None)
    if check:
        env["RX_STORE_LOG"] = "1"
    code = "import sys; sys.path.insert(0, %r); import rtgen; rtgen.write(%r)" % (str(ROOT / "nx2"), str(out))
    subprocess.run([sys.executable, "-I", "-c", code], check=True, env=env)
    return (out / "a64.h").read_text(encoding="utf-8"), (out / "a64_rt.c").read_text(encoding="utf-8")


def main():
    with tempfile.TemporaryDirectory(prefix="hl-rtgen-test-") as temp:
        temp = Path(temp)
        h_off, c_off = gen(temp / "off", False)
        h_on, c_on = gen(temp / "on", True)
    fails = []

    def need(cond, what):
        if not cond:
            fails.append(what)
    for name, c in (("normal", c_off), ("check", c_on)):
        need(c.count("A64_ALOG(") == 5, name + ": a64_rt.c has the five exclusive hooks (ldxr, stxr, ldxp, stxp, clrex)")
        need("A64_ALOG(0, addr, size, v, 0);" in c and "A64_ALOG(ok ? 1 : 2, addr, size, c->excl_lo, value);" in c, name + ": ldxr and stxr hooks")
    for name, h in (("normal", h_off), ("check", h_on)):
        need("#define A64_ALOG(kind, a, n, old, nw) ((void)0)" in h, name + ": A64_ALOG is nothing without A64_STORE_LOG")
        need("void a64_slog_atomic(" in h, name + ": declared under A64_STORE_LOG")
    need("a64_slog_icall" not in h_off, "a normal generation has no indirect-call replay hook")
    need("if (a64_slog_icall(c, a64_ict_)) break;" in h_on, "the check generation's A64_ICALL asks the replay first")
    need(h_on.count("a64_slog_icall(c, a64_ict_)") == 2, "A64_ICALL and A64_IJUMP both")
    need("a64_slog_call(a64_ict_);" in h_on, "the call-out recorder (SUBSYS2) is still called")
    if fails:
        print("FAIL:\n  " + "\n  ".join(fails))
        return 1
    print("OK: rtgen atomic and indirect-call hooks")
    return 0


if __name__ == "__main__":
    sys.exit(main())
