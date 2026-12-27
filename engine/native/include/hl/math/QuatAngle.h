// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the relative angle of two quaternions (guest 0x8031c540, NATIVE batch 2 group g18; notes in
// docs/native-engine/b2-g18.md). x0 and x1 are quaternions (x y z w, 16 bytes), x2 an optional output of three floats. With the inverse of the
// first (its conjugate over its squared length, or the plain conjugate when that length is tiny) the scalar part s of
// inverse(a) * b is formed; the answer is 2 * acos(min(|s|, 1)) (the arc cosine is the game's libm, kept translated and
// called back by the host). With an output, the rotation axis of the relative rotation is also stored, normalised
// (zero when its length is at most a threshold the guest keeps in its data, or below 2^-23), then rotated by the first
// quaternion's own rotation as the guest's twelve fused operations do.
//
// The kernel does everything but the arc cosine and the store: it gives the argument and the three floats; the host
// calls the translated arc cosine, doubles its result and stores the vector.
#ifndef HL_MATH_QUAT_ANGLE_H
#define HL_MATH_QUAT_ANGLE_H

#include <cstdint>

namespace hl::math {

struct QuatAngleOut {
    float acos_arg;   // the argument of the arc cosine
    float axis[3];    // the three floats for x2 (only when the call had an output)
};

// a, b: 16 bytes each. thr: the guest's threshold float (read by the host from the guest's data). want_axis: x2 was not zero.
// 0: done; 2: a value outside the exact rules (nothing to do, the translated function runs)
int quat_angle(const uint8_t* a, const uint8_t* b, float thr, bool want_axis, QuatAngleOut& out);

}   // namespace hl::math

#endif
