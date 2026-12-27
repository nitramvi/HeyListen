// Copyright (C) 2026 Sacrappy

// HeyListen native engine: path A of the record update of the game's function at 0x80210ae0 (NATIVE batch 2, rescue 10; docs/native-engine/b2-rescue10.md).
// An owner (x1) holds a table of 0x4c-byte records; an entity (x2) picks one by a signed byte (+0x96, negative returns at once). The update recomputes the record's
// fields from two rounded-to-a-ten-thousandth float sums (frinta), a few compares and a division, writes the owner's progress float (+0x3c), and ends by setting a flag
// word of the entity. Path A is the one on which no translated callee is reached: the entity has no sub-record, the record's flag word has none of the bits that send
// the function elsewhere, the entity's float at +0xbc is negative, the record's state floats fall in the common order and the owner has no list (+0x30).
// Every other path is declined before any store. The kernel works on a copy of the guest memory it touches (a write overlay: every byte written is "dirty" and read
// back from the copy), returns the dirty bytes as runs, and the host stores them.
#ifndef HL_APP_RECORDSTEP_H
#define HL_APP_RECORDSTEP_H

#include <cstdint>

namespace hl::app {

struct RsMem {
    int (*read)(void* ctx, uint64_t addr, void* out, uint64_t n);   // 1 when the range is guest memory
    void* ctx;
};

enum : int {
    RS_ANSWERED = 0,
    RS_PATH = 1,       // a path other than A (a callee, or a branch A does not cover)
    RS_READ = 2,       // a guest read outside guest memory
    RS_OVERLAP = 3,    // an access to the function's own frame
    RS_VALUE = 4,      // a value Exact.h / ArmFma.h give up on
    RS_BIG = 5,
};

constexpr uint32_t kRsMaxRuns = 48;

struct RsRun {
    uint64_t addr;
    uint32_t len;      // 1..16
    uint8_t bytes[16];
};

struct RsArgs {
    uint64_t x1, x2;   // the owner and the entity (x0, the context, is not used on path A)
    uint64_t sp;
    bool fz;           // FPCR.FZ
};

struct RsOut {
    uint32_t nruns;
    RsRun runs[kRsMaxRuns];
    int total;         // the total policy answered
    int why;           // coverage: which branch of path A said RS_PATH (1.. in the order of the code)
    int stage;         // coverage: 0 returned at once, 1 skipped the sum block (the owner's flag), 2 full path, with the e2c block 4, flag change 8
};

int record_step(const RsMem& mem, const RsArgs& a, RsOut& out);

}   // namespace hl::app

#endif
