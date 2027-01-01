// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the guest's single-precision cosine (0x8574b240) and sine-cosine (0x857513e0), the same
// reduction and polynomials as the game's sinf (hl/math/Sinf.h), written from the guest's own operation order. The
// coefficients are the guest's module data (a 232-byte table at 0x85c7f930) and are read by the caller; nothing of them
// is in this tree. Every double operation is one rounding in the order given, fused where the guest fuses (fma).
#ifndef HL_MATH_COSSINF_H
#define HL_MATH_COSSINF_H

#include <cstdint>

namespace hl::math {

// cosf: 1 = *out is the answer (the guest's v0 is {out, 0, 0, 0}), 0 = declined (nothing written; the translation runs).
// Declined: |x| above 120, NaN, infinity, a subnormal argument, a subnormal or overflowing intermediate or result.
int cosf_fast(const uint8_t* tab, float x, float* out, bool* inexact);

struct SinCosfOut {
    float sin, cos;
    bool cos_first;   // the guest stores the cosine before the sine (medium path, odd quadrant); else the sine first
    bool inexact;     // a narrowing lost a bit (the guest raises IXC)
};
// sincosf(x, sin_ptr, cos_ptr): 1 = both answers in *out (store in the order cos_first says), 0 = declined.
int sincosf_fast(const uint8_t* tab, float x, SinCosfOut* out);

}   // namespace hl::math

#endif
