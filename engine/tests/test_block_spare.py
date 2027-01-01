# Copyright (C) 2026 Sacrappy

"""RX_VK_BLOCK_SPARE (HeyListen arc, 1 Jan 2027): the image pools' 128 MB blocks kept when VMA gives them back, and made ahead on a
thread of their own. On the Arc 140V the driver makes a block resident as it allocates it (32768 + 64 page faults, 100-140 ms inside
vkAllocateMemory on the thread that records the frame), and the blocks empty and are asked for again all the time: 32 made and 32
given back in 10 minutes of Kokiri Forest, 9 of them frames of 80 ms and more.

The state (gpu/vk/block_spare.h) is compiled with a small program: the rule's defaults (on for Intel's integrated GPUs only, off with
=0), which allocations are blocks, take / give / room, what the filler is asked to make, and the idle spares. And, by the text, that VMA's
two functions come through here, that a kept block is not freed, and that an allocation tied to an object (anything in the chain but
the flags) is left alone.

python -I -B tests/test_block_spare.py --cxx <compiler>
"""
import argparse
import subprocess
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]

CPP = r'''
#include "block_spare.h"
#include <cstdio>
static int fails;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
int main() {
    using namespace block_spare;
    const uint64_t MB = 1ull << 20;
    const int64_t S = 1000000000LL;
    // the rule: unset, on for Intel's integrated GPUs only; =0 off anywhere; =n anywhere; ready never above keep
    const Rule d = rule(nullptr, nullptr, nullptr, 0x8086, true);
    CHECK(d.keep == 6 && d.ready == 2 && d.idle_ns == 30 * S);
    const Rule r = rule("4", "1", nullptr, 0x8086, true);
    CHECK(r.keep == 4 && r.ready == 1 && r.idle_ns == 30 * S && rule("1", nullptr, nullptr, 0, false).ready == 1);
    CHECK(rule(nullptr, nullptr, nullptr, 0x8086, false).keep == 0 && rule("", nullptr, nullptr, 0x1002, true).keep == 0);
    CHECK(rule(nullptr, nullptr, nullptr, 0x10de, false).keep == 0);
    CHECK(rule("0", nullptr, nullptr, 0x8086, true).keep == 0 && rule("0", "3", nullptr, 0x8086, true).ready == 0);
    CHECK(rule("6", "2", "5", 0x10de, false).keep == 6 && rule("6", "2", "5", 0x10de, false).ready == 2 && rule("6", "2", "5", 0, false).idle_ns == 5 * S);
    CHECK(rule("2", "9", nullptr, 0, false).ready == 2 && rule("-3", nullptr, nullptr, 0x8086, true).keep == 0 && rule("999", nullptr, nullptr, 0, false).keep == 64);
    CHECK(rule("4", "-1", "-2", 0, false).ready == 0 && rule("4", "-1", "-2", 0, false).idle_ns == 0);
    // a block: the pools' size exactly, a plain chain, and the rule on
    CHECK(block_wanted(r, 128 * MB, 128 * MB, true));
    CHECK(!block_wanted(r, 128 * MB, 128 * MB, false) && !block_wanted(r, 64 * MB, 128 * MB, true) && !block_wanted(r, 288 * MB, 128 * MB, true));
    CHECK(!block_wanted(rule("0", nullptr, nullptr, 0x8086, true), 128 * MB, 128 * MB, true));
    // take and give
    const Key a{3, 128 * MB, 2}, b{4, 128 * MB, 2}, c{3, 128 * MB, 0};
    CHECK(a == a && !(a == b) && !(a == c));
    Spares<int> s;
    CHECK(s.take(a) == 0 && s.total() == 0 && s.wants(a, r));
    CHECK(s.give(a, 11, r.keep, 0) && s.give(a, 12, r.keep, 1 * S) && s.give(b, 21, r.keep, 2 * S) && s.give(a, 13, r.keep, 3 * S));
    CHECK(!s.give(a, 14, r.keep, 4 * S));                    // (full: the caller frees it)
    CHECK(s.count(a) == 3 && s.count(b) == 1 && s.count(c) == 0 && s.total() == 4);
    CHECK(s.take(c) == 0);                                   // (other flags: not interchangeable)
    CHECK(s.take(a) == 13 && s.take(b) == 21 && s.take(b) == 0 && s.total() == 2);   // (the last one put in first)
    CHECK(!s.wants(a, r) && s.wants(b, r));                  // (one of a ready; none of b)
    // idle: above `ready` a key, untouched for idle_ns; the one kept ready stays however old
    CHECK(s.idle(r, 20 * S).empty());
    std::vector<int> out = s.idle(r, 31 * S);                // (11 is 31 s old, 12 is 30 s old: one goes, one stays ready)
    CHECK(out.size() == 1 && out[0] == 11 && s.count(a) == 1);
    CHECK(s.idle(r, 1000 * S).empty() && s.take(a) == 12 && s.total() == 0);
    // with nothing made ahead (ready 0) every spare goes when idle, and the filler is asked for nothing
    const Rule r0 = rule("4", "0", "10", 0, false);
    CHECK(s.give(a, 31, r0.keep, 0) && !s.wants(a, r0) && !s.wants(b, r0));
    CHECK(s.idle(r0, 9 * S).empty() && s.idle(r0, 10 * S).size() == 1 && s.total() == 0);
    // the filler stops at the room there is
    const Rule r2 = rule("2", "2", nullptr, 0, false);
    CHECK(s.wants(a, r2) && s.give(a, 41, r2.keep, 0) && s.wants(a, r2) && s.give(b, 42, r2.keep, 0) && !s.wants(a, r2));
    if (!fails) std::printf("PASS the state\n");
    return fails;
}
'''


