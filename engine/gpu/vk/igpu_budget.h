// Copyright (C) 2026 Sacrappy

// (HeyListen arc, 1 Jan 2027) The textures' budget on an integrated GPU, by the PC's RAM (vk_texture.cpp). An integrated GPU's
// "VRAM" is the system's RAM, so the textures were capped at 2560 MB there whatever the PC holds (a 16 GB laptop ran out of
// memory in Hyrule Field with 5.3 GB of textures). On a 32 GB PC that cap is what makes the stutter: Kokiri Forest's textures do
// not fit in it, so they are retired and made again all the time. Measured on the MSI Claw 8 AI+ (Arc 140V, 32 GB), ten minutes
// of the same route: at 2560 MB 20753 textures retired, the ground's 6144 x 6144 (220 MB, an allocation of its own: 56.5k page
// faults and 60-160 ms in the frame each time) made again 22 times, 35 frames of 50 ms and more after the first minute and 8 of
// 80; at 3584 MB 6653 retired, that texture made once, 10 frames of 50 ms and 3 of 80, none of 50 in the second half, the
// textures alive 2.9 GB at most and the RAM available never under 3.3 GB (3.5 at 2560 MB: the churn's own memory is gone).
//
// That is with RAM to spare (2.6-3.3 GB available in Kokiri Forest with the bigger budget). Where two zones' textures are alive
// at once the same PC had 830-1100 MB available at the old cap already, so the extra is given by the RAM available now: all of
// it from 2048 MB available, none under 1024 MB, taken back at once and given again only after 600 presents with room.
#pragma once
#include <cstdint>

namespace igpu_budget {

constexpr uint64_t kBase = 2560ull << 20;   // (the textures' cap on an integrated GPU, whatever the PC holds)

/// The most the textures take on an integrated GPU, in bytes, for a PC with ram_bytes of RAM (0: not known): 3584 MB from 30 GB
/// (a "32 GB" PC reports a little under 32), 2560 MB below
inline uint64_t cap(uint64_t ram_bytes) { return ram_bytes >= (30ull << 30) ? kBase + (1024ull << 20) : kBase; }

/// What of the cap above kBase the textures have now
struct Room {
    uint64_t extra = 0;         // (bytes)
    uint64_t higher_since = 0;  // (the present since which the RAM would give more than `extra`; 0: it would not)
    bool started = false;
};
constexpr uint64_t kKeepFreeMB = 1024;      // (RAM left alone before the textures get any extra)
constexpr uint64_t kRaiseAfter = 600;       // (presents with room before the extra grows: 20 s at 30 fps)

/// The extra now, in bytes: top_extra at most, the RAM available over kKeepFreeMB (avail_mb; UINT64_MAX not known: none) in steps
/// of 128 MB. Less than before: at once. More: after kRaiseAfter presents that would all have given more
inline uint64_t room_step(Room& s, uint64_t top_extra, uint64_t avail_mb, uint64_t present) {
    uint64_t want = 0;
    if (avail_mb != UINT64_MAX && avail_mb > kKeepFreeMB) want = ((avail_mb - kKeepFreeMB) / 128 * 128) << 20;
    if (want > top_extra) want = top_extra;
    if (!s.started) {
        s.started = true, s.extra = want, s.higher_since = 0;
    } else if (want < s.extra) {
        s.extra = want, s.higher_since = 0;
    } else if (want > s.extra) {
        if (!s.higher_since) s.higher_since = present ? present : 1;
        else if (present >= s.higher_since + kRaiseAfter) s.extra = want, s.higher_since = 0;
    } else {
        s.higher_since = 0;
    }
    return s.extra;
}

// The big uploaded textures, kept when the others go. Over the budget everything unused for 60 presents (2 s) is retired at once,
// whatever its size, so a minute in Link's house let go of Kokiri Forest's ground (a 6144 x 6144 map and its like, 3072 x 3072 as made,
// decoded to RGBA8: 48 MB each, 220 MB in all) and coming out made them again in one frame: 56561 page faults, 114 ms, in a play with
// 1.1-2.2 GB of RAM available, where the extra above is not given. (At first from 64 MB: none of these is that big, so nothing was
// held.) A small texture made again costs its frame little; these are a hitch each time. So the big ones stay until unused for
// kHoldBigPresents, kHoldBigTotal of them at most (the least recently used go first), and not with the RAM nearly gone.
constexpr uint64_t kBig = 16ull << 20;
constexpr uint64_t kHoldBigTotal = 512ull << 20;
constexpr uint64_t kHoldBigPresents = 3600;   // (two minutes at 30 fps)
constexpr uint64_t kHoldBigFreeMB = 768;

/// Whether a texture of `bytes`, unused for `unused` presents, its texels all in the game's memory (from_memory: uploaded, never
/// drawn by the GPU), stays though over the budget. big_total: the bytes of such textures alive, this one counted
inline bool hold_big(uint64_t bytes, bool from_memory, uint64_t unused, uint64_t big_total, uint64_t avail_mb) {
    return from_memory && bytes >= kBig && unused < kHoldBigPresents && big_total <= kHoldBigTotal && avail_mb != UINT64_MAX &&
           avail_mb >= kHoldBigFreeMB;
}

// The images of the big textures the game itself is done with (it wrote something else over their memory), kept for the next texture
// of the same create info (RX_VK_BIG_SPARE_MB, vk_texture.cpp): what the driver committed for one at its first use stays with it.
// kBigSpareTotal of them at most, the oldest freed first, each kHoldBigPresents at most, none with the RAM nearly gone.
constexpr uint64_t kBigSpareTotal = 256ull << 20;

/// Whether an image of `bytes` let go is kept, `most` being the bound (0: none)
inline bool big_spare_keeps(uint64_t bytes, uint64_t most, uint64_t avail_mb) {
    return bytes >= kBig && bytes <= most && avail_mb != UINT64_MAX && avail_mb >= kHoldBigFreeMB;
}

/// Whether one kept for `waited` presents is freed now
inline bool big_spare_goes(uint64_t waited, uint64_t avail_mb) {
    return waited >= kHoldBigPresents || avail_mb == UINT64_MAX || avail_mb < kHoldBigFreeMB;
}

}   // namespace igpu_budget
