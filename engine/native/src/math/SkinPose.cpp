// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the pose step's body of hl/math/SkinPose.h. The operations are the guest's, in its order and lane layout (no
// fused operation: the guest's multiplies and adds are separate); every block of four-lane operations is tested by Block (hl/math/Vec.h):
// a value the translation and x86 might tell differently (NaN, infinity, a subnormal under FZ, a result near the smallest normal) makes
// the call give up with nothing used.
#include "hl/math/SkinPose.h"

#include <cstring>

#include "hl/math/Exact.h"
#include "hl/math/QuatRows.h"
#include "hl/math/Vec.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

template <int I0, int I1, int I2, int I3> inline F4 sh(F4 x) { return _mm_shuffle_ps(x, x, _MM_SHUFFLE(I3, I2, I1, I0)); }

// TBL of one register: a byte index of 16 or more gives zero
inline F4 tbl16(F4 src, const uint8_t* idx) {
    const __m128i m = _mm_adds_epu8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(idx)), _mm_set1_epi8(0x70));
    return fb(_mm_shuffle_epi8(ib(src), m));
}

// ((m0 + m1) + (m2 + m3)) in every lane: the guest's two pairwise adds
inline F4 sum4(Block& b, F4 m) {
    const F4 t = b.add(m, sh<1, 0, 3, 2>(m), lanes(5));   // lanes 0 and 2: m0 + m1, m2 + m3
    return bcast<0>(b.add(t, sh<2, 2, 2, 2>(t), lanes(1)));
}

inline F4 sign_flip(F4 x, F4 mask) { return fb(_mm_xor_si128(ib(x), _mm_and_si128(ib(mask), _mm_set1_epi32((int)0x80000000u)))); }

}   // namespace

int skin_pose(const SkinPoseArgs& a, float* out) {
    Block b(a.fz);
    uint64_t sc64;
    std::memcpy(&sc64, a.scale, 8);
    const F4 sc = fb(_mm_set1_epi64x((long long)sc64));   // LD1R {v.2d}: the pair twice
    const F4 lane3_off = fb(_mm_setr_epi32(-1, -1, -1, 0));
    const F4 neg3 = fb(_mm_setr_epi32((int)0x80000000u, (int)0x80000000u, (int)0x80000000u, 0));
    float r0[4];
    std::memcpy(r0, a.ref, 16);
    F4 ref = load4(r0);
    for (uint32_t i = 0; i < a.n; i++) {
        const uint8_t* e = a.in + (size_t)i * 0x40;
        alignas(16) float q4[4];
        if (quat_from_rows(e, q4)) return 2;
        F4 q = load4(q4);
        // the hemisphere: the dot product with the reference below zero (a NaN is not) negates the quaternion
        const F4 dot = sum4(b, b.mul(ref, q));
        const F4 neg = _mm_cmplt_ps(dot, _mm_setzero_ps());
        q = sign_flip(q, neg);
        // the vector scaled lane by lane (all four lanes are multiplied and tested), the fourth lane then zero
        float v4[4];
        std::memcpy(v4, e + 0x30, 16);
        const F4 v = _mm_and_ps(b.mul(sc, load4(v4)), lane3_off);
        // the quaternion product, as the guest's permutation tables build it
        const F4 p0 = tbl16(v, a.tbl[0]), p1 = tbl16(v, a.tbl[1]);
        const F4 p2 = tbl16(q, a.tbl[2]), p3 = tbl16(q, a.tbl[3]);
        const F4 m4 = b.mul(p1, p3), m5 = b.mul(p0, p2), m0 = b.mul(p0, p3), m1 = b.mul(p1, p2);
        const F4 h = b.sub(m4, m5);
        const F4 s = b.add(m1, m0);
        const F4 t = b.sub(tbl16(h, a.tbl[4]), s);
        const F4 r = fb(_mm_xor_si128(ib(t), ib(neg3)));   // (-t0, -t1, -t2, t3)
        store4(out + 8 * (size_t)i, q);
        store4(out + 8 * (size_t)i + 4, r);
        if (i == 0) ref = q;   // the reference of the later elements: element 0's output quaternion
    }
    return b.ok() ? 0 : 2;
}

}   // namespace hl::math
