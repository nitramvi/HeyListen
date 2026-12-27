// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the curve segment evaluator of hl/math/CurveKernels.h, each float operation guarded by hl/math/Exact.h.
//
// The Hermite segment of keyframes i and j = i + 1 (values p_i, p_j = u a + b; tangents m_i, m_j = v c0 + c1; key times lo, hi):
//   span = hi - lo;   dt = p_j - p_i
//   A = span (m_i + m_j) - 2 dt          (fused: dt * -2 added to the product)
//   B = 3 dt - span (2 m_i + m_j)        (fused: dt * 3 added)
//   C = span m_i
//   D = p_i
//   answer = A t^3 + B t^2 + C t + D with t = (key - lo) / span
// In the code, time_* are the keyframe values p and value_* the tangents m. At t = 0 the answer is p_i and at t = 1 it is p_j, with
// slopes span m_i and span m_j at the ends (the Hermite basis). The last entry answers its own value alone, with no key (the guest
// returns before it reads the key); the span is still computed first, as the guest does.
// A call the guest answers with the stored coefficients (armed) evaluates the same polynomial: no table read.
//
// Fused operations: the guest's FMADD / FMLA round once; Guard::fma does the same (see Exact.h). The conversions of the 16- and 8-bit
// entries are exact (small integers). No contraction: the game is built with -ffp-contract=off.
#include "hl/math/CurveKernels.h"

#include "hl/math/Exact.h"

namespace hl::math {

namespace {

constexpr int kAnswered = 1;
constexpr int kDeclined = 0;

// the answer of the polynomial at t: result = fma(q, t, r) with q = t * fma(B, A, t) and r = fma(D, C, t), as the guest's order
float polynomial(Guard& g, float t, const float coef[4]) {
    const float D = coef[0], C = coef[1], B = coef[2], A = coef[3];
    const float p = g.fma(B, A, t);      // B + A t
    const float q = g.mul(t, p);         // t (B + A t)
    const float r = g.fma(D, C, t);      // D + C t
    return g.fma(r, q, t);               // r + q t
}

}  // namespace

int curve_eval(const CurveInput& in, CurveOutput& out) {
    Guard g;
    out.stores = false;
    // the guest computes the span before its branch, on every path: its flags are the same only if so
    const float lo = g.in(in.cursor.lo);
    const float hi = g.in(in.cursor.hi);
    if (!g.ok) return kDeclined;
    const float span = g.sub(hi, lo);
    if (!g.ok) return kDeclined;

    if (in.cursor.armed != 0) {
        // the cached coefficients: no table read, the key's position in the interval
        float coef[4];
        for (int k = 0; k < 4; k++) coef[k] = g.in(in.cursor.coef[k]);
        const float key = g.in(in.key);
        const float t = g.div(g.sub(key, lo), span);
        if (!g.ok) return kDeclined;
        out.result = polynomial(g, t, coef);
        return g.ok ? kAnswered : kDeclined;
    }

    // not armed: the segment of entry index, read from the table (the guest's index is never changed here)
    const int64_t n = in.table.n;
    const int64_t i = in.cursor.index;
    if (n < 1) return kDeclined;
    const float a = g.in(in.table.a);
    const float b = g.in(in.table.b);
    const float time_i = g.fma(b, (float)in.u_i, a);   // b + u a: the keyframe value (the conversion of a 16/8-bit component is exact)
    if (!g.ok) return kDeclined;
    if (i == n - 1) {
        out.result = time_i;
        return kAnswered;
    }
    if (i < 0 || i > n - 2) return kDeclined;   // the guest would read outside the table

    const float c0 = g.in(in.table.c0);
    const float c1 = g.in(in.table.c1);
    const float key = g.in(in.key);
    const float time_j = g.fma(b, (float)in.u_j, a);
    const float value_i = g.fma(c1, (float)in.v_i, c0);   // c1 + v c0: the tangent (the table header's pair)
    const float value_j = g.fma(c1, (float)in.v_j, c0);
    if (!g.ok) return kDeclined;

    const float dt = g.sub(time_j, time_i);
    const float sum = g.add(value_i, value_j);
    const float wi2 = g.fma(value_j, value_i, 2.0f);       // value_j + 2 value_i
    const float coef[4] = {
        time_i,                                          // D
        g.mul(span, value_i),                            // C
        g.fma(-g.mul(span, wi2), dt, 3.0f),             // B: -(span (2 w_i + w_j)) + 3 dt
        g.fma(g.mul(span, sum), dt, -2.0f),             // A: span (w_i + w_j) - 2 dt
    };
    if (!g.ok) return kDeclined;

    out.result = polynomial(g, g.div(g.sub(key, lo), span), coef);
    if (!g.ok) return kDeclined;
    out.stores = true;
    for (int k = 0; k < 4; k++) out.coef[k] = coef[k];
    return kAnswered;
}

}  // namespace hl::math
