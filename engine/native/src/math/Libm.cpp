// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the game's libm functions acosf, acos, atanf, atan2f, expf, log10f and fmodf (hl/math/Libm.h).
// Each function below follows the guest's own operation order, one statement per guest operation; a fused operation of the guest
// is one std::fmaf / std::fma (the hardware's single-rounding multiply-add), every other operation is one IEEE rounding.
// The arithmetic mapping used throughout (guest -> here), for Arm's three-operand forms with d = the destination:
//   FMADD  d = a + n * m   -> fma(n, m, a)
//   FMSUB  d = a - n * m   -> fma(-n, m, a)
//   FNMSUB d = n * m - a   -> fma(n, m, -a)
// The fused operations are the hardware's (the tree builds for x86-64-v3 with -ffp-contract=off): without FMA the library call is as exact and far slower.
// Inputs the guest sends to its error paths (NaN, infinity, a result that needs a flag other than inexact, a subnormal operand or
// result) are declined: the translation answers those.
#include "hl/math/Libm.h"

#include <immintrin.h>

#include <bit>
#include <cmath>
#include <cstring>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

inline float F(uint32_t b) { return std::bit_cast<float>(b); }
inline uint32_t B(float f) { return std::bit_cast<uint32_t>(f); }
inline double D(uint64_t b) { return std::bit_cast<double>(b); }
inline uint64_t B(double d) { return std::bit_cast<uint64_t>(d); }
inline float fmaf_(float a, float b, float c) { return std::fmaf(a, b, c); }
inline float sqrtf_(float v) { return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(v))); }
inline double sqrt_(double v) { return _mm_cvtsd_f64(_mm_sqrt_sd(_mm_setzero_pd(), _mm_set_sd(v))); }

constexpr LibmF32 kDeclineF32 = {0, 0, 0, 0, 0};
constexpr LibmF64 kDeclineF64 = {0, 0, 0, 0, 0};
inline LibmF32 val(uint32_t bits, int ixc = 0, int d89 = 0) { return LibmF32{bits, 1, (uint8_t)ixc, (uint8_t)d89, 0}; }
inline LibmF64 val64(uint64_t bits, int ixc = 0, int d89 = 0) { return LibmF64{bits, 1, (uint8_t)ixc, (uint8_t)d89, 0}; }

// the rational p(z) / q(z) the single-precision arc cosine's two square-root paths share (z = (1 -+ x) / 2)
constexpr uint32_t kPS0 = 0x3e2aaa75u, kPS1 = 0xbd2f13bau, kPS2 = 0xbc0dd36bu, kQS1 = 0xbf34e5aeu;
constexpr uint32_t kPio2Hi = 0x3fc90fdau, kPio2Lo = 0x33a22168u;

inline float acosf_rational(float z) {
    const float p1 = fmaf_(z, F(kPS2), F(kPS1));
    const float p2 = fmaf_(z, p1, F(kPS0));
    const float q = fmaf_(z, F(kQS1), 1.0f);
    const float p = z * p2;
    return p / q;
}

}   // namespace

// ---- acosf: 0x8574adb0 ----
LibmF32 libm_acosf(uint32_t w8) {
    const uint32_t w9 = w8 & 0x7fffffffu, e = (w8 >> 23) & 0xffu;
    if (e >= 0x7fu) {   // |x| >= 1, infinity, NaN
        if (w9 != 0x3f800000u) return kDeclineF32;   // the guest's NaN path (an invalid operation)
        return val((int32_t)w8 > -1 ? 0u : 0x40490fdbu);   // acos(1) = 0, acos(-1) = pi (the guest's flags: none)
    }
    if ((w9 >> 24) <= 0x3eu) {   // |x| < 0.5
        if (w9 < 0x32800000u) return val(0x3fc90fdbu);   // |x| < 2^-26 (zero and subnormals too): pi / 2
        const float x = F(w8);
        const float z = x * x;
        float r = fmaf_(z, F(0xbc0dd36bu), F(0xbd2f13bau));   // pS1 + z pS2
        r = fmaf_(z, r, F(0x3e2aaa75u));                       // pS0 + z (...)
        const float q = fmaf_(z, F(0xbf34e5aeu), 1.0f);        // 1 + z qS1
        const float p = z * r;
        const float rq = p / q;
        float v = fmaf_(-x, rq, F(kPio2Lo));                   // pio2_lo - x * (p / q)
        v = v - x;
        v = v + F(kPio2Hi);
        return val(B(v), 1);
    }
    const float x = F(w8);
    if ((int32_t)w8 >= 0) {   // 0.5 <= x < 1: 2 (df + (c + w s)), s = sqrt((1 - x) / 2), df = s with the low 12 bits cleared
        const float z = (1.0f - x) * 0.5f;
        const float s = sqrtf_(z);
        const float df = F(B(s) & 0xfffff000u);
        const float c = fmaf_(-df, df, z) / (s + df);
        const float w = acosf_rational(z);
        float r = fmaf_(w, s, c);
        r = r + df;
        r = r + r;
        return val(B(r), 1, 1);
    }
    // -1 < x <= -0.5: pi - 2 (s + w), s = sqrt((1 + x) / 2)
    const float z = (x + 1.0f) * 0.5f;
    const float s = sqrtf_(z);
    const float w = acosf_rational(z);
    const float t = fmaf_(w, s, F(0xb3a22168u));
    float r = s + t;
    r = F(kPio2Hi) - r;
    r = r + r;
    return val(B(r), 1, 1);
}

