// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the relative-motion builder of hl/math/PoseRate.h. The operations are the guest's, in its order and lane
// layout; the vector parts are tested block by block (hl/math/Vec.h), the binary64 part by Guard (hl/math/Exact.h): any value the two
// do not agree on makes the call give up with nothing written.
#include "hl/math/PoseRate.h"

#include <cstring>

#include "hl/math/Exact.h"
#include "hl/math/QuatRows.h"
#include "hl/math/Vec.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

inline float rdf(const uint8_t* p) {
    float f;
    std::memcpy(&f, p, 4);
    return f;
}
template <int I0, int I1, int I2, int I3> inline F4 sh(F4 x) { return _mm_shuffle_ps(x, x, _MM_SHUFFLE(I3, I2, I1, I0)); }
inline bool overlap(uintptr_t a0, uintptr_t a1, uintptr_t b0, uintptr_t b1) { return a0 < b1 && b0 < a1; }

// TBL of one register: a byte index of 16 or more gives zero
inline F4 tbl16(F4 src, const uint8_t* idx) {
    const __m128i m = _mm_adds_epu8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(idx)), _mm_set1_epi8(0x70));
    return fb(_mm_shuffle_epi8(ib(src), m));
}

// the four squares of m summed as the guest's two pairwise adds do, ((m0 + m1) + (m2 + m3)), in every lane
inline F4 sum4(Block& b, F4 m) {
    const F4 t = b.add(m, sh<1, 0, 3, 2>(m), lanes(5));   // lanes 0 and 2: m0 + m1, m2 + m3
    return bcast<0>(b.add(t, sh<2, 2, 2, 2>(t), lanes(1)));
}

// 1 / sqrt(s) as the guest makes it: the estimate, then two steps e = e * (3 - s e e) / 2 (s broadcast, a positive normal)
inline F4 inv_sqrt(Block& b, F4 s) {
    F4 e = b.rsqrte_b(s, lanes(15));
    F4 r = b.rsqrts(s, b.mul(e, e), lanes(15));
    e = b.mul(e, r);
    r = b.rsqrts(s, b.mul(e, e), lanes(15));
    return b.mul(e, r);
}

// the vector times the reciprocal of its length, or times zero when its squared length is not above the largest subnormal
inline F4 normalise(Block& b, F4 q) {
    const F4 s = sum4(b, b.mul(q, q));
    const M4 above = b.above_subnormal(s, lanes(15));
    const F4 e = _mm_movemask_ps(fb(above)) & 1 ? inv_sqrt(b, s) : _mm_setzero_ps();
    return b.mul(q, e);
}

}   // namespace

