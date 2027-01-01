# Copyright (C) 2026 Sacrappy

"""The textures' budget on an integrated GPU goes by the PC's RAM (HeyListen arc, 1 Jan 2027, gpu/vk/igpu_budget.h): 2560 MB as
before under 30 GB of RAM, 3584 MB from there. At 2560 MB a 32 GB MSI Claw 8 AI+ retired and remade Kokiri Forest's textures all the
time (the ground's 6144 x 6144 made again 22 times in ten minutes, a frame of 60-160 ms each time); igpu_budget.h has the numbers.

The rule is compiled and asked; and, by the text, vk_texture.cpp takes its cap from it with the PC's total RAM, and RX_VK_VRAM_MB
still wins.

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
    i = tex.index("return igpu_budget::cap(GlobalMemoryStatusEx(&ms) ? (uint64_t)ms.ullTotalPhys : 0);")
    j = tex.index('if (!getenv("RX_VK_VRAM_MB") && dev.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU && own > cap) {', i)
    assert tex.index("own = cap;", j) - j < 200, "the integrated GPU's cap is not the rule's, or RX_VK_VRAM_MB does not win"
    assert "2560ull << 20;\n            if (!told)" not in tex, "the fixed 2560 MB cap is still there"
    print("PASS the wiring")


if __name__ == "__main__":
    main()
