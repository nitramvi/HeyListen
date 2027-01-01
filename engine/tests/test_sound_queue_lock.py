"""The sound stop queue's adder runs with the queue's own mutex held (host/hl_sound_queue.c; no game/GPU).

The crash entering adult Lost Woods (longshot 0bedaaad3): f_833316a0 appended to a queue its update was walking, without the
mutex at the module's +0x30. The file is compiled with the wrap registry (host/hl_wrap.c's own call order, stubbed) and a
counting mutex: held during the adder, let go after it by the same address although the adder changed x0, none taken for a
null module, and nothing registered with HOS_SOUND_QUEUE_LOCK=0.

python -I -B tests/test_sound_queue_lock.py [--cc gcc]
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]

HOST = r'''
#pragma once
#include <stdint.h>
typedef struct { uint64_t x[31]; } Ctx;
#define HL_WRAP_HOOK(addr, hash) extern const int hl_wrap_hook_##addr
void hos_log(const char *fmt, ...);
int hos_guest_mutex_lock(uint64_t guest, Ctx *c);
void hos_guest_mutex_unlock(uint64_t guest);
'''
MAIN = r'''
#include "hl_host.h"
#include "hl_wrap.h"
#include <stdio.h>
#include <string.h>
#define FAIL(...) do { fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); return 1; } while (0)
static HlWrapFn before, after;
static uint64_t at, held;
static int depth, busy, logged;
int hl_wrap_register(uint64_t addr, HlWrapFn b, HlWrapFn a, void *user) { (void)user; at = addr, before = b, after = a; return 1; }
void hos_log(const char *fmt, ...) { (void)fmt; logged++; }
int hos_guest_mutex_lock(uint64_t guest, Ctx *c) { (void)c; held = guest, depth++; return busy; }
void hos_guest_mutex_unlock(uint64_t guest) { if (guest != held) depth = 99; depth--; }
int main(int argc, char **argv) {
    (void)argv;
    if (argc > 1) return before || after || at;   /* (HOS_SOUND_QUEUE_LOCK=0) */
    if (at != 0x833316a0ULL || !before || !after) FAIL("the adder is not wrapped");
    Ctx c;
    HlWrapCall k;
    memset(&c, 0, sizeof c), memset(&k, 0, sizeof k);
    k.arg[0] = 0x1000;
    before(&c, &k);
    if (depth != 1 || held != 0x1030) FAIL("the queue's mutex is not held in the adder (%d, %#llx)", depth, (unsigned long long)held);
    c.x[0] = 7, k.arg[0] = 7, k.result = 7;
    after(&c, &k);
    if (depth || logged) FAIL("the mutex is not let go after the adder, or a free lock was logged");
    memset(&k, 0, sizeof k);
    before(&c, &k), after(&c, &k);
    if (depth || held != 0x1030) FAIL("a mutex was taken for a null module");
    busy = 1;
    for (int i = 0; i < 5; i++) memset(&k, 0, sizeof k), k.arg[0] = 0x1000, before(&c, &k), after(&c, &k);
    if (depth || logged != 3) FAIL("5 contended adds: %d lines (want the 1st, 2nd and 4th)", logged);
    puts("ok");
    return 0;
}
'''


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--cc", default="gcc")
    cc = shutil.which(p.parse_args().cc)
    if not cc:
        print("SKIP: no C compiler")
        return
    src = (ROOT / "host" / "hl_sound_queue.c").read_text(encoding="utf-8")
    wrap = (ROOT / "host" / "hl_wrap.h").read_text(encoding="utf-8").replace('#include "hos.h"', '#include "hl_host.h"')
    with tempfile.TemporaryDirectory(prefix="sound-queue-") as tmp:
        d = Path(tmp)
        for name, text in (("hl_host.h", HOST), ("hl_wrap.h", wrap), ("q.c", src), ("t.c", MAIN)):
            (d / name).write_text(text, encoding="utf-8")
        exe = d / "t"
        subprocess.run([cc, "-std=gnu11", "-Wall", "-O1", str(d / "q.c"), str(d / "t.c"), "-o", str(exe)], check=True)
        env = {k: v for k, v in os.environ.items() if k != "HOS_SOUND_QUEUE_LOCK"}
        subprocess.run([str(exe)], check=True, timeout=30, env=env)
        subprocess.run([str(exe), "off"], check=True, timeout=30, env=dict(env, HOS_SOUND_QUEUE_LOCK="0"))
    print("PASS: the sound stop queue's adder holds the queue's mutex")


if __name__ == "__main__":
    main()
