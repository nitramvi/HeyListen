// Copyright (C) 2026 Sacrappy

// (HeyListen arc, 1 Jan 2027) Spare memory blocks (vk_vma.cpp, RX_VK_BLOCK_SPARE). On an integrated GPU the driver's "video" memory
// is system memory, and committing it is work: on the Arc 140V (MSI Claw 8 AI+, driver 32.0.101.9261) a 128 MB block of the image
// pools costs 32768 page faults and 50-110 ms when the GPU first uses anything on it (not in vkAllocateMemory, 0.4-5 ms), on the
// thread that records the frame. VMA keeps one empty block a pool and gives the next one back; the textures sit at their budget
// and are retired and remade all the time, so blocks empty and are asked for again: 32 made and 32 given back in 10 minutes of
// Kokiri Forest, 33 frames of 80 ms and more after the first minute (the hitch log's "page_fault" hitches of ~32.8k faults, the
// driver's heap usage +128 MB in that frame).
//
// A block the GPU has used costs nothing again for as long as it lives, whatever is bound to it later. So a block VMA gives back
// is kept here instead of freed (up to `keep`) and handed to VMA's next request, before any block that was not used yet; a thread
// of its own keeps `ready` blocks made ahead and has the GPU use each (RX_VK_BLOCK_SPARE_WARM), which takes most of that work off
// the frame, not all: about half the times the frame waits for it all the same, so the fewer blocks made new the better, and a
// spare nothing took goes back to the driver only after `idle` seconds, minutes by default. All of them go back when the PC is
// short of RAM or the driver refuses an allocation. Measured, ten minutes of Kokiri Forest: 33 frames of 80 ms and more with no
// spares, 12 with blocks kept and made ahead, 6 with the ones made ahead used by the GPU first. (Longshot added the making ahead
// for the Steam Deck the day before, #4559 RX_VK_VMA_BLOCK_RESERVE, in a tree this fork does not have yet: its rules for what
// may be kept, and its giving everything back under pressure, are followed here.)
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
    int load = 0;          // (blocks made ahead while the game loads, `ready` to keep)
};

// While the game loads the picture stands still, and a block made then costs nobody a frame. The blocks the first minute of an area
// asks for were made one by one as it was played (a play of 2027-01-01 22:15: three of its four worst frames, 99-118 ms, each a new
// block), so until kLoadAfter past a present that took kLoadGap the filler makes `load` of them, and in play `ready` as before
constexpr int64_t kLoadGap = 250000000LL, kLoadAfter = 2000000000LL;
constexpr uint64_t kLoadFreeMB = 4096;   // (RAM the PC must have available for the ones above `ready`)

/// Whether the game is loading at `now`: last, the last present (0: none yet); until, what a long present set (load_until)
inline bool loading(int64_t now_ns, int64_t last_ns, int64_t until_ns) {
    return last_ns && (now_ns - last_ns >= kLoadGap || now_ns < until_ns);
}

/// A present at `now`, the one before at `last`: until when that counts as a load
inline int64_t load_until(int64_t now_ns, int64_t last_ns, int64_t until_ns) {
    return last_ns && now_ns - last_ns >= kLoadGap ? now_ns + kLoadAfter : until_ns;
}

/// The rule the filler makes blocks by now
inline Rule rule_now(const Rule& r, bool is_loading, uint64_t avail_mb) {
    Rule v = r;
    if (is_loading && avail_mb >= kLoadFreeMB && r.load > v.ready) v.ready = r.load;
    return v;
}

