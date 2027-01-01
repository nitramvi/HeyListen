// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: Arm's scalar binary32 add for the one place a kernel cannot give up: an add that follows a call back into
// the translated code (its callee has already written live memory, so the kernel can no longer decline). Any operands, FPCR.FZ either
// way, FPCR.DN and the rounding mode as the game runs them (DN clear, round to nearest: the caller declines other FPCR bits).
// The cumulative flags it raises are returned for the caller to OR into FPSR (IOC 1, OFC 4, UFC 8, IXC 0x10, IDC 0x80). The host's
// default MXCSR (no FTZ / DAZ) is assumed, as in every kernel of hl::math.
#ifndef HL_MATH_ARMSCALAR_H
#define HL_MATH_ARMSCALAR_H

#include <cstdint>

#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

enum : uint32_t { kFpsrIOC = 0x01, kFpsrOFC = 0x04, kFpsrUFC = 0x08, kFpsrIXC = 0x10, kFpsrIDC = 0x80 };

// FADD Sd, Sn, Sm: the bits of the result; flags ORed into *flags
inline uint32_t arm_fadd32(uint32_t a, uint32_t b, bool fz, uint32_t* flags) {
    auto is_nan = [](uint32_t x) { return (x & 0x7fffffffu) > 0x7f800000u; };
    auto is_snan = [&](uint32_t x) { return is_nan(x) && !(x & 0x00400000u); };
    auto is_den = [](uint32_t x) { return !(x & 0x7f800000u) && (x & 0x007fffffu); };
    if (fz) {   // (FPProcessNaNs comes after the flush, and a flushed operand is not a NaN: the order does not matter)
        if (is_den(a)) { a &= 0x80000000u; *flags |= kFpsrIDC; }
        if (is_den(b)) { b &= 0x80000000u; *flags |= kFpsrIDC; }
    }
    if (is_nan(a) || is_nan(b)) {
        if (is_snan(a) || is_snan(b)) *flags |= kFpsrIOC;
        if (is_snan(a)) return a | 0x00400000u;
        if (is_snan(b)) return b | 0x00400000u;
        return is_nan(a) ? a : b;
    }
    const bool ia = (a & 0x7fffffffu) == 0x7f800000u, ib = (b & 0x7fffffffu) == 0x7f800000u;
    if (ia && ib && ((a ^ b) & 0x80000000u)) {   // inf - inf: the default NaN
        *flags |= kFpsrIOC;
        return 0x7fc00000u;
    }
    const uint32_t r = bits(f32(a) + f32(b));
    if (!ia && !ib && (r & 0x7fffffffu) == 0x7f800000u) *flags |= kFpsrOFC | kFpsrIXC;   // finite operands, infinite sum
    if (fz && is_den(r)) {   // a tiny sum is exact, and flushed under FZ
        *flags |= kFpsrUFC;
        return r & 0x80000000u;
    }
    return r;
}

}   // namespace hl::math

#endif
