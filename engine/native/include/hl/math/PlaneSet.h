// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the volume-plane builder of the game's leaf at 0x80731c40 (NATIVE batch 2, rescue 1; docs/native-engine/b2-rescue1.md).
// From a 4x4 matrix (its inverse maps a clip box to the eight corners of a volume) and a 3x4 affine matrix, the eight corners are built
// (x, y in {-1, 1}; z one of two given depths), mapped through both inverses, and then up to six face planes (and, with a reference direction,
// six "edge" planes) are made from them. A plane is four floats (unit normal, offset); every plane is merged into the caller's list (24 entries
// of 16 bytes and a count) unless a plane with the same normal is already there, in which case only the larger offset is kept.
// The kernel works on a copy of the list and tells which parts of it the guest would have written (so the host stores exactly those).
#ifndef HL_MATH_PLANESET_H
#define HL_MATH_PLANESET_H

#include <cstdint>

namespace hl::math {

constexpr int kPlaneCap = 0x18;   // entries in the list

struct PlaneList {
    uint32_t count;                // the count word (+0x490)
    float e[kPlaneCap][4];         // entries (+0x494 + 16 * i): normal x, y, z, offset
    uint8_t dirty[kPlaneCap];      // bit 0: the whole entry was written, bit 1: only its offset lane
    bool count_dirty;
};

struct PlaneSetIn {
    float m4[16];       // the 4x4 block (row-major, 16 floats)
    float m3[12];       // the 3x4 block
    float z_a, z_b;     // the two depths: corners 0, 1, 4, 5 take z_a, corners 2, 3, 6, 7 take z_b
    bool has_ref;       // a reference direction is given
    bool edges;         // ... and the edge planes are asked for
    float ref[3];
    int32_t face[24];   // six faces of four corner indices (0..7): the game's table
    bool fz;            // FPCR.FZ
};

// 1: answered (the list holds the result); 2: declined (the list is as it was; nothing is decided)
// (*total is set when the answer needed the total policy: the exact-zero fused sums and binary32 midpoints the fast policy declines)
int plane_set(const PlaneSetIn& in, PlaneList& list, bool* total = nullptr);

}   // namespace hl::math

#endif
