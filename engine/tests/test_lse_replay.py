# Copyright (C) 2026 Sacrappy

"""REPLAY2, game-free: the game's lifted LSE atomics (nx2/insn.py lse() and cas(): __atomic_fetch_add/or/and, __atomic_exchange_n,
__atomic_compare_exchange_n) under the write-log replay. The emission is made by insn.py itself (a differential test of the lift's text against
nx2/rtgen.py's ALOG_OVERRIDE, the macros the check build's lifted chunks compile with): tests/hl_lse_replay_test.c compiles both and replays natives that
use hl_replay_atomic_*. Also: the lift's text is NOT changed by the override (the emission must still be the plain builtins).

python -I -B tests/test_lse_replay.py [--cc gcc]     (TMP/TEMP on E:)
"""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "nx2"), str(ROOT / "third_party/a64-kit/lift")]
import insn      # noqa: E402
import rtgen     # noqa: E402


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="gcc")
    args = parser.parse_args()
    # x0 = the address, x1 = Rs, x2 = Rt; size 32 bits; LDADD / LDSET / LDCLR / SWP (o3 = 1) / CAS
    forms = {
        "em_ldadd": insn.lse(0xB8200000 | (1 << 16) | (0 << 5) | 2),
        "em_ldset": insn.lse(0xB8203000 | (1 << 16) | (0 << 5) | 2),
        "em_ldclr": insn.lse(0xB8201000 | (1 << 16) | (0 << 5) | 2),
        "em_swp": insn.lse(0xB8208000 | (1 << 16) | (0 << 5) | 2),
        "em_cas": insn.cas(0x88A07C00 | (1 << 16) | (0 << 5) | 2),
    }
    for name, text in forms.items():
        if text is None or "__atomic_" not in text:
            raise SystemExit("FAIL: %s: insn.py gave no atomic builtin: %r" % (name, text))
        if "A64_AFETCH" in text or "A64_ALOG" in text:
            raise SystemExit("FAIL: %s: the lift's text must stay the plain builtin" % name)
    with tempfile.TemporaryDirectory(prefix="hl-lse-test-") as temp:
        temp = Path(temp)
        (temp / "hl_lse_gen.h").write_text("".join("static void %s(Ctx *c) { %s }\n" % (n, t) for n, t in forms.items()), encoding="utf-8")
        (temp / "hl_alog.h").write_text(rtgen.ALOG_OVERRIDE, encoding="utf-8")
        exe = temp / ("hl_lse_replay_test.exe" if os.name == "nt" else "hl_lse_replay_test")
        subprocess.run([args.cc, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Wno-unused-function", "-DHL_REPLAY_TEST", "-DA64_STORE_LOG", "-DA64_LIFT_ATOMIC_LOG",
                        "-I" + str(temp), "-I" + str(ROOT / "tests"), "-I" + str(ROOT / "host"), str(ROOT / "tests/hl_lse_replay_test.c"),
                        str(ROOT / "host/hl_replay.c"), "-o", str(exe)], check=True)
        r = subprocess.run([str(exe)], timeout=120, capture_output=True, text=True)
        sys.stdout.write(r.stdout[-1500:])
        if r.returncode:
            sys.stdout.write(r.stderr[-500:])
            return r.returncode
        # without A64_LIFT_ATOMIC_LOG (a normal build, the runtime, the host) the override must not be seen: the same file compiles with no replay events
        (temp / "n.c").write_text('#define A64_MEM rt_mem\n#define A64_PTR(a) (A64_MEM + (uint64_t)(a))\n#define A64_MARK(a, n) ((void)(a), (void)(n))\n'
                                  '#include <stdint.h>\n#include <stdio.h>\ntypedef struct { uint64_t x[32]; } Ctx;\nuint8_t *rt_mem;\n#include "hl_alog.h"\n#include "hl_lse_gen.h"\n'
                                  'int main(void) { static uint8_t m[64]; rt_mem = m; Ctx c = {{0}}; c.x[0] = 8; c.x[1] = 3; em_ldadd(&c); em_ldadd(&c); return !(m[8] == 6); }\n',
                                  encoding="utf-8")
        subprocess.run([args.cc, "-std=gnu11", "-O1", "-Wno-everything", "-I" + str(temp), str(temp / "n.c"), "-o", str(temp / "n.exe")], check=True)
        if subprocess.run([str(temp / "n.exe")], timeout=60).returncode:
            raise SystemExit("FAIL: the lifted atomic text does not work without the override")
    print("OK: lift text is the plain builtin, and a build without the override runs it")
    return 0


if __name__ == "__main__":
    sys.exit(main())
