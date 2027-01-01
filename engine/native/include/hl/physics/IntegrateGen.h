// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine (batch 2, group 1): the cloth integrate operator's general routine (guest 0x8003dac0; the one the operator
// 0x8003d320 calls once a step, docs/native-engine/b2-g1.md). A whole-function port: the entry checks, the parameter update of the
// "flutter" object (a mover's wind and the phase of its wave), the interpolation of its parameter set from a key list, the frame of
// up to four wave directions, the rotation of the wind into the world, and the per-particle loop that adds a wave-modulated vector
// to the velocity records.
//
// Rules of the port (every one is the guest's, in the guest's order; nothing of the game is in this tree):
//  - Arithmetic is the guest's: separate operations are separate, fused ones (FMADD, FMSUB, FNMSUB, FNMADD) are fused here
//    (std::fmaf), every operand and result is "ordinary" (finite, not subnormal, not the smallest normal) or the call is declined
//    before anything is written; a zero result of a product or quotient of two non-zero values (an underflow) is declined too.
//  - Memory: the object's 0xc0 bytes are read once and written back as the runs of bytes the guest stored; the velocity records
//    of the loop are computed first and stored last; a decline discards both. The only calls out are libm's sinf and atan2f and
//    the bit-4 frame builder (0x83824650), all pure given their arguments, called through the host (GenCb).
//  - The object graph's virtual calls (weak-reference dereference through a function that is not the identity one) are not made:
//    such a call declines the call (the translation then runs).
#ifndef HL_PHYSICS_INTEGRATE_GEN_H
#define HL_PHYSICS_INTEGRATE_GEN_H

#include <cstdint>

namespace hl::physics {

// why a call was declined (0 = answered)
enum GenWhy : int {
    GEN_OK = 0,
    GEN_FPCR,         // the host: an FPCR with a bit but FZ
    GEN_VALUE,        // a NaN, an infinity, a subnormal or a result told differently by the translation (underflow, saturation)
    GEN_VIRTUAL,      // a weak reference whose dereference is a virtual call (or the guard of its static is not up)
    GEN_VTABLE,       // the position / output accessors are not the loop's fast ones, or a flag byte asks for another path
    GEN_ALIAS,        // the output records overlap an input
    GEN_SHAPE,        // a structure shape the port does not know (a list deeper than the bound, a zero handle where the guest faults)
    GEN_TINY_DT,      // the step is at most 1.19e-7 (the guest calls the output accessor for each particle)
    GEN_MODE2,        // the transform's mode word is 2 (a virtual call)
    GEN_COUNT
};

// The host's side: guest memory and the few guest functions the port calls.
struct GenCb {
    void* user;
    // 0x83c61d50: sinf. 1 and *out, 0 on failure (the host declines the call)
    int (*sinf_)(void* user, float x, float* out);
    // 0x83c61d20: atan2f-like (s0 = y, s1 = x, s2 = the guest's third register)
    int (*atan2_)(void* user, float s0, float s1, float s2, float* out);
    // 0x83824650(obj, buf, type, mat): the bit-4 frame builder writes 4 x 3 floats at buf (guest scratch below the stack pointer)
    int (*frames_)(void* user, uint64_t obj, uint64_t buf, uint32_t type, uint64_t mat);
    // the guest's store of n bytes at addr (the host marks the page and, in a replay, logs it)
    void (*store)(void* user, uint64_t addr, const void* p, uint32_t n);
};

struct GenArgs {
    uint8_t* mem;        // the guest's memory: address a is mem + a
    uint64_t obj;        // x0: the flutter object
    uint64_t mat;        // x1: the 3x4 transform (rows of four floats)
    uint64_t p4, p5;     // x2, x3: the position source and the velocity sink (the operator's accessor objects)
    float dt;            // s0: the step
    bool fz;             // FPCR.FZ (the host has declined any other FPCR bit)
    uint64_t scratch;    // guest address of 0x40 bytes of dead stack for the frame builder
    GenCb cb;
};

// 0: answered (the stores are done, through cb.store); otherwise a GenWhy and nothing was stored.
int integrate_gen(const GenArgs& a);

// pieces exposed for the tests (all pure)
float gen_frac_tau(float u, float tau, bool* ok);   // (u - floor(u)) * tau as the guest computes it (fcvtzs / scvtf / fccmp lt idiom)

}   // namespace hl::physics

#endif