int pose_rate(const PoseRateArgs& a, PoseRateOut& o) {
    const uintptr_t o0 = reinterpret_cast<uintptr_t>(a.out) + 0x20, o1 = reinterpret_cast<uintptr_t>(a.out) + 0x90;
    const uintptr_t pa = reinterpret_cast<uintptr_t>(a.a), pb = reinterpret_cast<uintptr_t>(a.b);
    if (overlap(pa, pa + 0x4c, o0, o1) || overlap(pb, pb + 0x50, o0, o1)) return 1;

    // the difference vector: floats widened, summed in pairs, subtracted, narrowed
    Guard g;
    auto ld = [&](const uint8_t* r, int off) { return static_cast<double>(g.in(rdf(r + off))); };
    const double a30 = ld(a.a, 0x30), a34 = ld(a.a, 0x34), a38 = ld(a.a, 0x38), a3c = ld(a.a, 0x3c);
    const double a40 = ld(a.a, 0x40), a44 = ld(a.a, 0x44), a48 = ld(a.a, 0x48);
    const double b30 = ld(a.b, 0x30), b34 = ld(a.b, 0x34), b38 = ld(a.b, 0x38), b3c = ld(a.b, 0x3c);
    const double b40 = ld(a.b, 0x40), b44 = ld(a.b, 0x44), b48 = ld(a.b, 0x48);
    const double d0 = g.sub(g.add(a30, a40), g.add(b30, b40));
    const double d1 = g.sub(g.add(a34, a44), g.add(b34, b44));
    const double d2 = g.sub(g.add(a38, a48), g.add(b38, b48));
    const double d3 = g.sub(g.add(a3c, a48), g.add(b3c, b48));
    const F4 diff = _mm_setr_ps(g.narrow(d0), g.narrow(d1), g.narrow(d2), g.narrow(d3));
    if (!g.ok) return 2;

    Block b(a.fz);
    b.chk(_mm_set1_ps(a.dt), lanes(1));
    const F4 dt = _mm_set1_ps(a.dt);
    // the quaternions of the two records
    alignas(16) float qa4[4], qb4[4];
    if (quat_from_rows(a.a, qa4) || quat_from_rows(a.b, qb4)) return 2;
    F4 qa = load4(qa4), qb = load4(qb4);
    b.chk(qa, lanes(15));
    b.chk(qb, lanes(15));
    if (!b.ok()) return 2;
    if (a.normalise) {
        qa = normalise(b, qa);
        qb = normalise(b, qb);
    }
    // the conjugate of b: x, y, z negated, w as it is
    const F4 cj = fb(_mm_xor_si128(ib(qb), _mm_setr_epi32((int)0x80000000u, (int)0x80000000u, (int)0x80000000u, 0)));
    // the product of a with the conjugate, from the guest's permutation tables
    const F4 p2 = tbl16(qa, a.tbl[0]), p0 = tbl16(qa, a.tbl[1]), p3 = tbl16(cj, a.tbl[2]), p1 = tbl16(cj, a.tbl[3]);
    const F4 m5 = b.mul(p2, p3), m4 = b.mul(p0, p1), m1 = b.mul(p2, p1), m0 = b.mul(p0, p3);
    const F4 h = b.sub(m4, m5);
    const F4 s = b.add(m0, m1);
    const F4 t = b.sub(tbl16(h, a.tbl[4]), s);
    // (-t0, -t1, -t2, t3)
    const F4 r = fb(_mm_xor_si128(ib(t), _mm_setr_epi32((int)0x80000000u, (int)0x80000000u, (int)0x80000000u, 0)));
    if (!b.ok()) return 2;

    alignas(16) float rv[4];
    store4(rv, r);
    const float ang = a.angle(a.user, rv);
    F4 v80 = _mm_setzero_ps();
    // FCMP s0, #0 then B.LE: zero, negative, NaN (and, under FZ, a subnormal, which reads as zero) take the zero path
    const bool pos = a.fz ? (bits(ang) & 0x7f800000u) != 0 && ang > 0.0f : ang > 0.0f;
    if (pos) {
        const F4 sq = b.mul(r, r);
        const F4 len2 = bcast<0>(b.add(b.add(sq, bcast<1>(sq), lanes(1)), bcast<2>(sq), lanes(1)));
        // (m0 + m1) + m2 against the guest's threshold; not above (or unordered) is the zero path
        float thr = rdf(a.thr);
        if (a.fz && (bits(thr) & 0x7f800000u) == 0) thr = 0.0f;
        b.chk(_mm_set1_ps(thr), lanes(1));
        b.chk(_mm_set1_ps(ang), lanes(1));
        if (!b.ok()) return 2;
        if (lane0(len2) > thr) {
            const M4 above = b.above_subnormal(len2, lanes(15));
            const F4 e = _mm_movemask_ps(fb(above)) & 1 ? inv_sqrt(b, len2) : _mm_setzero_ps();
            const F4 q = b.div(_mm_set1_ps(ang), dt, lanes(1));   // angle / step
            const F4 axis = b.mul(r, e);
            // the axis's sign follows the sign of the product's w (a negative non-zero w flips it)
            const bool neg = lane<3>(r) < 0.0f;
            const F4 flip = fb(_mm_set1_epi32(neg ? (int)0x80000000u : 0));
            v80 = b.mul(fb(_mm_xor_si128(ib(axis), ib(flip))), bcast<0>(q));
        }
    }
    // +0x70: the difference over the step
    const F4 inv = b.div(_mm_set1_ps(1.0f), dt, lanes(1));
    const F4 v70 = b.mul(diff, bcast<0>(inv));
    if (!b.ok()) return 2;
    store4(o.v70, v70);
    store4(o.v80, v80);
    return 0;
}

}   // namespace hl::math