/// RX_VK_BLOCK_SPARE=<n>: spare blocks kept at most (0 off). Unset: 8 on Intel's integrated GPUs (where it was measured), 0 elsewhere.
/// RX_VK_BLOCK_SPARE_READY=<n>: blocks made ahead (unset 2: after a map appears three or four blocks are asked for within half a
/// second; never above keep). RX_VK_BLOCK_SPARE_IDLE_S=<s>: unset 600.
/// RX_VK_BLOCK_SPARE_LOAD=<n>: blocks made ahead while the game loads (unset 6; `ready` to keep; nothing made ahead with ready 0).
inline Rule rule(const char* keep_env, const char* ready_env, const char* idle_env, uint32_t vendor_id, bool integrated,
                 const char* load_env = nullptr) {
    Rule r;
    if (keep_env && *keep_env) r.keep = atoi(keep_env);
    else r.keep = vendor_id == 0x8086 && integrated ? 8 : 0;
    if (r.keep < 0) r.keep = 0;
    if (r.keep > 64) r.keep = 64;
    r.ready = ready_env && *ready_env ? atoi(ready_env) : 2;
    if (r.ready < 0) r.ready = 0;
    if (r.ready > r.keep) r.ready = r.keep;
    r.load = !r.ready ? 0 : load_env && *load_env ? atoi(load_env) : 6;
    if (r.load < r.ready) r.load = r.ready;
    if (r.load > r.keep) r.load = r.keep;
    const double idle_s = idle_env && *idle_env ? atof(idle_env) : 600.0;
    r.idle_ns = (int64_t)((idle_s > 0 ? idle_s : 0) * 1e9);
    return r;
}

/// Whether an allocation of `size` with that chain is a block this keeps: the image pools' block size exactly, nothing in the
/// allocate info's chain but the flags (`plain_chain`: a dedicated, imported or exported allocation is tied to one object), and a
/// memory type the CPU cannot map (`mappable` false: VMA can leave a block it frees mapped, its mapping hysteresis, which the free
/// undoes and a kept block would carry to its next owner; Longshot #4559 keeps to those types for the same reason)
inline bool block_wanted(const Rule& r, uint64_t size, uint64_t block_size, bool plain_chain, bool mappable) {
    return r.keep > 0 && plain_chain && !mappable && size == block_size;
}

/// The kinds of block the filler makes ahead: the first kMaxKeys seen (the textures' pool and the render targets' can differ)
constexpr int kMaxKeys = 4;

/// The spares. H is the memory handle (VkDeviceMemory); the caller holds one lock around every call
template <class H>
class Spares {
public:
    struct Entry {
        Key key;
        H handle;
        int64_t since_ns;   // (when it became a spare: what idle() goes by)
        bool used;          // (the GPU has used the block: the driver's work for it is done)
        bool held;          // (a block VMA gave back, for the log: such a block was used)
    };
    /// a spare of that key, or a null handle: a block the GPU has used before one it has not, of equals the last one put in.
    /// *info: the entry it was
    H take(const Key& key, Entry* info = nullptr) {
        size_t best = v_.size();
        for (size_t i = 0; i < v_.size(); i++)
            if (v_[i].key == key && (best == v_.size() || v_[i].used >= v_[best].used)) best = i;
        if (best == v_.size()) return H{};
        const H h = v_[best].handle;
        if (info) *info = v_[best];
        v_.erase(v_.begin() + (long)best);
        return h;
    }
    /// keeps a block (given back by VMA: held, or made ahead) if there is room: false, the caller frees it
    bool give(const Key& key, H handle, int keep, int64_t now_ns, bool used = false, bool held = false) {
        if ((int)v_.size() >= keep) return false;
        v_.push_back({key, handle, now_ns, used, held});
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
    /// the key the filler makes next: of the n keys, the one with the fewest spares that wants one; null, nothing to make
    const Key* next_wanted(const Key* keys, int n, const Rule& r) const {
        const Key* best = nullptr;
        int fewest = 0;
        for (int i = 0; i < n; i++)
            if (wants(keys[i], r) && (!best || count(keys[i]) < fewest)) best = &keys[i], fewest = count(keys[i]);
        return best;
    }
    /// every spare, to give back at once (the PC short of RAM, or the driver out of memory)
    std::vector<H> drain() {
        std::vector<H> out;
        for (const auto& e : v_) out.push_back(e.handle);
        v_.clear();
        return out;
    }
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
