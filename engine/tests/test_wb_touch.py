# Copyright (C) 2026 Sacrappy

"""Compile and run the write-back put off until the CPU touches the page (gpu/vk/wb_touch.h; no game/GPU) and check that vk_memory.cpp
wires it as designed (MEM1, RX_VK_WB_TOUCH, RX_VK_WB_OWN_STAMP)."""
import argparse
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def check_source():
    mem = (ROOT / "gpu/vk/vk_memory.cpp").read_text(encoding="utf-8")
    for needle in ('#include "wb_touch.h"',
                   'getenv("RX_VK_WB_TOUCH")',
                   'wb_touch::on(getenv("RX_VK_WB_TOUCH"))',   # (default on; the switch is the off switch)
                   'getenv("RX_VK_WB_OWN_STAMP")',
                   'getenv("RX_VK_WB_TOUCH_PROMOTE")',
                   'getenv("RX_VK_WB_TOUCH_WINDOW")',
                   'getenv("RX_VK_WB_TOUCH_WAIT_MS")',
                   # the sync's "CPU wrote it lately" ignores the GPU's own stamps
                   "wb_touch::cpu_wrote(true, pg, own, wb_own_stamp_on())",
                   "const uint32_t quiet = touch ? touch_quiet : wbl_quiet_frames();",
                   'atoi(getenv("RX_VK_WB_TOUCH_QUIET"))) : wbl_quiet_frames();',
                   'getenv("RX_VK_WB_TOUCH_LEARN_KB")',
                   # the handler settles before the page is given back, and steps over a page kept armed
                   "if (wbt_switch()) return wbt_fault(e, gp, g, pg, host_page);",
                   "if (r->ExceptionCode == EXCEPTION_SINGLE_STEP) return wbt_single_step(e);",
                   # no page waits unguarded
                   "if (!wbl_guard_arm(p, f, l)) {",
                   "wb_touch::keep_after_arm(page_gen(page0 + pg), p.wbl_gen[pg], marked)",
                   # the settle copies into the import and gives back only what its writer had done
                   "vkCmdCopyBuffer(cmd, pc.mirror, pc.buffer, 1, &r);",
                   "if (!wb_touch::settled(pg.val, sent)) {",
                   "sent = vk_timeline_signal_sent();",
                   # taken pages stay armed until their copy is done
                   "wbt_armed.push_back({p.lo, p.hi, out[i].first, out[i].second, kWbtUnset});",
                   "if (wbt_on() && !wbt_armed.empty()) wbt_armed_release(mem_completed, 0, 0);"):
        if needle not in mem:
            raise SystemExit("vk_memory.cpp no longer has: " + needle)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default="g++")
    args = parser.parse_args()
    check_source()
    with tempfile.TemporaryDirectory(prefix="wb-touch-") as tmp:
        exe = Path(tmp) / "wb-touch.exe"
        subprocess.run([args.cxx, "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror",
                        str(ROOT / "tests/test_wb_touch.cpp"), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    main()