// ---- acos (binary64): 0x8574aad0 ----
namespace {
constexpr uint64_t kS0 = 0x3fc5555555555555ull, kS1 = 0xbfd4d61203eb6f7dull, kS2 = 0x3fc9c1550e884455ull, kS3 = 0xbfa48228b5688f3bull,
                   kS4 = 0x3f49efe07501b288ull, kS5 = 0x3f023de10dfdf709ull;
constexpr uint64_t kR1 = 0xc0033a271c8a2d4bull, kR2 = 0x40002ae59c598ac8ull, kR3 = 0xbfe6066c1b8d0159ull, kR4 = 0x3fb3b8c5b12e9282ull;
constexpr uint64_t kPio2HiD = 0x3ff921fb54442d18ull, kPio2LoD = 0x3c91a62633145c07ull, kPiD = 0x400921fb54442d18ull;

// p(z) = z (pS0 + z (pS1 + z (pS2 + z (pS3 + z (pS4 + z pS5))))) in the guest's order of fused steps
inline double acos_num(double z) {
    double p = std::fma(z, D(kS5), D(kS4));
    p = std::fma(z, p, D(kS3));
    p = std::fma(z, p, D(kS2));
    p = std::fma(z, p, D(kS1));
    p = std::fma(z, p, D(kS0));
    return z * p;
}
// q(z) = 1 + z (qS1 + z (qS2 + z (qS3 + z qS4)))
inline double acos_den(double z) {
    double q = std::fma(z, D(kR4), D(kR3));
    q = std::fma(z, q, D(kR2));
    q = std::fma(z, q, D(kR1));
    return std::fma(z, q, 1.0);
}
}   // namespace

LibmF64 libm_acos(uint64_t b) {
    const uint32_t hx = (uint32_t)(b >> 32) & 0x7fffffffu;
    if (((hx >> 20) & 0x7ffu) >= 0x3ffu) {   // |x| >= 1
        if (((hx - 0x3ff00000u) | (uint32_t)b) != 0) return kDeclineF64;   // NaN, infinity, |x| > 1: the guest's invalid path
        return val64((int64_t)b > -1 ? 0ull : kPiD, 0, 1);
    }
    const double x = D(b);
    if ((hx >> 21) <= 0x1feu) {   // |x| < 0.5
        if (hx < 0x3c600001u) return val64(kPio2HiD, 0, 1);   // |x| below 2^-57
        const double z = x * x;
        const double r = acos_num(z) / acos_den(z);
        double v = std::fma(-x, r, D(kPio2LoD));
        v = v - x;
        v = v + D(kPio2HiD);
        return val64(B(v), 1, 1);
    }
    if ((int64_t)b >= 0) {   // 0.5 <= x < 1
        const double z = (1.0 - x) * 0.5;
        const double s = sqrt_(z);
        const double df = D(B(s) & 0xffffffff00000000ull);
        const double c = std::fma(-df, df, z) / (s + df);
        const double w = acos_num(z) / acos_den(z);
        double r = std::fma(w, s, c);
        r = r + df;
        r = r + r;
        return val64(B(r), 1, 1);
    }
    const double z = (x + 1.0) * 0.5;   // -1 < x <= -0.5
    const double s = sqrt_(z);
    const double w = acos_num(z) / acos_den(z);
    const double t = std::fma(w, s, -D(kPio2LoD));
    double r = s + t;
    r = D(kPio2HiD) - r;
    r = r + r;
    return val64(B(r), 1, 1);
}

