// (arc) The process's memory taken out of the working set once, at the title, on an integrated GPU (vk_draw.cpp start_trim_later).
//
// The driver keeps the pipeline cache file's whole data (6 GB on the MSI Claw 8 AI+, Arc 140V, 32 GB) and what the start-up precompile
// wrote in the process's memory, 25 to 28 GB private in play, most of it never read again. Left alone it stays in RAM until Windows is
// short of it and trims the process in the middle of play: 6.7 to 13 GB at once there, with 305 MB of RAM free at the least. Taken out
// once at the title, the pages in use come back as they are touched and the rest stays out: 9 minutes of Kokiri had 4.1 GB free at the
// least, 11.8 GB resident at the most and no trim. Nothing is freed or changed: a page touched later is read back, from RAM while
// Windows has not needed it, else from the page file.
//
// What is taken out: only the driver's blocks that stand from the precompile on (RX_VK_START_TRIM_SCOPE=1, the default). Taking the whole
// process out (=2, EmptyWorkingSet) had the GPU's queue wait 1.3 to 1.9 s behind a zone's load in 3 of 5 runs, never without it (0 of 6);
// the cause is not proven, and on an integrated GPU the driver's memory for textures and buffers is this same RAM. HL_MEM_ACCOUNT there:
// from the precompile's end through the whole play the private blocks outside the guest window of 1 GB and more held 1,862 MB and
// those of 2 to 16 MB 7,906 MB, not a megabyte more or less: the pipelines and the cache. The blocks between (textures, staging, 3.5 GB at the
// title, 8.5 GB in play) and the small heaps are left alone, and so is what is allocated after the precompile (snapshot at its end).
// RX_VK_START_TRIM=<s>: that many seconds after the precompile (10 by default on an integrated GPU; 0: never; a number turns it on for
// any GPU). Standard library only: tests/start_trim_test.cpp.
#pragma once
#include <cstdint>
#include <cstdlib>

namespace start_trim {
constexpr int kDefaultS = 10;
/// The seconds after the precompile's end, 0 never. Not a whole number of seconds: as unset
inline int after_s(const char* value, bool integrated) {
    const int def = integrated ? kDefaultS : 0;
    if (!value || !*value) return def;
    char* end = nullptr;
    const long s = strtol(value, &end, 10);
    if (*end || s < 0) return def;
    return s > 600 ? 600 : (int)s;
}
/// Whether it is worth it: the process holds a quarter of the PC's RAM or more. Under that nothing is short
inline bool worth(uint64_t resident_mb, uint64_t ram_mb) { return ram_mb && resident_mb >= ram_mb / 4; }
/// RX_VK_START_TRIM_SCOPE: 1 the driver's standing blocks, 2 the whole process; anything else as unset (1)
inline int scope(const char* value) { return value && value[0] == '2' && !value[1] ? 2 : 1; }
/// The block classes by reserved size, for the choice and the log
enum Block { kSmall, kPipelines, kMiddle, kHuge, kBlocks };   // under 2 MB, 2 to 16 MB, 16 MB to 1 GB, 1 GB and more
inline Block block(uint64_t reserved) {
    return reserved >= (1ull << 30) ? kHuge : reserved >= (16ull << 20) ? kMiddle : reserved >= (2ull << 20) ? kPipelines : kSmall;
}
inline bool cold(Block b) { return b == kPipelines || b == kHuge; }
}   // namespace start_trim
