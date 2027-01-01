// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the vertex transform and push-out of the game's function at 0x81b409e0 (NATIVE batch 2, rescue 10; docs/native-engine/b2-rescue10.md).
// A list of 16-byte entries names, for each, a source vector (moved by a 4x4 block) and an output slot; mode 1 stores the moved vector, modes 3 and 2 keep a
// stored vector at least a distance away from it (a push-out along the difference, a scalar limit in mode 2 that also records the distance in a float array).
// The function wraps the work in a profiler scope; only the path where the thread's profiler record is absent (no call at all) is answered here.
// Pure arithmetic over a guest-memory read callback: nothing is written; the host stores what the kernel returns.
#ifndef HL_MATH_VERTEXPUSH_H
#define HL_MATH_VERTEXPUSH_H

#include <cstdint>

namespace hl::math {

struct VpMem {
    int (*read)(void* ctx, uint64_t addr, void* out, uint64_t n);   // 1 when the range is guest memory
    void* ctx;
};

enum : int {
    VP_ANSWERED = 0,
    VP_PROFILER = 1,   // the thread's profiler record is missing or present: the scope calls (translated) callees
    VP_READ = 2,       // a guest read outside guest memory
    VP_OVERLAP = 3,    // a store would land on bytes the guest reads after it (or on its frame)
    VP_VALUE = 4,      // a value Exact.h gives up on
    VP_BIG = 5,        // more entries than the unit walks
};

constexpr uint32_t kVpMaxEntries = 1024;

struct VpStore {
    uint64_t addr;
    uint32_t len;       // 4 or 16
    uint8_t bytes[16];
};

struct VpArgs {
    uint64_t x0, x1, x2, x3;   // the four records (see the doc)
    uint64_t tpidr;            // the guest's thread pointer
    uint64_t sp;               // the stack pointer at the call
    uint32_t s0;               // the float argument's bits
};

struct VpOut {
    uint32_t nstores;
    VpStore stores[kVpMaxEntries * 2];   // distinct addresses, final values
    uint32_t fpsr_add;                   // cumulative flags the guest raises (division by zero of the second lane)
    int set_x0;                          // 1: x0 comes back as x0val (the thread's profiler slot)
    uint64_t x0val;
    uint32_t path[10];                   // coverage counters by branch (mode 1; mode 3: near, exit, push, skip; mode 2: dist, pos, push, skip)
};

int vertex_push(const VpMem& mem, const VpArgs& a, VpOut& out);

}   // namespace hl::math

#endif