// ---- atanf: 0x85756090 ----
namespace {
constexpr uint32_t kAtanHi[4] = {0x3eed6338u, 0x3f490fdau, 0x3f7b985eu, 0x3fc90fdau};
constexpr uint32_t kAtanLo[4] = {0x31ac3769u, 0x33222168u, 0x33140fb4u, 0x33a22168u};

// the odd polynomial of t, s1 + s2 in the guest's order: z = t t, w = z z; s1 = z (aT0 + w (aT2 + w aT4)); s2 = w (aT1 + w aT3)
inline float atan_poly(float t) {
    const float z = t * t, w = z * z;
    float s3 = fmaf_(w, F(0x3d7cac25u), F(0x3e11f50du));
    s3 = fmaf_(w, s3, F(0x3eaaaaa9u));
    const float s1 = z * s3;
    const float s4 = fmaf_(w, F(0xbdda1247u), F(0xbe4cca98u));
    const float s2 = w * s4;
    return s2 + s1;
}
}   // namespace

LibmF32 libm_atanf(uint32_t w19) {
    const uint32_t w21 = w19 & 0x7fffffffu;
    if (((w19 >> 23) & 0xffu) >= 0x99u) {   // |x| >= 2^26, infinity, NaN
        if (w21 > 0x7f800000u) return val(w19);   // a NaN: the guest returns it as it is
        return val(0x3fc90fdau | (w19 & 0x80000000u));
    }
    const float x = F(w19);
    const uint32_t w20 = w21 >> 21;
    if (w20 <= 0x1f6u) {   // |x| < 0.375
        const uint32_t e = w21 >> 23;
        if (e <= 0x72u) {   // below 2^-13: the guest returns x without writing s0 (a subnormal's square raises flags: declined)
            if (e == 0u && w21 != 0u) return kDeclineF32;
            return LibmF32{w19, 2, 0, 0, 0};
        }
        const float s = atan_poly(x);
        return val(B(fmaf_(-x, s, x)), 1);
    }
    const float ax = F(w21);
    float num, den;
    int id;
    if ((w21 >> 19) <= 0x7f2u) {
        if ((w21 >> 20) <= 0x3f2u) {
            id = 0;
            num = fmaf_(ax, 2.0f, -1.0f);
            den = ax + 2.0f;
        } else {
            id = 1;
            num = ax + -1.0f;
            den = ax + 1.0f;
        }
    } else if (w21 <= 0x401bffffu) {
        id = 2;
        num = ax + -1.5f;
        den = fmaf_(ax, 1.5f, 1.0f);
    } else {
        id = 3;
        num = -1.0f;
        den = ax;
    }
    const float t = num / den;
    const float s = atan_poly(t);
    float v = fmaf_(t, s, -F(kAtanLo[id]));
    v = v - t;
    v = F(kAtanHi[id]) - v;
    if ((int32_t)w19 < 0) v = -v;
    return val(B(v), 1);
}

// ---- atan2f: 0x85755bc0 (y in s0, x in s1) ----
LibmF32 libm_atan2f(uint32_t hy, uint32_t hx) {
    static const uint32_t kTabA[4] = {0x3f490fdbu, 0xbf490fdbu, 0x4016cbe4u, 0xc016cbe4u};   // pi/4, -pi/4, 3pi/4, -3pi/4
    static const uint32_t kTabB[4] = {0x00000000u, 0x80000000u, 0x40490fdbu, 0xc0490fdbu};   // 0, -0, pi, -pi
    const uint32_t ax = hx & 0x7fffffffu, ay = hy & 0x7fffffffu;
    if (ax > 0x7f800000u || ay >= 0x7f800001u) return kDeclineF32;   // a NaN
    if (hx == 0x3f800000u) return libm_atanf(hy);                      // x = 1: atanf(y)
    const uint32_t m = ((hx >> 30) & 2u) | (hy >> 31);
    if (ay == 0u) {   // y = +-0
        if (m < 2u) return LibmF32{hy, 2, 0, 0, 0};   // returns y untouched
        return val(m == 3u ? 0xc0490fdbu : 0x40490fdbu);
    }
    if (ax == 0x7f800000u) return val(ay != 0x7f800000u ? kTabB[m] : kTabA[m]);   // x infinite
    if (ax == 0u) return LibmF32{0, 3, 0, 0, 0};                                  // x = +-0: +-pi/2 (merge into v0)
    if (ay == 0x7f800000u || ax + 0x0d000000u < ay) return LibmF32{0, 3, 0, 0, 0};   // |y / x| > 2^26: +-pi/2
    float z = 0.0f;
    int ixc = 0;
    if ((hx >> 31) == 0u || !(ay + 0x0d000000u < ax)) {
        const float q = F(hy) / F(hx);
        const uint32_t qb = B(q);
        if ((qb & 0x7fffffffu) <= 0x00800000u || (qb & 0x7f800000u) == 0x7f800000u) return kDeclineF32;   // a subnormal, zero, smallest-normal (tiny before rounding: UFC) or infinite quotient
        const LibmF32 a = libm_atanf(qb & 0x7fffffffu);
        if (a.kind == 0) return kDeclineF32;
        z = F(a.bits);
        ixc = 1;
    }
    if (m == 0u) return val(B(z), ixc);
    if (m == 1u) return val(B(-z), ixc);
    const float t = z + F(0x33bbbd2eu);
    if (m == 2u) return val(B(F(0x40490fdbu) - t), 1);
    return val(B(t + F(0xc0490fdbu)), 1);
}

