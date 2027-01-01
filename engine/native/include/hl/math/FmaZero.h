// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// Guard::fma (hl/math/Exact.h) gives up on every fused sum that comes to zero. A sum of two binary64 values that comes to zero is
// exact (the product of two binary32 is exact in binary64, and a sum of two doubles is zero only when they cancel), and Arm's fused
// multiply-add gives the same zero (+0 unless both terms are -0): so the cancellation of two products is a case both sides agree on,
// and the one that parallel or identical rotations hit all the time. Everything else is Guard::fma's.
#ifndef HL_MATH_FMA_ZERO_H
#define HL_MATH_FMA_ZERO_H

#include "hl/math/Exact.h"

namespace hl::math {

// w + a * b, rounded once; a zero sum is allowed (exact), the rest by Guard::fma's rules
inline float fmz(Guard& g, float w, float a, float b) {
    const double s = (double)a * (double)b + (double)w;
    if (s == 0.0) return (float)s;
    return g.fma(w, a, b);
}

}   // namespace hl::math

#endif
