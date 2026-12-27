// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the call-free path of the object state step of the game's function at 0x80833760 (NATIVE batch 2, rescue 10; docs/native-engine/b2-rescue10.md).
// An object (x0) keeps a small state word and a table of per-state slots; the step advances the state, clears some fields of the record's slot blocks, draws one number
// from a shared xorshift generator (stored as a float in [0, 1) at +0x1f8), and then walks four child slots, handing every child that is present and not masked to a
// translated callee. This kernel answers the path on which no child is handed on (all unmasked children absent): the step's whole effect is then a set of stores.
// Everything else is declined before any store. Pure integer / memory logic over a read callback; the kernel keeps its own writes in an overlay (every read sees the
// writes before it, as the guest's would) and returns them as byte runs; the host stores them.
#ifndef HL_APP_OBJSTATESTEP_H
#define HL_APP_OBJSTATESTEP_H

#include <cstdint>

namespace hl::app {

struct OsMem {
    int (*read)(void* ctx, uint64_t addr, void* out, uint64_t n);   // 1 when the range is guest memory
    void* ctx;
};

enum : int {
    OS_ANSWERED = 0,
    OS_CALL = 1,       // the step hands a child to a translated callee
    OS_READ = 2,       // a guest read outside guest memory
    OS_OVERLAP = 3,    // an access to the function's own stack frame
    OS_BIG = 4,        // more byte runs than the unit returns
};

constexpr uint32_t kOsMaxRuns = 192;

struct OsRun {
    uint64_t addr;
    uint32_t len;      // 1..16
    uint8_t bytes[16];
};

struct OsArgs {
    uint64_t obj;      // x0
    uint32_t flags;    // w1 (its low byte masks the four children)
    uint32_t w2, w3, w4;
    uint64_t sp;
};

struct OsOut {
    uint32_t nruns;
    OsRun runs[kOsMaxRuns];
    int set_x0;        // 1: x0 comes back as x0val
    uint64_t x0val;
    int stage;         // coverage: 0 early return before the state update, 1 returned after the slot walk, 2 returned by the second walk
};

int obj_state_step(const OsMem& mem, const OsArgs& a, OsOut& out);

}   // namespace hl::app

#endif
