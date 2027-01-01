// Copyright (C) 2026 Sacrappy

// (HeyListen arc, 1 Jan 2027) Spare memory blocks (vk_vma.cpp, RX_VK_BLOCK_SPARE). On an integrated GPU the driver hands out
// "video" memory that is system memory, and makes it resident as it allocates: on the Arc 140V (MSI Claw 8 AI+, driver
// 32.0.101.9261) a 128 MB block of the image pools cost 32768 + 64 page faults and 100-140 ms inside vkAllocateMemory, on the thread
// that records the frame. VMA keeps one empty block a pool and gives the next one back; the textures sit at their budget and are
// retired and remade all the time, so blocks empty and are asked for again: 13 blocks made and 11 given back in 3 minutes of Kokiri
// Forest, 32 and 32 in 10 minutes, 8 and 9 of them frames of 80 ms and more (the hitch log's "page_fault" hitches of ~32.8k faults,
// vram_mb +128 in that frame of frames.csv), and four more in the seconds after a map appears.
//
// So a block VMA gives back is kept here instead of freed (up to `keep`), the next block VMA asks for is one of those, and a thread of
// its own keeps `ready` of them made ahead, so the allocation's page faults are taken off the frame. A kept block above `ready` that
// nothing took for `idle` seconds goes back to the driver.
//
// Plain state, no Vulkan: tests/test_block_spare.py compiles this header and drives it.
#pragma once
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace block_spare {

/// What makes two blocks interchangeable: the memory type, the size and the allocation's flags (VkMemoryAllocateFlagsInfo)
struct Key {
    uint32_t type = 0;
    uint64_t size = 0;
    uint32_t flags = 0;
    bool operator==(const Key& o) const { return type == o.type && size == o.size && flags == o.flags; }
};

struct Rule {
    int keep = 0;          // (spare blocks held at most; 0: off, every block freed and allocated as before)
    int ready = 0;         // (blocks the filler keeps made ahead, at most keep)
    int64_t idle_ns = 0;   // (a spare above `ready` untouched this long is given back)
};

/// RX_VK_BLOCK_SPARE=<n>: spare blocks kept at most (0 off). Unset: 6 on Intel's integrated GPUs (where it was measured), 0 elsewhere.
/// RX_VK_BLOCK_SPARE_READY=<n>: blocks made ahead (unset 2: after a map appears three or four blocks are asked for within half a
/// second; never above keep). RX_VK_BLOCK_SPARE_IDLE_S=<s>: unset 30.
inline Rule rule(const char* keep_env, const char* ready_env, const char* idle_env, uint32_t vendor_id, bool integrated) {
    Rule r;
    if (keep_env && *keep_env) r.keep = atoi(keep_env);
    else r.keep = vendor_id == 0x8086 && integrated ? 6 : 0;
    if (r.keep < 0) r.keep = 0;
    if (r.keep > 64) r.keep = 64;
    r.ready = ready_env && *ready_env ? atoi(ready_env) : 2;
    if (r.ready < 0) r.ready = 0;
    if (r.ready > r.keep) r.ready = r.keep;
    const double idle_s = idle_env && *idle_env ? atof(idle_env) : 30.0;
    r.idle_ns = (int64_t)((idle_s > 0 ? idle_s : 0) * 1e9);
    return r;
}

/// Whether an allocation of `size` with that chain is a block this keeps: the image pools' block size exactly, and nothing in the
/// allocate info's chain but the flags (`plain_chain`: a dedicated, imported or exported allocation is tied to one object)
inline bool block_wanted(const Rule& r, uint64_t size, uint64_t block_size, bool plain_chain) {
    return r.keep > 0 && plain_chain && size == block_size;
}

/// The spares. H is the memory handle (VkDeviceMemory); the caller holds one lock around every call
template <class H>
class Spares {
public:
    struct Entry {
        Key key;
        H handle;
        int64_t since_ns;
    };
    /// a spare of that key (the last one put in: the most likely still resident), or a null handle
    H take(const Key& key) {
        for (size_t i = v_.size(); i-- > 0;)
            if (v_[i].key == key) {
                const H h = v_[i].handle;
                v_.erase(v_.begin() + (long)i);
                return h;
            }
        return H{};
    }
    /// keeps a block (given back by VMA, or made ahead) if there is room: false, the caller frees it
    bool give(const Key& key, H handle, int keep, int64_t now_ns) {
        if ((int)v_.size() >= keep) return false;
        v_.push_back({key, handle, now_ns});
        return true;
    }
    int count(const Key& key) const {
        int n = 0;
        for (const auto& e : v_) n += e.key == key;
        return n;
    }
    int total() const { return (int)v_.size(); }
    /// whether the filler should make one more of that key
    bool wants(const Key& key, const Rule& r) const { return r.ready > 0 && count(key) < r.ready && total() < r.keep; }
    /// the spares to give back: above `ready` a key, the oldest first, untouched for idle_ns
    std::vector<H> idle(const Rule& r, int64_t now_ns) {
        std::vector<H> out;
        for (size_t i = 0; i < v_.size();) {
            if (now_ns - v_[i].since_ns >= r.idle_ns && count(v_[i].key) > r.ready) {
                out.push_back(v_[i].handle);
                v_.erase(v_.begin() + (long)i);
            } else {
                i++;
            }
        }
        return out;
    }

private:
    std::vector<Entry> v_;   // (in the order put in)
};

}   // namespace block_spare
