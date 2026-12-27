// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine (NATIVE batch 2, group g11): the Arm vector operations the straight-line vector units of this group
// are written with, on four-lane SSE registers. Data moves (TBL, ZIP, EXT, DUP, INS) are exact by construction; the arithmetic
// goes through hl::math::Block (hl/math/Vec.h), which tests every lane for the translation's own fast-path rules once per unit
// (give up: the caller runs the translated code). Added here because the shared headers have no fused multiply-add by lane and
// no reciprocal estimate: FMLA / FMLS (one rounding, the hardware's FMA), FRECPE (Arm's 9-bit table rule, normal inputs whose
// reciprocal is a normal number), FRECPS (2 - a b, one rounding).
// A 64-bit (.2S, D) or 32-bit (S) result zeroes the register's upper lanes, as the guest's does: lo2 / lo1.
#ifndef HL_MATH_NEONOPS_H
#define HL_MATH_NEONOPS_H

#include <immintrin.h>

#include <cstdint>
#include <cstring>

#include "hl/math/Exact.h"
#include "hl/math/Vec.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math::neon {

using hl::math::Block;
using hl::math::F4;
using hl::math::M4;
using hl::math::bcast;
using hl::math::fb;
using hl::math::ib;
using hl::math::lanes;
using hl::math::splat;

inline F4 lo2(F4 x) { return _mm_and_ps(x, fb(lanes(3))); }
inline F4 lo1(F4 x) { return _mm_and_ps(x, fb(lanes(1))); }

// loads and stores (the guest's LDR / STR of S, D, Q and X registers, byte addressed; a narrow load zeroes the upper lanes)
inline F4 ld16(const uint8_t* p) { return _mm_loadu_ps(reinterpret_cast<const float*>(p)); }
inline F4 ld8(const uint8_t* p) { return _mm_loadl_pi(_mm_setzero_ps(), reinterpret_cast<const __m64*>(p)); }
inline F4 ld4(const uint8_t* p) { float f; std::memcpy(&f, p, 4); return _mm_load_ss(&f); }
inline uint64_t ld64(const uint8_t* p) { uint64_t x; std::memcpy(&x, p, 8); return x; }
inline void st16(uint8_t* p, F4 v) { _mm_storeu_ps(reinterpret_cast<float*>(p), v); }
inline void st8(uint8_t* p, F4 v) { std::memcpy(p, &v, 8); }
inline void st4(uint8_t* p, F4 v) { std::memcpy(p, &v, 4); }
inline void st64(uint8_t* p, uint64_t x) { std::memcpy(p, &x, 8); }
inline void st32(uint8_t* p, uint32_t x) { std::memcpy(p, &x, 4); }

// TBL Vd.8B, {Vn.16B}, Vm.8B with the index bytes (4A, 4A+1, 4A+2, 4A+3, 4B ...): the two named words of the table, upper half zero
template <int A, int B> inline F4 tb2(F4 src) {
    return lo2(_mm_shuffle_ps(src, src, _MM_SHUFFLE(0, 0, B, A)));
}
// MOV Vd.S[I], Vn.S[J]
template <int I, int J> inline F4 ins(F4 dst, F4 src) { return _mm_insert_ps(dst, src, (J << 6) | (I << 4)); }
// MOV Vd.D[I], Vn.D[J]
template <int I, int J> inline F4 movd(F4 dst, F4 src) {
    if constexpr (I == 1 && J == 0) return _mm_movelh_ps(dst, src);
    else if constexpr (I == 0 && J == 0) return _mm_shuffle_ps(src, dst, _MM_SHUFFLE(3, 2, 1, 0));
    else if constexpr (I == 0 && J == 1) return _mm_shuffle_ps(src, dst, _MM_SHUFFLE(3, 2, 3, 2));
    else return _mm_shuffle_ps(dst, src, _MM_SHUFFLE(3, 2, 1, 0));
}
// EXT Vd.16B, Vn.16B, Vm.16B, #N (N bytes)
template <int N> inline F4 ext(F4 a, F4 b) { return _mm_castsi128_ps(_mm_alignr_epi8(ib(b), ib(a), N)); }
// ZIP1 / ZIP2 Vd.2S
inline F4 zip12(F4 a, F4 b) { return lo2(_mm_unpacklo_ps(a, b)); }
inline F4 zip22(F4 a, F4 b) { return lo2(_mm_movehl_ps(_mm_setzero_ps(), _mm_unpacklo_ps(a, b))); }
// FNEG Vd.4S / Vd.2D (the sign of each doubleword: lanes 1 and 3)
inline F4 neg_s(F4 a) { return _mm_xor_ps(a, splat(f32(0x80000000u))); }
inline F4 neg_d(F4 a) { return _mm_xor_ps(a, _mm_setr_ps(0.0f, f32(0x80000000u), 0.0f, f32(0x80000000u))); }