// ---- tanf: 0x8575c7f0 ----
namespace {
// the kernel of the tangent in binary64 for a reduced argument |x| <= pi/4 (guest 0x857545f0): the odd rational-free polynomial in z = x x;
// iy = 1 answers -1 / tan (the argument was shifted by an odd multiple of pi/2)
inline float tan_kernel(double x, int iy, bool* ok) {
    const double z = x * x;
    double d2 = std::fma(z, D(0x3f8362b9bf971bcdull), D(0x3f685dadfcecf44eull));
    const double r = x * z;
    double d3 = std::fma(z, D(0x3f991df3908c33ceull), D(0x3fab54c91d865afeull));
    const double w = z * z;
    const double d1 = std::fma(z, D(0x3fc112fd38999f72ull), D(0x3fd5554d3418c99full));
    d2 = std::fma(w, d2, d3);
    double v = std::fma(r, d1, x);
    const double rw = r * w;
    v = std::fma(rw, d2, v);
    if (iy) v = -1.0 / v;
    const float f = (float)v;
    const uint32_t b = B(f);
    *ok = (b & 0x7fffffffu) > 0x00800000u && (b & 0x7f800000u) != 0x7f800000u;   // a subnormal, zero or infinite result: the guest's flags differ
    return f;
}
}   // namespace

LibmF32 libm_tanf(uint32_t hx) {
    const uint32_t ix = hx & 0x7fffffffu;
    const int neg = (int)(hx >> 31);
    double d;
    int iy = 0;
    if (ix <= 0x3f490fdau) {   // |x| <= pi/4
        if ((ix >> 23) <= 0x72u) {   // |x| below 2^-12: the guest returns x untouched and raises flags by two dead operations (a zero raises none)
            if (ix == 0u) return LibmF32{hx, 2, 0, 0, 0};
            return kDeclineF32;
        }
        d = (double)F(hx);
    } else {
        constexpr uint64_t kPio2 = 0x3ff921fb54442d18ull, kPi = 0x400921fb54442d18ull, k3Pio2 = 0x4012d97c7f3321d2ull, k2Pi = 0x401921fb54442d18ull;
        uint64_t m;
        if (ix <= 0x407b53d1u) {
            if (ix <= 0x4016cbe3u) { m = kPio2; iy = 1; } else { m = kPi; }
        } else if (ix <= 0x40e231d5u) {
            if (ix <= 0x40afeddfu) { m = k3Pio2; iy = 1; } else { m = k2Pi; }
        } else {
            return kDeclineF32;   // a larger argument (the guest's full reduction), infinity, NaN
        }
        d = D(m ^ (neg ? 0ull : 0x8000000000000000ull)) + (double)F(hx);   // x - m for a positive x, x + m for a negative one
    }
    bool ok = false;
    const float f = tan_kernel(d, iy, &ok);
    if (!ok) return kDeclineF32;
    return val(B(f), 1);
}

// ---- expf: 0x8574c1b0 ----
LibmF32 libm_expf(uint32_t w9, const LibmExpTab& t) {
    if (((w9 >> 20) & 0x7ffu) >= 0x42bu) return kDeclineF32;   // |x| >= 88 (and infinity, NaN): the guest's range tests and error tails
    const double d0 = (double)F(w9);
    const double d8 = t.K[0] * d0;
    const double tr = std::trunc(d8), fr = d8 - tr;
    const double d9 = (fr >= 0.5 || fr <= -0.5) ? tr + std::copysign(1.0, d8) : tr;   // FRINTA
    const int64_t k = (int64_t)d9;
    const double r = d8 - d9;
    const double c1 = std::fma(t.K[1], r, t.K[2]);
    const double r2 = r * r;
    const double q = std::fma(t.K[3], r, 1.0);
    const uint64_t u = t.T[k & 31] + ((uint64_t)k << 47);
    const double p = std::fma(c1, r2, q);
    const double y = p * D(u);
    const float f = (float)y;
    const uint32_t fb = B(f);
    if ((fb & 0x7fffffffu) <= 0x00800000u || (fb & 0x7f800000u) == 0x7f800000u) return kDeclineF32;   // a subnormal, zero, smallest-normal (tiny before rounding: UFC) or infinite result
    return val(fb, (w9 & 0x7fffffffu) != 0u, 1);
}

