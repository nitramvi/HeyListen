# Copyright (C) 2026 Sacrappy

"""RX_VK_BLOCK_SPARE (HeyListen arc, 1 Jan 2027): the image pools' 128 MB blocks kept when VMA gives them back, and made ahead and
used by the GPU on a thread of their own. On the Arc 140V the driver commits a block when the GPU first uses anything on it (32768
page faults, 50-110 ms, on the thread that records the frame), and the blocks empty and are asked for again all the time: 32 made
and 32 given back in 10 minutes of Kokiri Forest, 33 frames of 80 ms and more (block_spare.h has what was measured).

The state (gpu/vk/block_spare.h) is compiled with a small program: the rule's defaults (on for Intel's integrated GPUs only, off with
=0), which allocations are blocks, take / give / room, which spare is handed over first, what the filler is asked to make, and the idle
spares. And, by the text, that VMA's two functions come through here, that a kept block is not freed, that an allocation tied to
an object (anything in the chain but the flags) is left alone, and that the filler works with no lock held.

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
    CHECK(d.keep == 8 && d.ready == 2 && d.idle_ns == 600 * S);
    const Rule r = rule("4", "1", "30", 0x8086, true);
    CHECK(r.keep == 4 && r.ready == 1 && r.idle_ns == 30 * S && rule("1", nullptr, nullptr, 0, false).ready == 1);
    CHECK(rule("4", "1", nullptr, 0x8086, true).idle_ns == 600 * S);
    CHECK(rule(nullptr, nullptr, nullptr, 0x8086, false).keep == 0 && rule("", nullptr, nullptr, 0x1002, true).keep == 0);
    CHECK(rule(nullptr, nullptr, nullptr, 0x10de, false).keep == 0);
    CHECK(rule("0", nullptr, nullptr, 0x8086, true).keep == 0 && rule("0", "3", nullptr, 0x8086, true).ready == 0);
    CHECK(rule("6", "2", "5", 0x10de, false).keep == 6 && rule("6", "2", "5", 0x10de, false).ready == 2 && rule("6", "2", "5", 0, false).idle_ns == 5 * S);
    CHECK(rule("2", "9", nullptr, 0, false).ready == 2 && rule("-3", nullptr, nullptr, 0x8086, true).keep == 0 && rule("999", nullptr, nullptr, 0, false).keep == 64);
    CHECK(rule("4", "-1", "-2", 0, false).ready == 0 && rule("4", "-1", "-2", 0, false).idle_ns == 0);
    // a block: the pools' size exactly, a plain chain, and the rule on
    CHECK(block_wanted(r, 128 * MB, 128 * MB, true, false));
    CHECK(!block_wanted(r, 128 * MB, 128 * MB, false, false) && !block_wanted(r, 64 * MB, 128 * MB, true, false) &&
          !block_wanted(r, 288 * MB, 128 * MB, true, false));
    CHECK(!block_wanted(r, 128 * MB, 128 * MB, true, true));   // (a type the CPU can map: VMA may have left it mapped)
    CHECK(!block_wanted(rule("0", nullptr, nullptr, 0x8086, true), 128 * MB, 128 * MB, true, false));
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
    // the spare handed over is one the GPU has used (a block VMA gave back, or one made ahead and used) before one it has not,
    // of equals the last one put in
    {
        Spares<int> h;
        const Rule rw = rule("6", "2", "30", 0x8086, true);
        Spares<int>::Entry was{};
        CHECK(h.give(a, 71, rw.keep, 1 * S, true, true) && h.give(a, 72, rw.keep, 2 * S) && h.give(a, 73, rw.keep, 3 * S, true) &&
              h.give(a, 74, rw.keep, 4 * S) && h.give(b, 75, rw.keep, 5 * S, true, true));
        CHECK(h.take(a, &was) == 73 && was.used && !was.held && was.since_ns == 3 * S && h.take(a, &was) == 71 && was.held);
        CHECK(h.take(a, &was) == 74 && !was.used && h.take(a) == 72 && h.take(a) == 0 && h.take(b) == 75);
    }
    // with nothing made ahead (ready 0) every spare goes when idle, and the filler is asked for nothing
    const Rule r0 = rule("4", "0", "10", 0, false);
    CHECK(s.give(a, 31, r0.keep, 0) && !s.wants(a, r0) && !s.wants(b, r0));
    CHECK(s.idle(r0, 9 * S).empty() && s.idle(r0, 10 * S).size() == 1 && s.total() == 0);
    // the filler stops at the room there is
    const Rule r2 = rule("2", "2", nullptr, 0, false);
    CHECK(s.wants(a, r2) && s.give(a, 41, r2.keep, 0) && s.wants(a, r2) && s.give(b, 42, r2.keep, 0) && !s.wants(a, r2));
    // the filler's next key: the one with the fewest spares that wants one; nothing when every key has its ready ones or there is no room
    Spares<int> f;
    const Key keys[3] = {a, b, c};
    const Rule r6 = rule("6", "2", nullptr, 0, false);
    CHECK(f.next_wanted(keys, 0, r6) == nullptr && f.next_wanted(keys, 3, r6) == &keys[0]);
    CHECK(f.give(a, 51, r6.keep, 0) && f.next_wanted(keys, 3, r6) == &keys[1]);          // (b and c have none: the first of them)
    CHECK(f.give(b, 52, r6.keep, 0) && f.next_wanted(keys, 3, r6) == &keys[2]);
    CHECK(f.give(c, 53, r6.keep, 0) && f.next_wanted(keys, 3, r6) == &keys[0]);          // (one each: round again)
    CHECK(f.give(a, 54, r6.keep, 0) && f.give(b, 55, r6.keep, 0) && f.next_wanted(keys, 3, r6) == &keys[2]);
    CHECK(f.give(c, 56, r6.keep, 0) && f.next_wanted(keys, 3, r6) == nullptr);           // (two each, and full)
    CHECK(f.take(b) == 55 && f.next_wanted(keys, 3, r6) == &keys[1] && f.next_wanted(keys, 1, r6) == nullptr);
    CHECK(f.next_wanted(keys, 3, rule("6", "0", nullptr, 0, false)) == nullptr);        // (nothing made ahead)
    // everything back at once (the PC short of RAM, the driver out of memory)
    std::vector<int> all = f.drain();
    CHECK(all.size() == 5 && f.total() == 0 && f.take(a) == 0 && f.drain().empty());
    // while the game loads, more made ahead: `load` of them, with the RAM for it; in play `ready` as before
    CHECK(d.load == 6 && rule("4", nullptr, nullptr, 0x8086, true).load == 4 && rule(nullptr, "0", nullptr, 0x8086, true).load == 0);
    CHECK(rule(nullptr, nullptr, nullptr, 0x8086, true, "0").load == 2 && rule(nullptr, nullptr, nullptr, 0x8086, true, "99").load == 8);
    CHECK(rule_now(d, true, 4096).ready == 6 && rule_now(d, true, 4095).ready == 2 && rule_now(d, false, 9000).ready == 2);
    CHECK(!loading(9 * S, 0, 0) && !loading(9 * S, 9 * S - 33000000, 0) && loading(9 * S, 9 * S - kLoadGap, 0) && loading(9 * S, 9 * S - 1, 9 * S + 1));
    CHECK(load_until(9 * S, 0, 0) == 0 && load_until(9 * S, 9 * S - 33000000, 5) == 5 && load_until(9 * S, 8 * S, 5) == 11 * S);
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
    assert "block_spare::block_wanted(rule(), ai->allocationSize, kImageBlock, plain_chain(ai, &flags), mappable(ai->memoryTypeIndex))" in al, \
        "not only the pools' blocks of a type the CPU cannot map"
    i_take = al.index("spares.take(key, &was)")
    i_make = al.index("VkResult r = vkAllocateMemory(device, ai, cb, out);", i_take)
    assert i_take < i_make, "a spare is not tried first"
    assert "known[*out] = key;" in al, "a block made in the frame is not noted, so it could never be kept"
    assert al.count("r == VK_ERROR_OUT_OF_DEVICE_MEMORY || r == VK_ERROR_OUT_OF_HOST_MEMORY") == 2 and al.count("all = drain_locked();") == 2 and \
        al.count("if (!all.empty()) r = vkAllocateMemory(device, ai, cb, out);") == 2, \
        "an allocation the driver refuses does not get the spares' memory back and a second try"
    mp = function(vma, "bool mappable(uint32_t type) {")
    assert "VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT" in mp, "the memory type's properties are not looked at"
    ci = function(vma, "static bool create_image_(const VkImageCreateInfo& ci, VkImage& image, VmaAllocation& allocation, bool dedicated, bool target) {")
    assert "if (spare::drain(dev.device) && vmaCreateImage(vma, &ci, &ai, &image, &allocation, nullptr) == VK_SUCCESS) return true;" in ci, \
        "an image the driver refuses is not tried again with the spares given back"
    kp = function(vma, "bool keep(VkDeviceMemory memory, const VkAllocationCallbacks* cb) {")
    assert "if (it == known.end()) return false;" in kp and "known.erase(it);" in kp, "a block not made through here could be kept, or a freed one stays noted"
    assert "spares.give(it->second, memory, rule().keep, now_ns(), true, true)" in kp, "a block VMA gives back is not kept as one the GPU has used"
    assert "ram_to_spare() && spares.give(" in kp, "a block is kept with the PC short of RAM"
    fl = function(vma, "void filler(VkDevice device) {")
    assert "spares.idle(rule(), now)" in fl and "hold_until = now_ns() + 10000000000LL;" in fl, "the filler does not mind the idle spares or a refused allocation"
    assert "if (!ram) {" in fl and "drain_locked()" in fl and "ram && now >= hold_until ? spares.next_wanted(fill_keys, fill_nkeys, by) : nullptr" in fl, \
        "short of RAM the filler still makes blocks, or keeps the spares"
    assert "block_spare::rule_now(rule(), block_spare::loading(now, last_present.load(), load_end.load()), ram_avail_mb())" in fl, \
        "the filler does not make more while the game loads"
    frame = (ROOT / "gpu/vk/vk_texture.cpp").read_text(encoding="utf-8").replace("\r\n", "\n")
    assert "block_spare_present();" in function(frame, "void texture_frame(uint64_t completed) {"), "no present is told to the spares"
    i_unlock, i_alloc = fl.index("lk.unlock();"), fl.index("vkAllocateMemory(device, &ai, nullptr, &m);")
    assert i_unlock < i_alloc < fl.index("lk.lock();", i_alloc), "the filler allocates with the lock held: the frame would wait for it"
    # (the block made ahead is used by the GPU before it is handed over, with the lock released: the driver's work for it is the filler's)
    i_warm = fl.index("warm(device, m, key);")
    assert i_alloc < i_warm < fl.index("lk.lock();", i_alloc) and fl.index("spares.give(key, m, rule().keep, now_ns(), made_warm)") > i_warm, \
        "a block made ahead is handed over before the GPU used it, or used with the lock held"
    wm = function(vma, "WarmCost warm(VkDevice device, VkDeviceMemory memory, const block_spare::Key& key) {")
    assert "vkBindBufferMemory(device, buffer, memory, 0)" in wm and "vkCmdFillBuffer(cb, buffer, 0, 4096, 0);" in wm and \
        "vkWaitForFences(device, 1, &fence, VK_TRUE" in wm and wm.rindex("vkDestroyBuffer(device, buffer, nullptr);") > wm.index("vkWaitForFences("), \
        "the filler does not bind, write and wait before it lets the buffer go"
    assert "std::lock_guard pl(dev.present_mu);" in wm and wm.index("std::lock_guard pl(dev.present_mu);") < wm.index("vkQueueSubmit2(dev.queue, 1, &si, fence)") < \
        wm.index("vkWaitForFences("), "a submit on the replay's queue without its lock"
    assert wm.count("std::lock_guard pl(dev.present_mu);") == 1 and wm.index("c.locked_ms = ") < wm.index("vkWaitForFences("), \
        "the filler waits for the GPU with the replay's queue taken"
    assert 'getenv("RX_VK_BLOCK_SPARE_WARM")' in function(vma, "int warm_mode() {"), "RX_VK_BLOCK_SPARE_WARM is not read"
    assert "spares.take(key, &was)" in al, "what the spare handed over was is not logged"
    # (no lost wake-up: the only wait is the one taken when, looked at under the lock, there is nothing to do)
    assert fl.count("cv.wait_for(") == 1 and fl.index("if (out.empty() && !want) {") < fl.index("cv.wait_for(") < fl.index("lk.unlock();"), \
        "the filler can sleep with a block to make (a request that came while it was in the driver)"
    print("PASS the wiring")


if __name__ == "__main__":
    main()
