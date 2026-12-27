// Copyright (C) 2026 Sacrappy

// HeyListen native engine: a counter many threads add to and one reads now and then (the paths' histograms of hl_gfx.cpp).
//
// A std::atomic counter every thread adds to is one cache line the threads pass between their cores: each `lock xadd` on it
// waits for the line (50 to 150 ns with six recording threads at it; the key-0xa0 draw loop added to four of them for each
// draw, the preparation to one more). A Tally gives each thread a slot of its own (a cache line each, slots shared only
// by threads more than kShards apart); load() sums them, so a report reads exactly what the one atomic held. The counts are
// not ordered against each other, as relaxed adds to separate atomics were not.
#pragma once

#include <atomic>
#include <cstdint>

namespace hl::mem {

inline constexpr unsigned kTallyShards = 16;

/// The calling thread's slot: threads take slots in turn, in the order they first count.
inline unsigned tally_shard() {
    static std::atomic<unsigned> next{0};
    thread_local const unsigned mine = next.fetch_add(1, std::memory_order_relaxed) % kTallyShards;
    return mine;
}

class Tally {
public:
    constexpr Tally() = default;
    Tally(const Tally&) = delete;
    Tally& operator=(const Tally&) = delete;

    void fetch_add(uint64_t n, std::memory_order = std::memory_order_relaxed) {
        slot_[tally_shard()].v.fetch_add(n, std::memory_order_relaxed);
    }
    /// The sum of the slots (counts added while it sums may or may not be in it, as with one atomic read a moment earlier).
    uint64_t load(std::memory_order = std::memory_order_relaxed) const {
        uint64_t sum = 0;
        for (const Slot& s : slot_) sum += s.v.load(std::memory_order_relaxed);
        return sum;
    }

private:
    struct alignas(64) Slot {
        std::atomic<uint64_t> v{0};
    };
    Slot slot_[kTallyShards];
};

}   // namespace hl::mem
