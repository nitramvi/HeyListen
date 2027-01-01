// Copyright (C) 2026 Sacrappy

// HeyListen native engine: Arm binary32 arithmetic of the translated code, exact for EVERY operand (NaN, infinity, subnormal, FZ), with
// the FPSR flags it would raise. Exact.h's Guard gives up on a value outside the ordinary range; a kernel that cannot give up (it has
// already called back into translated code, as the BVH query does: BvhQuery.h) uses these instead: an ordinary operand and result take
// the one host instruction, everything else the explicit Arm rule (FPProcessNaNs with DN clear, the default NaN of an invalid
// operation, FZ flushing of operands and of tiny results, FMIN / FMAX / FMINNM / FMAXNM, signalling compares).
// FPCR: round to nearest, DN clear; FZ is `fz`. The caller declines any other FPCR bit.
#ifndef HL_MATH_ARMFP_H
#define HL_MATH_ARMFP_H

#include <bit>
#include <cmath>
#include <cstdint>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math::arm {

enum : uint32_t { IOC = 0x01, DZC = 0x02, OFC = 0x04, UFC = 0x08, IXC = 0x10, IDC = 0x80 };
constexpr uint32_t kDefaultNaN = 0x7fc00000u;

inline uint32_t fb(float f) { return std::bit_cast<uint32_t>(f); }
inline float bf(uint32_t b) { return std::bit_cast<float>(b); }
inline bool is_nan(uint32_t b) { return (b & 0x7fffffffu) > 0x7f800000u; }
inline bool is_snan(uint32_t b) { return is_nan(b) && !(b & 0x00400000u); }
inline bool is_qnan(uint32_t b) { return is_nan(b) && (b & 0x00400000u); }
inline bool is_inf(uint32_t b) { return (b & 0x7fffffffu) == 0x7f800000u; }
inline bool is_zero_b(uint32_t b) { return (b & 0x7fffffffu) == 0; }
inline bool is_denorm(uint32_t b) { return !(b & 0x7f800000u) && (b & 0x007fffffu); }
// ordinary: finite, not subnormal (zero allowed)
inline bool plain(uint32_t b) { const uint32_t e = b & 0x7f800000u; return e != 0x7f800000u && (e != 0 || !(b & 0x7fffffu)); }
// finite and above the smallest normal: a result there is the same under FZ or not and raised no underflow
inline bool big(uint32_t b) { return (b & 0x7fffffffu) - 0x00800001u < 0x7effffffu; }

struct Fpu {
    bool fz = false;
    uint32_t flags = 0;   // FPSR bits raised (IXC is set only when a slow path saw an inexact result; callers OR IXC themselves)

    uint32_t in(uint32_t b) {   // operand flush under FZ
        if (fz && is_denorm(b)) { flags |= IDC; return b & 0x80000000u; }
        return b;
    }
    // FPProcessNaNs of two operands (DN clear): true with the result in r when one is a NaN
    bool nan2(uint32_t a, uint32_t b, uint32_t &r) {
        const bool an = is_nan(a), bn = is_nan(b);
        if (!an && !bn) return false;
        if (is_snan(a) || is_snan(b)) flags |= IOC;
        r = is_snan(a) ? (a | 0x00400000u) : is_snan(b) ? (b | 0x00400000u) : an ? a : b;
        return true;
    }
    uint32_t invalid() { flags |= IOC; return kDefaultNaN; }
    // finish a binary32 result computed as `r` from the exact (binary64) value d of the operation: overflow, FZ flush of tiny
    uint32_t fin(float r, double d, bool exact_d) {
        uint32_t b = fb(r);
        if (is_inf(b) && std::isfinite(d)) { flags |= OFC | IXC; return b; }
        const double ad = std::fabs(d);
        if (ad < 1.1754943508222875e-38 && d != 0.0) {   // tiny before rounding
            if (fz) { flags |= UFC; return b & 0x80000000u ? 0x80000000u : 0u; }   // (the sign of d: r has it too)
            if (exact_d ? (double)r != d : true) flags |= UFC | IXC;
            return b;
        }
        if (exact_d && (double)r != d) flags |= IXC;
        return b;
    }

