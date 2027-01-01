// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the game's rotation-rows-to-quaternion leaf at 0x801c0d7c (34 direct callers; NATIVE batch 2, group g4).
// x0 receives a quaternion (x, y, z, w) of the three rows of floats at x1, +0x10 and +0x20 (only their first three lanes are read):
// the branch on the sign of the third row's z, then on two diagonal terms, picks which component is computed as 1 + the trace
// pieces; the four components are then divided by the length of the vector (the sum of the four squares, as (q0^2 + q1^2) +
// (q2^2 + q3^2), square-rooted) or, when the exponent of that sum is zero, multiplied by zero.
#ifndef HL_MATH_QUATROWS_H
#define HL_MATH_QUATROWS_H

#include <cstdint>

namespace hl::math {

// 0: q is the answer; 2: a value outside the exact rules (q untouched). Nothing is written to the rows.
int quat_from_rows(const uint8_t* rows, float q[4]);

}   // namespace hl::math

#endif
