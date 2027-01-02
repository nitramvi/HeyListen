# Copyright (C) 2026 Sacrappy

"""The textures' budget on an integrated GPU goes by the PC's RAM (HeyListen arc, 1 Jan 2027, gpu/vk/igpu_budget.h): 2560 MB as
before under 30 GB of RAM, 3584 MB from there. At 2560 MB a 32 GB MSI Claw 8 AI+ retired and remade Kokiri Forest's textures all the
time (the ground's 6144 x 6144 made again 22 times in ten minutes, a frame of 60-160 ms each time); igpu_budget.h has the numbers.

The extra over 2560 MB is given by the RAM available now (none under 1024 MB, taken back at once, given again after 600 presents
with room): two zones' textures alive at once left that PC 830-1100 MB at the old cap already.

The rule is compiled and asked; and, by the text, vk_texture.cpp takes its cap from it with the PC's total RAM and its available
RAM, and RX_VK_VRAM_MB still wins.

python -I -B tests/test_igpu_budget.py --cxx <compiler>
"""
import argparse
import pathlib
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent

PROGRAM = r"""
#include "igpu_budget.h"
#include <cstdio>
int main() {
    const uint64_t GB = 1ull << 30, MB = 1ull << 20;
    int fails = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); fails++; } } while (0)
    CHECK(igpu_budget::cap(0) == 2560 * MB);                       // (RAM not known: as before)
    CHECK(igpu_budget::cap(16 * GB) == 2560 * MB && igpu_budget::cap(24 * GB) == 2560 * MB);
    CHECK(igpu_budget::cap(30 * GB - 1) == 2560 * MB && igpu_budget::cap(30 * GB) == 3584 * MB);
    CHECK(igpu_budget::cap(31 * GB + 500 * MB) == 3584 * MB);      // (what a "32 GB" PC reports)
    CHECK(igpu_budget::cap(64 * GB) == 3584 * MB);
    // the extra by the RAM available now: none under 1024 MB, all of it from 2048 MB, steps of 128 MB; down at once, up after
    // 600 presents that would all have given more
    using igpu_budget::Room;
    using igpu_budget::room_step;
    const uint64_t top = 1024 * MB, UNKNOWN = ~0ull;
    Room r;
    CHECK(room_step(r, top, 3000, 10) == top);                     // (the first look: what the RAM gives)
    CHECK(room_step(r, top, 2048, 20) == top && room_step(r, top, 2047, 30) == 896 * MB);   // (down at once)
    CHECK(room_step(r, top, 900, 40) == 0 && room_step(r, top, 1024, 50) == 0 && room_step(r, top, 1151, 60) == 0);
    CHECK(room_step(r, top, 3000, 70) == 0 && room_step(r, top, 3000, 669) == 0);          // (room since 70: not yet)
    CHECK(room_step(r, top, 3000, 670) == top);                    // (600 presents with room)
    CHECK(room_step(r, top, 1288, 680) == 256 * MB);
    CHECK(room_step(r, top, 3000, 700) == 256 * MB && room_step(r, top, 1288, 900) == 256 * MB);   // (the room did not last)
    CHECK(room_step(r, top, 3000, 1000) == 256 * MB && room_step(r, top, 1488, 1300) == 256 * MB); // (more all along, since 1000)
    CHECK(room_step(r, top, 1588, 1600) == 512 * MB);              // (what the RAM gives then)
    CHECK(room_step(r, top, UNKNOWN, 1700) == 0);                  // (RAM not known: the base)
    Room z;
    CHECK(room_step(z, 0, 9000, 1) == 0 && room_step(z, 0, 9000, 5000) == 0);              // (a PC under 30 GB: no extra ever)
    Room u;
    CHECK(room_step(u, top, 1000, 0) == 0 && room_step(u, top, 4000, 0) == 0 && room_step(u, top, 4000, 601) == top);
    // the big uploaded textures stay: under two minutes unused, 512 MB of them at most, the RAM not nearly gone
    using igpu_budget::hold_big;
    CHECK(hold_big(220 * MB, true, 600, 220 * MB, 1100) && hold_big(16 * MB, true, 3599, 512 * MB, 768));
    CHECK(!hold_big(16 * MB - 1, true, 600, 220 * MB, 3000) && !hold_big(220 * MB, false, 600, 220 * MB, 3000));
    CHECK(!hold_big(220 * MB, true, 3600, 220 * MB, 3000) && !hold_big(220 * MB, true, 600, 512 * MB + 1, 3000));
    CHECK(!hold_big(220 * MB, true, 600, 220 * MB, 767) && !hold_big(220 * MB, true, 600, 220 * MB, UNKNOWN));
    // (the images of the big textures let go)
    using igpu_budget::big_spare_keeps; using igpu_budget::big_spare_goes;
    CHECK(big_spare_keeps(220 * MB, 512 * MB, 768) && !big_spare_keeps(16 * MB - 1, 512 * MB, 3000));
    CHECK(!big_spare_keeps(513 * MB, 512 * MB, 3000) && !big_spare_keeps(220 * MB, 0, 3000));
    CHECK(!big_spare_keeps(220 * MB, 512 * MB, 767) && !big_spare_keeps(220 * MB, 512 * MB, UNKNOWN));
    CHECK(!big_spare_goes(3599, 768) && big_spare_goes(3600, 3000) && big_spare_goes(1, 767) && big_spare_goes(1, UNKNOWN));
    if (!fails) std::printf("PASS the rule\n");
    return fails ? 4 : 0;
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default="g++")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        src = pathlib.Path(tmp) / "t.cpp"
        exe = pathlib.Path(tmp) / "t.exe"
        src.write_text(PROGRAM, encoding="utf-8")
        subprocess.run([args.cxx, "-std=c++17", "-O1", "-I", str(ROOT / "gpu/vk"), str(src), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
    tex = (ROOT / "gpu/vk/vk_texture.cpp").read_text(encoding="utf-8").replace("\r\n", "\n")
    assert '#include "igpu_budget.h"' in tex, "vk_texture.cpp does not know the rule"
    i = tex.index('if (!getenv("RX_VK_VRAM_MB") && dev.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU && own > igpu_budget::kBase) {')
    j = tex.index("uint64_t budget = preset_budget ? ((uint64_t)opts.vram_mb << 20) : own_now;", i)
    body = tex[i:j]
    assert "return igpu_budget::cap(GlobalMemoryStatusEx(&ms) ? (uint64_t)ms.ullTotalPhys : 0);" in body, "the cap does not go by the PC's RAM"
    assert "own_now = igpu_budget::kBase + igpu_budget::room_step(room, std::min(own, top) - igpu_budget::kBase, ram_avail_mb(), frame_no);" in body, \
        "the extra is not given by the RAM available now, or RX_VK_VRAM_MB does not win"
    assert "own = cap;" not in tex and "own = igpu_budget" not in tex, "the base budget is overwritten: the extra could not come back"
    h = tex.index("if (igpu_budget::hold_big(tex->bytes, true, frame_no - last, big_total, hold_avail)) continue;")
    assert tex.index("if (sweep && !overwritten && !obsolete) continue;") < h < tex.index("evict.push_back({tex, !no_flush"), \
        "the big textures' hold is not asked before they are chosen to go"
    assert tex.index("big_spare_keep(Spare{it->ci_key, frame_no, sz, it->image, it->allocation})") < tex.index("} else if (sz && spare_frames() && it->memory"), \
        "the big images let go are not kept first"
    assert "if (!big_spares.empty() && take_big_spare(key, image, allocation)) return true;" in tex, "no texture takes a big spare image"
    assert "big_spares_trim(older_than_frame == ~0ull);" in tex, "the big spares are not freed near the VRAM's limit"
    print("PASS the wiring")


if __name__ == "__main__":
    main()
