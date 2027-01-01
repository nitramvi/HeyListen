// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the two arithmetic policies the rescue kernels are written over (NATIVE batch 2, rescue 5), one template
// body per kernel, run with `Fast` first and, if that declined, with `Total`:
//  - Fast  (Exact.h's Guard): ordinary operands and results only; a fused sum on a binary32 midpoint or any tiny / huge result declines;
//  - Total (ArmFma.h): also answers the exact-zero fused sums and the binary32 midpoints Fast gives up on; any flag but inexact still
//    declines, and so do subnormals, infinities, NaNs and a division by zero.
// Ops<P> adds the guest's fused forms on top of P::fma (w + a * b, one rounding), in the guest's operand roles:
//   fmadd(a, b, c) = a * b + c     fmsub(a, b, c) = c - a * b     fnmsub(a, b, c) = a * b - c     fnmadd(a, b, c) = -c - a * b
// `mul` is the product rounded alone (FMUL), never contracted.
#ifndef HL_MATH_ARMOPS_H
#define HL_MATH_ARMOPS_H

#include <cmath>
#include <cstdint>

#include "hl/math/ArmFma.h"
#include "hl/math/Exact.h"

namespace hl::math::armops {

struct Fast {
    Guard g;
    bool ok() const { return g.ok; }
    float in(float a) { return g.in(a); }
    float mul(float a, float b) { return g.mul(a, b); }
    float add(float a, float b) { return g.add(a, b); }
    float sub(float a, float b) { return g.sub(a, b); }
    float div(float a, float b) { return g.div(a, b); }
    float sqrt(float a) { return g.sqrt(a); }
    float fma(float w, float a, float b) { return g.fma(w, a, b); }   // w + a * b
};

struct Total {
    bool fz = false;
    bool good = true;
    bool ok() const { return good; }
    float in(float a) {
        if (!ordinary(a)) good = false;
        return a;
    }
    float fma(float w, float a, float b) {
        uint32_t fl = 0;
        const float r = f32(arm_fmadd32(bits(w), bits(a), bits(b), fz, false, &fl));
        if ((fl & ~(uint32_t)kFmaIXC) || !ordinary(r)) good = false;
        return r;
    }
    float mul(float a, float b) { return fma(-0.0f, a, b); }   // -0 + a * b: the product, with FMUL's zero sign
    float add(float a, float b) { return fma(a, b, 1.0f); }
    float sub(float a, float b) { return fma(a, -b, 1.0f); }
    float div(float a, float b) {
        if (!ordinary(a) || !ordinary(b)) good = false;
        const float t = a / b;
        if (!(big(t) || (is_zero(t) && is_zero(a) && !is_zero(b)))) good = false;
        return t;
    }
    float sqrt(float a) {
        if (!(is_zero(a) || (big(a) && !(bits(a) & 0x80000000u)))) good = false;
        return std::sqrt(a);
    }
};

template <class P>
struct Ops : P {
    float neg(float a) { return f32(bits(a) ^ 0x80000000u); }
    float nmul(float a, float b) { return neg(this->mul(a, b)); }                  // FNMUL: -(a * b)
    float fmadd(float a, float b, float c) { return this->fma(c, a, b); }          // FMADD: a * b + c, one rounding
    float fmsub(float a, float b, float c) { return this->fma(c, neg(a), b); }     // FMSUB: c - a * b
    float fnmsub(float a, float b, float c) { return this->fma(neg(c), a, b); }    // FNMSUB: a * b - c
    float fnmadd(float a, float b, float c) { return this->fma(neg(c), neg(a), b); }   // FNMADD: -c - a * b
};

}   // namespace hl::math::armops

#endif