def function(source, marker):
    start = source.index(marker)
    end = source.index("{", start) + 1
    depth = 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default="g++")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        cpp, exe = Path(tmp) / "t.cpp", Path(tmp) / "t.exe"
        cpp.write_text(CPP)
        subprocess.run([args.cxx, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I" + str(ROOT / "gpu/vk"), str(cpp), "-o", str(exe)],
                       check=True)
        subprocess.run([str(exe)], check=True)
    vma = (ROOT / "gpu/vk/vk_vma.cpp").read_text(encoding="utf-8").replace("\r\n", "\n")
    init = function(vma, "bool vma_init(PFN_vkGetInstanceProcAddr gipa) {")
    assert "f.vkFreeMemory = free_memory_later;" in init and "if (spare::rule().keep) f.vkAllocateMemory = spare::allocate;" in init, \
        "VMA's allocate and free do not come through the spares"
    fr = function(vma, "VKAPI_ATTR void VKAPI_CALL free_memory_later(VkDevice device, VkDeviceMemory memory, const VkAllocationCallbacks* cb) {")
    assert fr.index("if (spare::keep(memory, cb)) return;") < fr.index("free_memory_timed("), "a kept block is freed all the same"
    rule = function(vma, "const block_spare::Rule& rule() {")
    for name in ("RX_VK_BLOCK_SPARE", "RX_VK_BLOCK_SPARE_READY", "RX_VK_BLOCK_SPARE_IDLE_S"):
        assert 'getenv("%s")' % name in rule, "%s is not read" % name
    assert "dev.props.vendorID" in rule and "VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU" in rule, "the rule does not know the GPU"
    chain = function(vma, "bool plain_chain(const VkMemoryAllocateInfo* ai, uint32_t* flags) {")
    assert "if (n->sType != VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO) return false;" in chain, \
        "an allocation tied to an object (dedicated, imported, exported) could be kept"
    al = function(vma, "VKAPI_ATTR VkResult VKAPI_CALL allocate(VkDevice device, const VkMemoryAllocateInfo* ai, const VkAllocationCallbacks* cb, VkDeviceMemory* out) {")
    assert "block_spare::block_wanted(rule(), ai->allocationSize, kImageBlock, plain_chain(ai, &flags))" in al, "not only the pools' blocks"
    assert al.index("spares.take(key)") < al.index("const VkResult r = vkAllocateMemory(device, ai, cb, out);"), "a spare is not tried first"
    assert "known[*out] = key;" in al, "a block made in the frame is not noted, so it could never be kept"
    kp = function(vma, "bool keep(VkDeviceMemory memory, const VkAllocationCallbacks* cb) {")
    assert "if (it == known.end()) return false;" in kp and "known.erase(it);" in kp, "a block not made through here could be kept, or a freed one stays noted"
    fl = function(vma, "void filler(VkDevice device) {")
    assert "ram_to_spare()" in fl and "spares.idle(rule(), now)" in fl and "hold_until = now_ns() + 10000000000LL;" in fl, \
        "the filler does not mind the RAM, the idle spares or a refused allocation"
    i_unlock, i_alloc = fl.index("lk.unlock();"), fl.index("vkAllocateMemory(device, &ai, nullptr, &m);")
    assert i_unlock < i_alloc < fl.index("lk.lock();", i_alloc), "the filler allocates with the lock held: the frame would wait for it"
    print("PASS the wiring")


if __name__ == "__main__":
    main()
