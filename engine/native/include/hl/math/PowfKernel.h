// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the game's binary32 pow (guest 0x85751000, a table-driven log2 / exp2 pair in binary64 with fused multiply-adds), answered
// natively where the result is bit-exact to the guest's and declined elsewhere (docs/native-engine/b2-rescue2.md).
//
// The tables are the guest's own (read-only data of the game, not kept in the repo): the caller hands in pointers to them in the guest.
//   log2 table (guest 0x85c7f808): 16 entries of {invc, logc} (two binary64) at +0, then the polynomial A[0..4] (binary64) at +0x100;
//   exp2 table (guest 0x85c80a10): T[0..31] (uint64) at +0, then the polynomial C[0..2] (binary64) at +0x130.
// Answered (res 1: *out is the bits of the result; res 2: the guest returns x untouched, *out unused):
//   y == +1.0                          res 2 (any x: the guest returns at once)
//   x a normal positive float below 2^127, y a finite float with a non-zero exponent field, and y * log2(x) * 32 of magnitude under 4032 whose result
//   float is normal: res 1.
// Everything else is declined (the translated function answers): res 0 with a reason (the PowfWhy values), nothing written.
// Float rules: the guest's operations here are binary64 fused multiply-adds (the hardware's FMA computes the same single rounding), binary64 adds and
// multiplies, a round-half-away (FRINTA), and one binary64 -> binary32 conversion; no operand or result of them is a binary64 subnormal on the answered
// domain (a binary32's normal range is far from it), and the one conversion is of a result inside the binary32 normal range.
#ifndef HL_MATH_POWFKERNEL_H
#define HL_MATH_POWFKERNEL_H

#include <cstdint>

namespace hl::math {

enum class PowfWhy : uint8_t {
    none,
    x_domain,      // x not a normal positive float below 2^127
    y_domain,      // y zero, subnormal, infinite or NaN
    y_minus_one,   // |y| == 1 with y negative: the guest tail-calls its reciprocal
    range,         // |y * log2(x) * 32| >= 4032: the guest's overflow / underflow / near-limit paths
    result_tiny,   // the result float would not be normal
    count
};

struct PowfTables {
    const uint8_t* log2;   // 16 x {invc, logc}, then A[5] at +0x100 (binary64, little endian)
    const uint8_t* exp2;   // T[32] (uint64) at +0, then C[3] at +0x130
};

// 0 declined (why set), 1 answered with *out the result bits, 2 the guest returns x untouched
int powf_answer(uint32_t x, uint32_t y, const PowfTables& t, uint32_t* out, PowfWhy* why);

}   // namespace hl::math

#endif
