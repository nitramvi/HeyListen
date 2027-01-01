// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the palette writer's arithmetic (NATIVE batch 2, packet P33, guest 0x81500200) over hl/math/Exact.h.
//
// One record per joint j of the call (48 bytes: three rows of four binary32 lanes):
// - j below n1 (a blend): row r, lane l is  (l == 3 ? P[3][r] : +0) + fma(B[2][l], P[2][r], fma(B[1][l], P[1][r], B[0][l] * P[0][r]))
//   where B is the joint's bind record (three vectors) and P the pose matrix of the joint (four vectors). The addend of the three
//   first lanes is a real +0.0 add (a -0 sum becomes +0, as the guest's FADD of a zeroed register does).
// - j from n1 to n1 + n2 - 1 (a transpose, no floating point): row k, lane l is P[l][k], the pose matrix's k-th lane of vector l.
#ifndef HL_MATH_PALETTE_BLEND_H
#define HL_MATH_PALETTE_BLEND_H

#include <cstdint>

#include "hl/math/Exact.h"

namespace hl::math {

struct PaletteBind {    // one joint's bind record, 48 bytes
    float v[3][4];
};
struct PaletteMatrix {  // one pose matrix, 64 bytes: four vectors of four lanes
    float v[4][4];
};
struct PaletteRecord {  // one output record, 48 bytes
    float row[3][4];
};
static_assert(sizeof(PaletteBind) == 48 && sizeof(PaletteMatrix) == 64 && sizeof(PaletteRecord) == 48, "guest layouts");

// bind: n1 records; pose: n1 + n2 matrices (pose[j] is joint j's); out: n1 + n2 records (out[j] for joint j). Returns false when
// a value the blend uses is not one on which the exact rules hold; out is then not meaningful (the caller stores nothing).
bool palette_build(const PaletteBind *bind, const PaletteMatrix *pose, uint32_t n1, uint32_t n2, PaletteRecord *out);

}   // namespace hl::math

#endif
