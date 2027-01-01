// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: Arm's scalar binary32 fused multiply-add, TOTAL: any three operands (zeros, subnormals, infinities, quiet and
// signalling NaNs), FPCR.FZ either way, FPCR.DN either way, round to nearest (the caller declines other rounding modes). For the one place a
// kernel cannot give up: a FMADD that follows a call back into translated code (the callee has already written live memory).
//
// fmadd32(a, n, m) = a + n * m with ONE rounding (the guest's FMADD Sd, Sn, Sm, Sa; FMLA on a lane is the same operation). The cumulative
// flags it raises are ORed into *flags for the caller to OR into FPSR (IOC 1, OFC 4, UFC 8, IXC 0x10, IDC 0x80), as Arm's FPMulAdd /
// FPRound do:
//  - FZ: a subnormal operand is read as a zero of its sign (IDC); a result that is tiny BEFORE rounding (|exact| < 2^-126, Arm's rule,
//    unlike x86's after-rounding rule) is flushed to a zero of its sign (UFC, no IXC);
//  - not FZ: a tiny inexact result sets UFC (and IXC), a subnormal result is delivered;
//  - NaN: the first signalling NaN of (addend, n, m), else the first quiet one, is returned quieted (IOC if signalling); with DN the
//    default NaN. 0 * inf (either product operand pair) is the default NaN with IOC even when the addend is a quiet NaN; an infinite
//    addend against an opposite infinite product is the default NaN with IOC;
//  - an overflowing finite result is an infinity with OFC and IXC; an exact zero sum is +0 unless both the addend and the product are
//    zeros of the same sign.
// The exact sum is built in binary64 with an error-free transformation (the product of two binary32 is exact in binary64), narrowed with
// round-to-odd in binary64 first so the final binary32 rounding is the correctly rounded one (no double rounding).
#ifndef HL_MATH_ARMFMA_H
#define HL_MATH_ARMFMA_H

#include <bit>
#include <cmath>
#include <cstdint>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

enum : uint32_t { kFmaIOC = 0x01, kFmaOFC = 0x04, kFmaUFC = 0x08, kFmaIXC = 0x10, kFmaIDC = 0x80 };

namespace armfma_detail {

inline bool is_nan(uint32_t x) { return (x & 0x7fffffffu) > 0x7f800000u; }
inline bool is_snan(uint32_t x) { return is_nan(x) && !(x & 0x00400000u); }
inline bool is_inf(uint32_t x) { return (x & 0x7fffffffu) == 0x7f800000u; }
inline bool is_den(uint32_t x) { return !(x & 0x7f800000u) && (x & 0x007fffffu); }
inline bool is_zero(uint32_t x) { return !(x & 0x7fffffffu); }

}   // namespace armfma_detail

// FMADD Sd, Sn, Sm, Sa: the bits of a + n * m (all operands and the result are binary32 bits)
inline uint32_t arm_fmadd32(uint32_t a, uint32_t n, uint32_t m, bool fz, bool dn, uint32_t* flags) {
    using namespace armfma_detail;
    constexpr uint32_t kDefaultNaN = 0x7fc00000u;
    if (fz) {   // FPUnpack: a subnormal operand is a zero of its sign
        if (is_den(a)) { a &= 0x80000000u; *flags |= kFmaIDC; }
        if (is_den(n)) { n &= 0x80000000u; *flags |= kFmaIDC; }
        if (is_den(m)) { m &= 0x80000000u; *flags |= kFmaIDC; }
    }
    const uint32_t ops[3] = {a, n, m};   // FPProcessNaNs3 order: addend, op1, op2
    const bool product_invalid = (is_inf(n) && is_zero(m)) || (is_zero(n) && is_inf(m));
    for (const uint32_t x : ops) {
        if (is_snan(x)) {
            *flags |= kFmaIOC;
            return dn ? kDefaultNaN : (x | 0x00400000u);
        }
    }
    for (const uint32_t x : ops) {
        if (is_nan(x)) {
            if (is_nan(a) && product_invalid) {   // a quiet NaN addend does not hide the invalid product
                *flags |= kFmaIOC;
                return kDefaultNaN;
            }
            return dn ? kDefaultNaN : x;
        }
    }
    const uint32_t sign_p = (n ^ m) & 0x80000000u;
    const bool inf_a = is_inf(a), inf_p = is_inf(n) || is_inf(m);
    if (product_invalid || (inf_a && inf_p && ((a ^ sign_p) & 0x80000000u))) {
        *flags |= kFmaIOC;
        return kDefaultNaN;
    }
    if (inf_a) return a;
    if (inf_p) return sign_p | 0x7f800000u;
    if (is_zero(a) && (is_zero(n) || is_zero(m)) && !((a ^ sign_p) & 0x80000000u)) return a;   // zero + zero of the same sign

    // exact value a + n*m = s + t (s the nearest binary64, t the exact error); the product is exact in binary64
    const double da = std::bit_cast<float>(a), p = (double)std::bit_cast<float>(n) * (double)std::bit_cast<float>(m);
    double s = da + p;
    double bb = s - da;
    double t = (da - (s - bb)) + (p - bb);   // Knuth two-sum: exact
    if (s == 0.0 && t == 0.0) return 0u;     // an exact zero sum of non-zero operands (or zero + non-zero product cancelling): +0, round to nearest

    // tiny before rounding: |exact| < 2^-126
    const double min_normal = 0x1p-126;
    const double as = std::fabs(s);
    const bool tiny = as < min_normal || (as == min_normal && ((s < 0) != (t < 0)) && t != 0.0);

    uint32_t result;
    uint32_t inexact = (t != 0.0);
    if (tiny && fz) {
        *flags |= kFmaUFC;
        return (s < 0 || (s == 0.0 && std::signbit(s)) ? 0x80000000u : 0u);
    }
    // round-to-odd in binary64: the neighbour of s on the side of t when s is even and the sum is not exact in binary64
    if (t != 0.0) {
        uint64_t sb = std::bit_cast<uint64_t>(s);
        if (!(sb & 1)) {
            // move one binary64 step toward t's direction (the sign of t relative to s): away from zero when t has the sign of s
            const bool away = (t < 0) == (s < 0);
            if (s == 0.0) {
                sb = 1 | (t < 0 ? 0x8000000000000000ull : 0);   // s = 0 with t != 0 cannot happen (two-sum of a nonzero exact sum); safe
            } else {
                sb = away ? sb + 1 : sb - 1;
            }
            s = std::bit_cast<double>(sb);
        }
    }
    const float r = (float)s;   // binary32 RN of the round-to-odd value: the correctly rounded result
    result = std::bit_cast<uint32_t>(r);
    if (is_inf(result)) {
        *flags |= kFmaOFC | kFmaIXC;
        return result;
    }
    if (!inexact) inexact = ((double)r != s);   // exact in binary64 but not representable in binary32
    // (with t != 0 the result is certainly inexact; with t == 0, inexact iff the narrowing changed the value)
    if (inexact) {
        *flags |= kFmaIXC;
        if (tiny) *flags |= kFmaUFC;
    }
    return result;
}

}   // namespace hl::math

#endif
