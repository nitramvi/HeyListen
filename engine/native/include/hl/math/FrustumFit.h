// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the fit of a projected bounding box of the game's function at 0x80733be0 (NATIVE batch 2, rescue 7; docs/native-engine/b2-rescue7.md).
// A record holds an affine 3x4 block and a 4x4 projective block; a table of vertex lists (a two-level array of 12-byte points) is moved through both,
// the three axis ranges of the projected points are kept, and from them the function makes a 4x4 "fit" matrix (the projective block times a scale and a
// bias that map the range to [-1, 1], optionally snapped to a pixel grid given as two ints) plus four floats describing the range, and stores both in
// the record. The function's other mode (the table says 0) takes a different path with a translated callee; it is declined here.
// Pure arithmetic over a guest-memory read callback (the same shape as hl/c/hl_b2p21.h): nothing is written; the host stores what the kernel returns.
#ifndef HL_MATH_FRUSTUMFIT_H
#define HL_MATH_FRUSTUMFIT_H

#include <cstdint>

namespace hl::math {

struct FitMem {
    int (*read)(void* ctx, uint64_t addr, void* out, uint64_t n);   // 1 when the range is guest memory
    void* ctx;
};

enum : int {
    FIT_ANSWERED = 0,   // out says whether there is anything to store
    FIT_MODE0 = 1,      // the mode table says 0: another path, with a translated callee
    FIT_READ = 2,       // a guest read outside guest memory
    FIT_OVERLAP = 3,    // a store would land on bytes the guest reads after it
    FIT_VALUE = 4,      // a value Exact.h / ArmFma.h give up on
    FIT_BIG = 5,        // more points than the unit walks
};

struct FitOut {
    int store;          // 0: the function returns having stored nothing
    float rect[4];      // record +0x618, +0x61c, +0x620, +0x624
    float block[28];    // record +0x238 .. +0x2a7: the first twelve floats of the affine block copied, then the 4x4 fit matrix (four rows)
    bool total;         // the total policy answered
};

// rec: the record; idx: the call's third argument (picks a word of the mode table); pair: the pointer of the call's fourth argument (two ints: the grid's size)
int frustum_fit(const FitMem& mem, uint64_t rec, uint32_t idx, uint64_t pair, bool fz, FitOut& out);

}   // namespace hl::math

#endif
