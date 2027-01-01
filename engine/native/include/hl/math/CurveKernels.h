// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the curve segment evaluator of NATIVE batch 2, packet P31 (hl/math/CurveKernels.cpp). One call maps a key
// inside the cursor's interval [lo, hi] to a time on the table segment [entry i, entry i+1]: a cubic in t = (key - lo) / (hi - lo),
// whose four coefficients the cursor caches for the next call (armed). At t = 0 the answer is the segment's first time and at t = 1
// its second, so the curve is a time warp over the interval.
//
// The table: a record gives the dequantisation pair (u a + b for a keyframe value) and the count n; the table's header gives the
// tangent pair (v c0 + c1). The entries are (u, v) pairs of 16 or 8 bits. The caller reads what the call needs and passes it in.
#ifndef HL_MATH_CURVE_KERNELS_H
#define HL_MATH_CURVE_KERNELS_H

#include <cstdint>

namespace hl::math {

// the cursor (x1): lo, hi (key times, float bits at +0 and +4), index (+8), coefficients at +0xc (value_i),
// +0x10 (span * tangent_i),
// +0x14 (B), +0x18 (A), and the armed flag at +0x1c (nonzero: the coefficients are valid for this interval)
struct CurveCursor {
    float lo = 0, hi = 0;
    int32_t index = 0;
    uint8_t armed = 0;
    float coef[4] = {0, 0, 0, 0};   // D, C, B, A (+0xc, +0x10, +0x14, +0x18): the answer is A t^3 + B t^2 + C t + D
};

// the record (x0) and its table: a and b (+0x24, +0x28) map an entry's u component, c0 and c1 (the table's first 8 bytes) its
// v component; n (+0x12) counts the entries
struct CurveTable {
    float a = 0, b = 0, c0 = 0, c1 = 0;
    uint32_t n = 0;
};

// the entries the call reads: (u, v) of entry index (u_i, v_i) and of entry index + 1 (u_j, v_j); the caller reads only
// the ones the guest reads (entry index alone when index is the last entry; the header only when a segment is computed)
struct CurveInput {
    float key = 0;
    CurveCursor cursor;
    CurveTable table;
    uint32_t u_i = 0, v_i = 0, u_j = 0, v_j = 0;
};

struct CurveOutput {
    float result = 0;               // the answer (s0)
    bool stores = false;            // the coefficients and the armed flag are written: coef[] (D, C, B, A) and armed = 1
    float coef[4] = {0, 0, 0, 0};
};

// 1 answered (out holds the result and what to store), 0 declined (nothing to undo: the translation runs)
int curve_eval(const CurveInput& in, CurveOutput& out);

}  // namespace hl::math

#endif
