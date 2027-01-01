// Copyright (C) 2026 Sacrappy

// (HeyListen arc, 1 Jan 2027) The textures' budget on an integrated GPU, by the PC's RAM (vk_texture.cpp). An integrated GPU's
// "VRAM" is the system's RAM, so the textures were capped at 2560 MB there whatever the PC holds (a 16 GB laptop ran out of
// memory in Hyrule Field with 5.3 GB of textures). On a 32 GB PC that cap is what makes the stutter: Kokiri Forest's textures do
// not fit in it, so they are retired and made again all the time. Measured on the MSI Claw 8 AI+ (Arc 140V, 32 GB), ten minutes
// of the same route: at 2560 MB 20753 textures retired, the ground's 6144 x 6144 (220 MB, an allocation of its own: 56.5k page
// faults and 60-160 ms in the frame each time) made again 22 times, 35 frames of 50 ms and more after the first minute and 8 of
// 80; at 3584 MB 6653 retired, that texture made once, 10 frames of 50 ms and 3 of 80, none of 50 in the second half, the
// textures alive 2.9 GB at most and the RAM available never under 3.3 GB (3.5 at 2560 MB: the churn's own memory is gone).
#pragma once
#include <cstdint>

namespace igpu_budget {

/// The most the textures take on an integrated GPU, in bytes, for a PC with ram_bytes of RAM (0: not known): 3584 MB from 30 GB
/// (a "32 GB" PC reports a little under 32), 2560 MB below
inline uint64_t cap(uint64_t ram_bytes) { return (ram_bytes >= (30ull << 30) ? 3584ull : 2560ull) << 20; }

}   // namespace igpu_budget
