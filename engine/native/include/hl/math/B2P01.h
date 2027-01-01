// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: NATIVE batch 2, packet P01 (docs/native-engine/b2-p01.md). Four small kernels of the physics code, each
// written as what it computes (a half-space octant lookup, the box of an affine-transformed point set, the set-up of a contact pair,
// a size-class pool pop), with the exactness rules of hl/math/Exact.h and hl/math/Vec.h. A kernel reads the guest's memory through
// GuestMem, decides everything BEFORE it reports an answer, and writes nothing itself: the host stores the outputs (through the
// replay module's store, so that a check build can log them). A kernel that declines leaves its outputs unspecified and the caller
// runs the translated function.
#ifndef HL_MATH_B2P01_H
#define HL_MATH_B2P01_H

#include <cstdint>
#include <cstring>

namespace hl::math {

// The guest's memory, as the kernels see it: `map` turns a guest address into a host pointer (the caller guarantees n bytes there).
// Reads that fall inside the output range [avoid_lo, avoid_hi) set `clash`: the translated function reads them after its own
// earlier stores, the kernel before any, so such a call is declined.
struct GuestMem {
    const uint8_t* (*map)(void* user, uint64_t guest) = nullptr;
    void* user = nullptr;
    uint64_t avoid_lo = 0, avoid_hi = 0;
    bool clash = false;

    const uint8_t* at(uint64_t a, uint32_t n) {
        if (a < avoid_hi && a + n > avoid_lo) clash = true;
        return map(user, a);
    }
    template <class T>
    T get(uint64_t a) {
        T v;
        std::memcpy(&v, at(a, sizeof(T)), sizeof(T));
        return v;
    }
};

enum : int { K_ANSWERED = 0, K_OVERLAP = 1, K_VALUE = 2, K_PATH = 3 };

// ---- 0x81a043b0: which octant of a local frame a vector lies in ----
// obj + 0x38 holds a signed offset (from obj + 0x38) to a table of eight 12-byte entries; obj + 0x80 / 0x90 / 0xa0 are the rows of a
// 3x3 matrix (16 bytes each). The vector at `vec` is taken into the frame (matrix transposed times the vector, binary32, in the
// guest's operation order, all four lanes of the guest's registers evaluated and tested); the octant index is the sign pattern of
// its x, y, z (bit 0, 1, 2: lane below zero). Output (16 bytes at the guest's out): the table entry's three words, then the index
// ORed into the word 0x3f000000. Result register x0 = obj + 0x38.
struct OctantOut {
    uint32_t words[4];
    uint64_t x0;
};
int octant_lookup(GuestMem& m, uint64_t obj, uint64_t vec, bool fz, OctantOut& out);

// ---- 0x8170a4e0: the box of a point set under an affine map, with outward rounding ----
// n points of three floats (stride 12) at pts; mat: three rows of four floats (+0, +0x10, +0x20), then floats at +0x30 .. +0x4c
// (an offset pair and a margin); init: a vector of four floats (a large positive limit; its negation starts the maximum). Each point
// is mapped (row0 x + row1 y) + row2 z, the lane-wise minimum and maximum kept (Arm's fmin / fmax); the eight lane values are then
// moved outward in binary64 by one half unit in the last place of a float and narrowed (Exact.h's outward_min / outward_max).
// n <= 0 gives (init, -init). out32 = the 8 floats stored at the guest's out (minima first).
int affine_box(GuestMem& m, uint64_t pts, int32_t n, uint64_t mat, uint64_t init, bool fz, uint32_t out32[8]);

// ---- 0x81977e78: the set-up of a contact pair record ----
struct PairArgs {
    uint64_t rec, world, obj_a, obj_b, pair_a, pair_b, info, owner;   // x0 .. x7
    uint64_t vtable_slot;   // guest address of the word holding the record's table pointer (+0x10 is stored)
    uint64_t perm_table;    // guest address of the 16-byte lane permutation used on the two points' vectors
    bool fz;
};
struct PairOut {
    uint64_t vtbl;        // +0x00
    uint64_t damp_raw;    // +0x40
    uint32_t scale[2];    // +0x48 (two binary32 words)
    uint64_t world_word;  // +0x98
    uint8_t kind;         // +0x31
    uint8_t mode;         // +0x32
    uint8_t flag;         // +0x114
    uint8_t distinct;     // +0x117
    uint32_t rows[8];     // +0x120 .. +0x13f
    uint32_t count_a;     // +0x140
    uint32_t count_b;     // +0x144
    uint32_t count_c;     // +0x150
};
int pair_init(GuestMem& m, const PairArgs& a, PairOut& out);

// ---- 0x817269e8: take a block from a size-class pool (the fast path) ----
// pool + 0x18 points at nine-or-so 0x48-byte class records (a stack of block pointers, its depth at +0x40). *size_ptr is rounded up
// to the class size; the top block of the class is popped. Declines (K_PATH) a size above 0x2010 and an empty class (the translated
// function refills through a virtual call and forwards the big sizes through one).
struct PoolPopOut {
    uint64_t new_size;     // stored at size_ptr
    uint64_t depth_addr;   // guest address of the depth word
    uint32_t depth;        // its new value
    uint64_t block;        // result x0
};
int pool_pop(GuestMem& m, uint64_t pool, uint64_t size_ptr, PoolPopOut& out);

}   // namespace hl::math

#endif
