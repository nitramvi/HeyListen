// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the box frame kernel of NATIVE batch 2, packet P09 (TRIAGE1): eight corners of a box, from the four
// homogeneous rows of its input, as eight projected points, and four face planes (unit normal and offset) through them.
// Written from what it computes; see docs/native-engine/b2-p09.md for the formulas and the guest's order of operations.
//
// Every float operation goes through hl/math/Exact.h's Guard: a NaN, infinity, subnormal, or a result the exact rules do not cover
// makes the kernel decline (returns kDeclined and writes nothing). The output is the 40 words the guest stores at +8 .. +0xa8.
#ifndef HL_MATH_BOXFRAME_H
#define HL_MATH_BOXFRAME_H

#include <cstdint>

namespace hl::math {

constexpr int kBoxFrameAnswered = 0;
constexpr int kBoxFrameDeclined = 2;
constexpr int kBoxFrameWords = 40;   // the output: words 0..3 face 1 (normal, offset), 4..7 face 2, 8..11 face 3, 12..15 face 4,
                                     // 16..39 the eight projected corners A..H (three floats each)

// in: the 16 floats the guest reads at x1 (rows of four: row r = in[4r .. 4r+3]). mode: the guest's w2 (only 0, 1 and >= 2 matter).
// out: the 40 words, in the guest's order. Returns kBoxFrameAnswered or kBoxFrameDeclined; out is untouched on a decline.
int box_frame(const float in[16], uint32_t mode, float out[kBoxFrameWords]);

}  // namespace hl::math

#endif
