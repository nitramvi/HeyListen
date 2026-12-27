// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the skinning step's pair kernel (0x81cdefa0, NATIVE batch 2 group g4b; docs/native-engine/b2-g4b.md).
// For each of `count` entries it multiplies two 4x4 matrices of floats (rows of four) taken entry by entry from two arrays, then
// multiplies the product by one post matrix, and stores the result. Same arithmetic as the sibling kernel of Skin.h (0x81cdff40: that
// one picks its second matrix by a 16-bit palette index): the product of two matrices is the guest's affine one (the left matrix's
// fourth column is not read, the right matrix's fourth row is added to the fourth row's sum), every lane of a row is computed, the
// additions are in the guest's order. Here the first product has `right[k]` as its left matrix (the lane scalars) and `left[k]` as its
// right matrix (the vector rows): out[k] = ((right[k] x left[k]) x post), the arrays being the guest's x2 and x1.
#ifndef HL_MATH_SKIN_PAIR_H
#define HL_MATH_SKIN_PAIR_H

#include <cstdint>

namespace hl::math {

struct SkinPairArgs {
    int32_t count;         // matrices (1 or more)
    const float* vec;      // the guest's x1: 16 floats a matrix, 64 bytes apart; the first product's right matrix (vector rows)
    const float* sca;      // the guest's x2: the first product's left matrix (its lanes are the scalars)
    const float* post;     // the guest's x0: the post matrix, 16 floats
    const float* out;      // the guest's x4: only its extent is used (overlap test); this kernel writes nothing there
    bool fz;               // FPCR.FZ
};

// 0: done, `*result` points at count x 16 floats (the products; valid until the next call on this thread; the caller stores them at
//    the output); 1: the output overlaps an input in a way the guest's order would show (nothing computed); 2: a value outside the
//    exact rules (non-finite, a subnormal under FZ, a product that is not above the smallest normal nor an exact zero of a zero operand,
//    a sum that is not finite and, under FZ, normal or zero): the translation runs. The output may be `vec` or `sca` itself
//    (the guest reads each matrix of a block of 16 before it stores any of them, and an entry before its own output).
int skin_pair_apply(const SkinPairArgs& a, const float** result);

}   // namespace hl::math

#endif
