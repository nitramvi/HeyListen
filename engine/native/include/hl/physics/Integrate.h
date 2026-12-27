// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the cloth integrate operator's own arithmetic (guest 0x8003d320; docs/native-engine/cloth-step.md).
// Two pieces, both reading the guest's constants from its memory at the call (nothing of them is in this tree):
//  - powf_fast: the guest's single-precision pow (the optimised-routines powf of its libm, 0x85751000), the general path for a
//    positive normal x and a finite non-zero y, operation for operation in binary64; anything else is declined (the caller then
//    runs the translated function);
//  - integrate_loop: the per-particle velocity update that ends the operator, with Arm's rules for NaN and flush-to-zero, so
//    that it is total (it cannot give up: by then the translated 0x8003dac0 has already run).
#ifndef HL_PHYSICS_INTEGRATE_H
#define HL_PHYSICS_INTEGRATE_H

#include <cstdint>

namespace hl::physics {

// lt: the guest's log table (invc, logc pairs, then the polynomial: 0x85c7f808), et: its exp table (0x85c80a10).
// 1: *out is the answer (inexact: the narrowing or a fused step lost bits, the guest raises IXC); 0: declined, nothing written.
int powf_fast(const uint8_t* lt, const uint8_t* et, float x, float y, float* out);

struct LoopArgs {
    uint32_t n;                          // particles (the guest's w25, at least 1)
    const uint8_t *weights, *pos, *prev;  // 16-byte records: x of weights is the inverse mass; pos and prev xyz
    uint8_t* vel;                        // 16-byte velocity records, updated in place
    const uint8_t* sim;                  // the operator's simulation object: +0x1c damping, +0x44 .. +0x4c drag
    float gx, gy, gz;                    // the added vector (s12, s10, s11)
    float dt, inv_dt;                    // the step (s8) and 1 / step
    float ydt;                           // the step times 60 (s9)
    bool fz;                             // the guest's FPCR.FZ
    const uint8_t *lt, *et;              // powf tables
    float (*powf_slow)(void* user, float x, float y);   // the translated powf, for what powf_fast declines
    void* user;
    void (*store)(void* user, uint8_t* dst, const uint8_t* src16);   // the guest's 16-byte store (the host logs it)
};
// Returns the number of powf calls the translated function had to answer; sets *inexact when any arithmetic ran.
uint32_t integrate_loop(const LoopArgs& a);

}   // namespace hl::physics

#endif
