// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the game's relative-motion builder at 0x81b3a558 (NATIVE batch 2, group g4; docs/native-engine/b2-g4.md).
// Two pose records a (guest x1) and b (x2) of 0x50 bytes each, a step in seconds and a flag. The function copies b into the
// output object (+0x20), then writes two vectors of it:
//  - +0x70: the difference of the two records' vector at +0x30 with the pair at +0x40 / +0x44 / +0x48 added in binary64
//    ((a30 + a40) - (b30 + b40), (a34 + a44) - (b34 + b44), (a38 + a48) - (b38 + b48), (a3c + a48) - (b3c + b48)), narrowed,
//    then scaled by 1 / step;
//  - +0x80: the rotation between the two (each record's first 3 rows turned into a quaternion, hl/math/QuatRows.h = 0x801c0d7c, optionally
//    normalised with the estimate-and-two-Newton-steps reciprocal square root, the quaternion product of a with the
//    conjugate of b built by byte-table permutations whose tables the guest holds), turned into an axis and an angle (the angle by
//    0x81692750: a translated callee), axis * angle / step with the axis's sign following the product's w; or zero.
// The angle function stays the translated code's: it is a callback of the caller.
#ifndef HL_MATH_POSERATE_H
#define HL_MATH_POSERATE_H

#include <cstdint>

namespace hl::math {

struct PoseRateArgs {
    const uint8_t* out;   // the output object (only its address range is looked at: the output must not overlap the inputs)
    const uint8_t *a, *b;   // the pose records
    float dt;
    bool normalise;       // the flag's bit 0
    bool fz;              // the guest's FPCR.FZ (no other FPCR bit may be set: the caller declines)
    const uint8_t* tbl[5];   // the guest's five 16-byte permutation tables
    const uint8_t* thr;   // the guest's float threshold on the axis length (4 bytes)
    void* user;
    // the angle function of the product quaternion (0x81692750): its lane 0
    float (*angle)(void* user, const float v[4]);
};

struct PoseRateOut {
    float v70[4];   // stored at +0x70
    float v80[4];   // stored at +0x80
};

// 0: *o is the answer (the caller stores o and the 0x50 bytes of b at +0x20), 1: the output overlaps an input, 2: a value outside
// the exact rules. The callback may have run on a call that answers 2 (it only writes the caller's scratch).
int pose_rate(const PoseRateArgs& a, PoseRateOut& o);

}   // namespace hl::math

#endif
