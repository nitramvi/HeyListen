// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the guest's single-precision cosine and sine-cosine (hl/math/CosSinf.h). The structure is the
// one of the game's sinf (hl/math/Sinf.cpp): a range test on the argument's exponent, a rounded quadrant for the medium range,
// the sine or the cosine polynomial by the quadrant (n & 1), the coefficient set by n & 2, the sign by n & 3. Each line is
// one guest operation in the guest's order; the coefficients are read at the guest's offsets (set + 0x70 is the second set).
#include "hl/math/CosSinf.h"

#include <cfloat>
#include <cmath>
#include <cstring>

#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

enum : int { kDecline = 0, kValue = 1 };

inline double ld(const uint8_t* t, int off) {
    double d;
    std::memcpy(&d, t + off, 8);
    return d;
}

// FRINTA: to nearest, ties away from zero (the argument is far below 2^52, where the fraction is exact)
inline double round_away(double v) {
    const double t = std::trunc(v), d = v - t;
    return (d >= 0.5 || d <= -0.5) ? t + std::copysign(1.0, v) : t;
}

// a double the guest would compute without a subnormal or non-finite result
inline bool plain(double v) { return std::isfinite(v) && (v == 0.0 || std::fabs(v) >= DBL_MIN); }

// the sine polynomial of the reduced argument r, the quadrant's sign, s = r * r; d = 0 for the first coefficient set (n & 2 == 0),
// 0x70 for the second one. Used by the cosine of an odd quadrant and by the sine of an even one.
inline double sine_part(const uint8_t* T, double r, double sign, double s, int d) {
    const double xs = r * sign;
    const double x3 = s * xs;
    const double v3 = std::fma(s, ld(T, 0x68 + d), ld(T, 0x60 + d));
    const double v1 = std::fma(x3, ld(T, 0x58 + d), xs);
    const double x7 = s * x3;
    return std::fma(x7, v3, v1);
}

// the cosine polynomial of the reduced argument with s = r * r, coefficient set d (as above; no sign)
inline double cos_part(const uint8_t* T, double s, int d) {
    const double s2 = s * s;
    const double s3 = s * s2;
    const double p2 = std::fma(s, ld(T, 0x50 + d), ld(T, 0x48 + d));
    const double p1 = std::fma(s2, ld(T, 0x40 + d), std::fma(s, ld(T, 0x38 + d), ld(T, 0x30 + d)));
    return std::fma(s3, p2, p1);
}

// the narrowing to binary32 of a finished double; declined when the result or the narrowed value is tiny or not finite
inline int finish(double res, float* f, bool* inexact) {
    if (!plain(res)) return kDecline;
    const float g = (float)res;
    if (g != 0.0f && std::fabs(g) < FLT_MIN) return kDecline;
    *f = g;
    *inexact = true;   // (every operation of the polynomial paths can round: the guest raises IXC on all of them but a few exact inputs; a flag set where the guest raises none is harmless)
    return kValue;
}

// the argument's classes: 0 = tiny (the guest answers without a polynomial), 1 = the polynomial without reduction,
// 2 = the medium range with the quadrant, 3 = declined. A subnormal argument is declined (the guest raises its input flag).
inline int classify(uint32_t b) {
    const uint32_t top = (b >> 20) & 0x7ffu;
    if (((b >> 23) & 0xffu) == 0 && (b & 0x7fffffffu) != 0) return 3;
    if (top < 920u) return 0;
    if (top <= 1011u) return 1;
    if (top <= 1070u) return 2;
    return 3;
}

// the reduction of the medium range: the quadrant n and the reduced argument r (declined when r is tiny: the powers of r underflow)
inline int reduce(const uint8_t* T, double X, int64_t* n_out, double* r_out) {
    const double v8 = ld(T, 32) * X;
    const double r1 = round_away(v8);
    const double r = std::fma(-r1, ld(T, 40), X);
    if (r != 0.0 && std::fabs(r) < 0x1p-100) return kDecline;
    *n_out = (int64_t)r1;
    *r_out = r;
    return kValue;
}

}   // namespace

int cosf_fast(const uint8_t* T, float x, float* out, bool* inexact) {
    const uint32_t b = bits(x);
    const int cls = classify(b);
    if (cls == 3) return kDecline;
    if (cls == 0) {   // tiny: the guest returns 1.0 (zero included)
        *out = 1.0f;
        *inexact = false;
        return kValue;
    }
    const double X = (double)x;
    if (cls == 1) {
        const double s = X * X;
        return finish(cos_part(T, s, 0), out, inexact);
    }
    int64_t n;
    double r;
    if (reduce(T, X, &n, &r) != kValue) return kDecline;
    const double s = r * r;
    const int d = (n & 2) == 0 ? 0 : 0x70;
    const double res = (n & 1) ? sine_part(T, r, ld(T, 8 * (int)(n & 3)), s, d) : cos_part(T, s, d);
    return finish(res, out, inexact);
}

int sincosf_fast(const uint8_t* T, float x, SinCosfOut* out) {
    const uint32_t b = bits(x);
    const int cls = classify(b);
    if (cls == 3) return kDecline;
    out->inexact = false;
    out->cos_first = false;
    if (cls == 0) {   // tiny: the sine is the argument itself, the cosine 1.0; the guest stores the sine first
        out->sin = x;
        out->cos = 1.0f;
        return kValue;
    }
    const double X = (double)x;
    if (cls == 1) {
        const double s = X * X;
        float sn, cs;
        bool i1 = false, i2 = false;
        if (finish(sine_part(T, X, 1.0, s, 0), &sn, &i1) != kValue) return kDecline;
        if (finish(cos_part(T, s, 0), &cs, &i2) != kValue) return kDecline;
        out->sin = sn;
        out->cos = cs;
        out->inexact = i1 || i2;
        return kValue;
    }
    int64_t n;
    double r;
    if (reduce(T, X, &n, &r) != kValue) return kDecline;
    const double s = r * r;
    const int d = (n & 2) == 0 ? 0 : 0x70;
    const double S = sine_part(T, r, ld(T, 8 * (int)(n & 3)), s, d);
    const double C = cos_part(T, s, d);
    const bool odd = (n & 1) != 0;
    float fs, fc;
    bool i1 = false, i2 = false;
    if (finish(odd ? C : S, &fs, &i1) != kValue) return kDecline;
    if (finish(odd ? S : C, &fc, &i2) != kValue) return kDecline;
    out->sin = fs;
    out->cos = fc;
    out->cos_first = odd;
    out->inexact = i1 || i2;
    return kValue;
}

}   // namespace hl::math