    float add(float fa, float fb_) {
        const float t = fa + fb_;
        if (plain(fb(fa)) && plain(fb(fb_)) && (big(fb(t)) || is_zero_b(fb(t)))) return t;
        return bf(add_slow(fb(fa), fb(fb_), false));
    }
    float sub(float fa, float fb_) {
        const float t = fa - fb_;
        if (plain(fb(fa)) && plain(fb(fb_)) && (big(fb(t)) || is_zero_b(fb(t)))) return t;
        return bf(add_slow(fb(fa), fb(fb_), true));
    }
    float mul(float fa, float fb_) {
        const float t = fa * fb_;
        if (plain(fb(fa)) && plain(fb(fb_)) && (big(fb(t)) || (is_zero_b(fb(t)) && (is_zero_b(fb(fa)) || is_zero_b(fb(fb_)))))) return t;
        return bf(mul_slow(fb(fa), fb(fb_)));
    }
    float div(float fa, float fb_) {
        const float t = fa / fb_;
        if (plain(fb(fa)) && plain(fb(fb_)) && !is_zero_b(fb(fb_)) && (big(fb(t)) || (is_zero_b(fb(t)) && is_zero_b(fb(fa))))) return t;
        return bf(div_slow(fb(fa), fb(fb_)));
    }
    float sqrt(float fa) {
        const uint32_t a = fb(fa);
        if (big(a) && !(a & 0x80000000u)) return std::sqrt(fa);
        return bf(sqrt_slow(a));
    }
    // FMIN / FMAX (max = false / true), FMINNM / FMAXNM (num = true)
    float minmax(float fa, float fb_, bool max, bool num) {
        uint32_t a = fb(fa), b = fb(fb_);
        if (plain(a) && plain(b)) {
            if (is_zero_b(a) && is_zero_b(b)) return bf(max ? (a & b) : (a | b));
            return max ? (fa > fb_ ? fa : fb_) : (fa < fb_ ? fa : fb_);
        }
        a = in(a);
        b = in(b);
        if (num) {   // a quiet NaN against a number is replaced by the identity of the operation
            const uint32_t id = max ? 0xff800000u : 0x7f800000u;
            const bool aq = is_qnan(a), bq = is_qnan(b);
            if (aq && !bq) a = id;
            else if (bq && !aq) b = id;
        }
        uint32_t r;
        if (nan2(a, b, r)) return bf(r);
        if (is_zero_b(a) && is_zero_b(b)) return bf(max ? (a & b) : (a | b));
        const float x = bf(a), y = bf(b);
        return max ? (x > y ? x : y) : (x < y ? x : y);
    }
    float min(float a, float b) { return minmax(a, b, false, false); }
    float max(float a, float b) { return minmax(a, b, true, false); }
    float minnm(float a, float b) { return minmax(a, b, false, true); }
    // FCMGE (vector, signalling): a >= b, false for any NaN (IOC)
    bool ge(float fa, float fb_) {
        if (plain(fb(fa)) && plain(fb(fb_))) return fa >= fb_;
        const uint32_t a = in(fb(fa)), b = in(fb(fb_));
        if (is_nan(a) || is_nan(b)) { flags |= IOC; return false; }
        return bf(a) >= bf(b);
    }
    // FCMP s, #0.0 then B.MI: less than zero (unordered: false; IOC for a signalling NaN only)
    bool lt_zero(float fa) {
        const uint32_t a = in(fb(fa));
        if (is_nan(a)) { if (is_snan(a)) flags |= IOC; return false; }
        return bf(a) < 0.0f;
    }

private:
    uint32_t add_slow(uint32_t a, uint32_t b, bool sub_) {
        a = in(a);
        b = in(b);
        uint32_t r;
        if (nan2(a, b, r)) return r;
        if (sub_) b ^= 0x80000000u;   // (NaN operands were answered above with the operand as given)
        if (is_inf(a) && is_inf(b) && ((a ^ b) & 0x80000000u)) return invalid();
        if (is_inf(a)) return a;
        if (is_inf(b)) return b;
        return fin(bf(a) + bf(b), (double)bf(a) + (double)bf(b), false);
    }
    uint32_t mul_slow(uint32_t a, uint32_t b) {
        a = in(a);
        b = in(b);
        uint32_t r;
        if (nan2(a, b, r)) return r;
        if ((is_inf(a) && is_zero_b(b)) || (is_zero_b(a) && is_inf(b))) return invalid();
        if (is_inf(a) || is_inf(b)) return ((a ^ b) & 0x80000000u) | 0x7f800000u;
        return fin(bf(a) * bf(b), (double)bf(a) * (double)bf(b), true);
    }
    uint32_t div_slow(uint32_t a, uint32_t b) {
        a = in(a);
        b = in(b);
        uint32_t r;
        if (nan2(a, b, r)) return r;
        if ((is_inf(a) && is_inf(b)) || (is_zero_b(a) && is_zero_b(b))) return invalid();
        const uint32_t sign = (a ^ b) & 0x80000000u;
        if (is_inf(a) || is_zero_b(b)) {
            if (!is_inf(a)) flags |= DZC;
            return sign | 0x7f800000u;
        }
        if (is_inf(b) || is_zero_b(a)) return sign;
        return fin(bf(a) / bf(b), (double)bf(a) / (double)bf(b), false);
    }
    uint32_t sqrt_slow(uint32_t a) {
        a = in(a);
        if (is_nan(a)) {
            if (is_snan(a)) flags |= IOC;
            return a | 0x00400000u;
        }
        if (is_zero_b(a)) return a;
        if (a & 0x80000000u) return invalid();
        if (is_inf(a)) return a;
        const float r = std::sqrt(bf(a));
        if ((double)r * (double)r != (double)bf(a)) flags |= IXC;
        return fb(r);
    }
};

}   // namespace hl::math::arm

#endif