// ---- log10f: 0x85759b10 ----
LibmF32 libm_log10f(uint32_t w8) {
    int32_t k;
    if ((int32_t)w8 < 0x00800000) return kDeclineF32;   // zero, negative, subnormal: the guest's special paths
    if ((w8 >> 23) > 0xfeu) return LibmF32{w8, 2, 0, 0, 0};   // infinity, NaN: returned as they are
    if (w8 == 0x3f800000u) return LibmF32{0, 4, 0, 0, 0};      // log10(1) = +0 (the guest clears all of v0: kind 4)
    k = -0x7f;
    uint32_t u = w8 + 0x4afb0du;
    k += (int32_t)(u >> 23);
    u = (u & 0x7fffffu) + 0x3f3504f3u;
    const float f = F(u) + -1.0f;
    const float s = f / (f + 2.0f);
    const float z = s * s;
    const float w = z * z;
    float t1 = fmaf_(w, F(0x3e789e26u), F(0x3eccce13u));
    t1 = w * t1;
    float t2 = fmaf_(w, F(0x3e91e9eeu), F(0x3f2aaaaau));
    t2 = z * t2;
    float hfsq = f * 0.5f;
    const float r = t2 + t1;
    hfsq = f * hfsq;
    const float hi0 = f - hfsq;
    const float hs = hfsq + r;
    const float hi = F(B(hi0) & 0xfffff000u);
    float lo = f - hi;
    lo = lo - hfsq;
    lo = fmaf_(s, hs, lo);
    const float dk = (float)k;
    float v = lo + hi;
    v = v * F(0xb804ead9u);
    v = fmaf_(dk, F(0x355427dbu), v);
    v = fmaf_(lo, F(0x3ede6000u), v);
    v = fmaf_(hi, F(0x3ede6000u), v);
    v = fmaf_(dk, F(0x3e9a2080u), v);
    return val(B(v), 1);
}

// ---- fmodf: 0x85758cc0 (x in s0, y in s1) ----
LibmF32 libm_fmodf(uint32_t hx, uint32_t hy) {
    const uint32_t sx = hx & 0x80000000u, ax = hx & 0x7fffffffu, ay = hy & 0x7fffffffu;
    if (ay == 0u || ay > 0x7f800000u || ax >= 0x7f800000u) return kDeclineF32;   // y zero or NaN, x infinite or NaN: the guest's invalid path
    if (ax <= ay) return val(ax == ay ? sx : hx);   // |x| < |y|: x; equal: a zero of x's sign
    int32_t ix, iy;
    uint32_t mx = ax, my = ay;
    if (mx < 0x00800000u) {
        ix = -126;
        for (uint32_t i = mx << 8; (int32_t)i > 0; i <<= 1) ix--;
    } else {
        ix = (int32_t)(mx >> 23) - 127;
    }
    if (my < 0x00800000u) {
        iy = -126;
        for (uint32_t i = my << 8; (int32_t)i > 0; i <<= 1) iy--;
    } else {
        iy = (int32_t)(my >> 23) - 127;
    }
    mx = ix >= -126 ? (0x00800000u | (0x007fffffu & mx)) : mx << (-126 - ix);
    my = iy >= -126 ? (0x00800000u | (0x007fffffu & my)) : my << (-126 - iy);
    // (the guest's shift-and-subtract loop of ix - iy steps computes (mx * 2^(ix - iy)) mod my: the same remainder, exactly)
    int32_t n = ix - iy;
    uint64_t r = mx;
    while (n > 0) {
        const int32_t s = n > 38 ? 38 : n;
        r = (r << s) % my;
        n -= s;
    }
    r = r % my;
    if (r == 0u) return val(sx);
    uint32_t h = (uint32_t)r;
    while (h < 0x00800000u) {
        h += h;
        iy--;
    }
    if (iy >= -126) h = (h - 0x00800000u) | ((uint32_t)(iy + 127) << 23);
    else h >>= (-126 - iy);
    return val(h | sx);
}

}   // namespace hl::math
