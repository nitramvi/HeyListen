// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the body of the game's skinning pose step at 0x81b56000 (NATIVE batch 2, group g4c; docs/native-engine/b2-g4c.md).
// An array of n pose elements of 0x40 bytes (three rows of a rotation, then a 16-byte vector at +0x30) becomes an array of n output
// elements of 0x20 bytes: a quaternion (the rows' quaternion, hl/math/QuatRows.h = 0x801c0d7c, turned into the reference's hemisphere:
// negated when its dot product with the reference is below zero) and the element's vector scaled lane by lane by a pair of floats
// (x, y, x, y), the fourth lane then zeroed, and multiplied as a quaternion by the first (permutation tables of the guest, as
// hl/math/PoseRate.h's product), the first three lanes negated. The reference of element 0 is a vector the caller gives; the
// reference of every later element is element 0's output quaternion. Pure: it reads and writes the buffers it is given.
#ifndef HL_MATH_SKINPOSE_H
#define HL_MATH_SKINPOSE_H

#include <cstdint>

namespace hl::math {

struct SkinPoseArgs {
    const uint8_t* in;       // n elements of 0x40 bytes
    uint32_t n;              // at least 1 (the guest always does element 0)
    const uint8_t* ref;      // 16 bytes: the reference of element 0 (four floats)
    const uint8_t* scale;    // 8 bytes: two floats, used as (x, y, x, y)
    const uint8_t* tbl[5];   // the guest's five 16-byte byte-permutation tables
    bool fz;                 // the guest's FPCR.FZ (no other FPCR bit may be set: the caller declines)
};

// 0: out holds 8 floats an element (the quaternion, then the vector; 0x20 bytes: the guest's output elements) for the n elements;
// 2: a value outside the exact rules (out unspecified, nothing else touched)
int skin_pose(const SkinPoseArgs& a, float* out);

}   // namespace hl::math

#endif
