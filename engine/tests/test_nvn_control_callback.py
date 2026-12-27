"""A recording that finds no control memory left asks the game for more (Mario Tennis Fever).

Camelot's engine starts its material recorders with 256 bytes of control memory and grows them in the command buffer's
memory callback. It keeps a null handle for a recording whose memory use did not grow, so without the call every
recording past the fourth is lost. ctl_memory_event is compiled from host/nvn_native.c with a stand-in for the guest call.

python tests/test_nvn_control_callback.py [--cc clang] [--source host/nvn_native.c]
"""
import argparse
import importlib.util
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]

FIXTURE = r'''#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
typedef struct { uint64_t x[32]; } Ctx;
typedef struct { uint64_t cb, cb_data, cb_off, ctl, ctl_size, ctl_used; } nvn_cmd;
typedef long LONG;
#define InterlockedIncrement(p) (++*(p))
enum { NVN_CB_NO_COMMAND = 1, NVN_CB_NO_CONTROL = 2 };
static void hos_log(const char *format, ...) { (void)format; }
static nvn_cmd *cmd;
static int calls;
static uint64_t asked;
static void a64_icall(Ctx *c, uint64_t fn) {   /* the game's callback: twice the memory, by AddControlMemory */
    if (fn != 0x1234 || c->x[0] != 0x5000 || c->x[1] != 1 || c->x[3] != 0x77) exit(2);
    calls++, asked = c->x[2];
    cmd->ctl_size = cmd->ctl_size ? cmd->ctl_size * 2 : 256, cmd->ctl_used = 0;
    for (int i = 0; i < 31; i++) c->x[i] = 0xdead;
}
'''
MAIN = r'''
static void end(Ctx *c, nvn_cmd *o) {   /* EndRecording's accounting */
@CHECK@
    o->ctl_used += CTL_PER_RECORDING;
}
#define REQUIRE(e) do { if (!(e)) { fprintf(stderr, "FAIL: %s\n", #e); return 1; } } while (0)
int main(void) {
    nvn_cmd o = {.cb = 0x1234, .cb_data = 0x77, .ctl = 0x9000, .ctl_size = 256};
    Ctx c = {{0}};
    cmd = &o;
    c.x[0] = 0x5000, c.x[30] = 0x4444;
    for (int i = 0; i < 4; i++) end(&c, &o);
    REQUIRE(calls == 0 && o.ctl_used == 256);
    end(&c, &o);
    REQUIRE(calls == 1 && asked == 64 && o.ctl_size == 512 && o.ctl_used == 64);
    REQUIRE(c.x[0] == 0x5000 && c.x[30] == 0x4444);
    o.ctl_size = o.ctl_used = 0;
    end(&c, &o);
    REQUIRE(calls == 2 && asked == 256 && o.ctl_used == 64);
    o.ctl_used = o.ctl_size, o.cb_off = NVN_CB_NO_CONTROL;
    end(&c, &o);
    REQUIRE(calls == 2);
    o.cb_off = 0, o.cb = 0;
    end(&c, &o);
    REQUIRE(calls == 2);
    puts("PASS: control memory is asked for when a recording finds none left, and only then");
    return 0;
}
'''


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--cc", default="clang")
    p.add_argument("--source", type=Path, default=ROOT / "host" / "nvn_native.c")
    a = p.parse_args()
    spec = importlib.util.spec_from_file_location("null_pool_fixture", ROOT / "tests" / "test_nvn_null_pool.py")
    helpers = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(helpers)
    source = a.source.read_text(encoding="utf-8")
    end = helpers.block(source, "NV(nvnCommandBufferEndRecording)")
    check = end[end.index("    if (!o->ctl_size)"):end.index("    uint8_t *p = cmd_alloc")]
    if "o->ctl_used += CTL_PER_RECORDING;" not in end:
        raise SystemExit("EndRecording no longer counts CTL_PER_RECORDING")
    defines = "\n".join(l for l in source.splitlines() if l.startswith(("#define CTL_MIN_SIZE", "#define CTL_PER_RECORDING")))
    text = (FIXTURE + defines + "\n" + helpers.block(source, "static void ctl_memory_event(")
            + MAIN.replace("@CHECK@", check))
    with tempfile.TemporaryDirectory() as d:
        c, exe = Path(d) / "t.c", Path(d) / "t.exe"
        c.write_text(text, encoding="utf-8")
        subprocess.run([a.cc, "-std=gnu11", "-O2", "-Wall", "-Werror", str(c), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    main()
