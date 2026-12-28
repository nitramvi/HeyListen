// (arc) The process's memory taken out of the working set once, at the title, on an integrated GPU (vk_draw.cpp start_trim_later).
//
// The driver keeps the pipeline cache file's whole data (6 GB on the MSI Claw 8 AI+, Arc 140V, 32 GB) and what the start-up precompile
// wrote in the process's memory, 25 to 28 GB private in play, most of it never read again. Left alone it stays in RAM until Windows is
// short of it and trims the process in the middle of play: 6.7 to 13 GB at once there, with 305 MB of RAM free at the least. Taken out
// once at the title, the pages in use come back as they are touched and the rest stays out: 9 minutes of Kokiri had 4.1 GB free at the
// least, 11.8 GB resident at the most and no trim. Nothing is freed or changed: a page touched later is read back, from RAM while
// Windows has not needed it, else from the page file.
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
}   // namespace start_trim
