// Copyright (C) 2026 Sacrappy
//
// (MEM1) The rules of the write-back put off until the CPU touches the page (vk_memory.cpp, RX_VK_WB_TOUCH), without Vulkan, so a small
// program can test them (tests/test_wb_touch.py). It is WBL1's mechanism (RX_VK_WB_LAZY, ProjectReLink's by pixl27: a page put off is
// no-access in the game's address space until written back) made exact and freed of the write-back diff's shadow:
//  - no periodic flush: a page waits in the mirror until something needs it in guest memory;
//  - the first touch of such a page by any thread (a read or a write) faults; the handler copies the region's pending pages from their
//    mirrors into the pools' imports on the GPU (after everything submitted), waits for that copy, and only then gives the pages back.
//    Exact: the touch sees the GPU's words, never guest memory's older ones. A page whose writing submission was not done on the GPU by
//    then stays pending; the touch goes on (it could not have been waited for by the game) and the page is guarded again after it;
//  - a page that cannot be guarded (large pages, a refused VirtualProtect, more than 32 pools) is not put off;
//  - a pool whose pages fault more than `limit` times within `window` frames goes back to the write-back at the submission's end (it is
//    read every frame: faults would cost more than the copies), and says so in the log; RX_VK_WB_TOUCH_PROMOTE=0: never.
// On by default on Windows where RX_VK_WB_LAZY is on (RX_VK_WB_TOUCH=0: off): an exact cut that lowers work (960M: 6-9 ms a frame, the 3050
// and an AMD iGPU laptop: neutral; STALE 0, RX_VK_DRAW_CHECK clean, the same pictures).
// And (RX_VK_WB_OWN_STAMP, on with it) the GPU's own stamps are not taken for CPU writes: every written binding stamps its pages
// (vk_draw.cpp memory_stamp_gpu), so the next mirror sync found each page the GPU writes "written by the CPU lately" and WBL1 never put
// one off (the 960M in Market: 744-873 pages a frame "not put off (the CPU wrote them lately)", 0 put off).
#pragma once
#include <cstdint>
#include <cstdlib>

namespace wb_touch {

/// RX_VK_WB_TOUCH: on unless set to 0 (default on, Windows; it works only where RX_VK_WB_LAZY is on: the measured slow link, or forced)
inline bool on(const char* env) { return !(env && *env) || std::atoi(env) != 0; }

/// RX_VK_WB_OWN_STAMP: 1 on, 0 off; unset: on with RX_VK_WB_TOUCH
inline bool own_stamp(const char* env, bool touch) {
    if (env && *env) return std::atoi(env) != 0;
    return touch;
}

/// A mirror sync's dirty page: a CPU write, unless its generation is the one the page had when the GPU's write-back last looked at it
/// (the stamp of the GPU's own binding). own_gen 0: never looked at
inline bool cpu_wrote(bool dirty, uint32_t page_gen, uint32_t own_gen, bool own_rule) {
    if (!dirty) return false;
    return !(own_rule && own_gen && page_gen == own_gen);
}

/// Shadowless put off: with the touch rule a page needs no shadow (its write-back is a whole-page copy into the import, never a diff)
inline bool page_known(bool touch, bool shadow_known) { return touch || shadow_known; }

/// After the settle's copy and its fence: may the page be given back as written back? Only if its writer was done on the GPU by then
inline bool settled(uint64_t writer_value, uint64_t reached) { return writer_value <= reached; }

/// After arming: the page stays put off only when nothing the CPU wrote is unaccounted for: its generation as it was when it was chosen
/// (the captures' stamps) and no write mark since the last scan (the soft write watch, or GetWriteWatch; marked < 0: not known)
inline bool keep_after_arm(uint32_t gen_now, uint32_t gen_chosen, int marked) { return gen_now == gen_chosen && marked == 0; }

/// The faults of a pool over a window of frames: true when the pool is to be promoted (written back at the submission's end again)
struct Faults {
    uint32_t from = 0;    // (the frame the window began)
    uint32_t count = 0;
};
inline bool note_fault(Faults& f, uint32_t frame, uint32_t window, uint32_t limit) {
    if (!limit) return false;
    if (frame - f.from >= window) f.from = frame, f.count = 0;
    return ++f.count > limit;
}

/// RX_VK_WB_TOUCH_PROMOTE (default 32 faults; 0: never promoted: each fault waits a GPU copy behind up to a frame of work, ~100 ms on the
/// 960M, so a pool read every frame must go back within a few frames) and RX_VK_WB_TOUCH_WINDOW (default 60 frames, at least 1)
inline uint32_t promote_limit(const char* env) {
    if (env && *env) {
        const long v = std::atol(env);
        return v < 0 ? 0u : (uint32_t)v;
    }
    return 32;
}
inline uint32_t window_frames(const char* env) {
    if (env && *env) {
        const long v = std::atol(env);
        return v < 1 ? 1u : (uint32_t)v;
    }
    return 60;
}

/// RX_VK_WB_TOUCH_WAIT_MS (default 250): how long a fault waits for the locks the settle needs before it lets the touch see guest memory as
/// it is (counted as a stale touch: the bar is 0)
inline uint32_t wait_ms(const char* env) {
    if (env && *env) {
        const long v = std::atol(env);
        return v < 1 ? 1u : (uint32_t)v;
    }
    return 250;
}

}   // namespace wb_touch