// FADDP Vd.4S: (n0 + n1, n2 + n3, m0 + m1, m2 + m3); Vd.2S: (n0 + n1, m0 + m1)
inline F4 faddp4(Block& b, F4 n, F4 m) {
    return b.add(_mm_shuffle_ps(n, m, _MM_SHUFFLE(2, 0, 2, 0)), _mm_shuffle_ps(n, m, _MM_SHUFFLE(3, 1, 3, 1)), lanes(15));
}
inline F4 faddp2(Block& b, F4 n, F4 m) {
    const F4 u = _mm_unpacklo_ps(n, m);
    return lo2(b.add(u, _mm_movehl_ps(u, u), lanes(3)));
}

namespace detail {
// acc + a c (or acc - a c) rounded once. Operands and result must be finite; under FZ no subnormal operand; the result above the
// smallest normal, or an exact zero (the binary64 sum, whose product is exact, is zero exactly when the fused one is).
inline F4 fma_core(Block& b, F4 acc, F4 a, F4 c, M4 l, bool minus) {
    using namespace vec_detail;
    const F4 f = minus ? _mm_fnmadd_ps(a, c, acc) : _mm_fmadd_ps(a, c, acc);
    const M4 xa = ib(a), xc = ib(c), xw = ib(acc), xf = ib(f);
    M4 bad = _mm_or_si128(_mm_or_si128(nonfin(xa), nonfin(xc)), nonfin(xw));
    bad = _mm_or_si128(bad, _mm_and_si128(b.fzm, _mm_or_si128(_mm_or_si128(subn(xa), subn(xc)), subn(xw))));
    bad = _mm_or_si128(bad, notm(_mm_or_si128(big(xf), zero(xf))));
    b.give_up(bad, l);
    const M4 z = _mm_and_si128(zero(xf), l);
    if (!_mm_testz_si128(z, z)) {
        alignas(16) float va[4], vc[4], vw[4];
        alignas(16) int32_t vz[4];
        _mm_store_ps(va, a);
        _mm_store_ps(vc, c);
        _mm_store_ps(vw, acc);
        _mm_store_si128(reinterpret_cast<M4*>(vz), z);
        alignas(16) int32_t nz[4] = {0, 0, 0, 0};
        for (int i = 0; i < 4; i++) {
            if (!vz[i]) continue;
            const double p = (double)va[i] * (double)vc[i];
            const double s = minus ? (double)vw[i] - p : p + (double)vw[i];
            if (s != 0.0) nz[i] = -1;
        }
        b.give_up(_mm_load_si128(reinterpret_cast<const M4*>(nz)), l);
    }
    return f;
}
}   // namespace detail

// FMLA Vd, Vn, Vm: d + n m; FMLS: d - n m (both one rounding)
inline F4 fmla_g(Block& b, F4 d, F4 n, F4 m, M4 l) { return detail::fma_core(b, d, n, m, l, false); }
inline F4 fmls_g(Block& b, F4 d, F4 n, F4 m, M4 l) { return detail::fma_core(b, d, n, m, l, true); }
// FRECPS: 2 - n m, one rounding
inline F4 rcps(Block& b, F4 n, F4 m) { return detail::fma_core(b, splat(2.0f), n, m, lanes(15), true); }

// FRECPE (Arm's RecipEstimate): the nine-bit estimate of 1 / (1.f) from the top eight fraction bits, rounded to nearest; the
// result exponent is 253 - e. Exact for a normal input with biased exponent 1 ..252 (a reciprocal that is normal and not flushed);
// anything else (zero, subnormal, large, infinite, NaN) gives up.
inline uint32_t rcpe_bits(uint32_t x) {
    const uint32_t e = (x >> 23) & 255u;
    const uint32_t a = (256u + ((x >> 15) & 255u)) * 2u + 1u;
    const uint32_t bq = (1u << 19) / a;
    const uint32_t r = (bq + 1u) / 2u;   // 256 .. 511
    return (x & 0x80000000u) | ((253u - e) << 23) | ((r & 255u) << 15);
}
inline F4 rcpe(Block& b, F4 a) {
    alignas(16) uint32_t v[4];
    alignas(16) int32_t bad[4];
    _mm_store_si128(reinterpret_cast<M4*>(v), ib(a));
    for (int i = 0; i < 4; i++) {
        const uint32_t e = (v[i] >> 23) & 255u;
        bad[i] = (e == 0 || e > 252) ? -1 : 0;
        v[i] = bad[i] ? 0u : rcpe_bits(v[i]);
    }
    b.give_up(_mm_load_si128(reinterpret_cast<const M4*>(bad)), lanes(15));
    return fb(_mm_load_si128(reinterpret_cast<const M4*>(v)));
}

}   // namespace hl::math::neon

#endif
