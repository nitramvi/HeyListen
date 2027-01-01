// Copyright (C) 2026 Sacrappy

// HeyListen native engine (NATIVE batch 2, rescue4): the "box against a convex plane set" overlap test of the guest function 0x80029240, a leaf of
// the culling function 0x8009bb80 (two call sites in its variant bodies). Our own code from the function's described behaviour; nothing of the
// game's text.
//
// The record `a` (the volume): +0xe4 a word (non-zero: the volume has an axis-aligned bound), +0xe0 a signed count of planes, +0x00 / +0x10 the
// bound's low and high corners (four floats each), and the planes from +0x20 in strides of 0x20 (a normal of four floats at +0, the offset d at +0x10).
// The record `b` (the box): +0x00 the low corner, +0x10 the high corner (four floats each).
// Answer (the guest's w0): 0 when the bound does not meet the box (any lane of a.low above b.high, or of b.low above a.high) or when some plane
// has the box's nearest-to-the-plane corner strictly outside (the planes are tried in order and the first one that rejects ends the test);
// 1 otherwise. A plane's value: per lane the box's low lane when the normal lane is >= 0 (-0 included) else its high lane, times the normal lane;
// ((m2 + m0) + (m3 + m1)) + d, every step rounded alone; rejected when the value is > 0.
// All four lanes take part everywhere. A leaf: it writes nothing to memory.
//
// Float rules (Exact.h): the bound compares are exact for finite and infinite lanes; a NaN or subnormal lane read gives up, as does any plane
// value outside the ordinary range. The guest's FPSR effect is the inexact flag: reported exactly (an add or a multiply that rounded).
#ifndef HL_MATH_PLANE_BOX_H
#define HL_MATH_PLANE_BOX_H

#include <cstdint>

namespace hl::math {

enum class PlaneBoxWhy : uint8_t { answered, value /* NaN, subnormal or a plane value outside the exact rules */, shape /* a count that no real volume has */ };

inline constexpr int32_t kPlaneBoxMaxPlanes = 256;

struct PlaneBoxOut {
    uint32_t result = 0;   // the guest's w0 (0 or 1)
    bool inexact = false;  // the guest's FPSR.IXC after the call
    uint32_t planes = 0;   // planes evaluated (a counter)
};

// `mem` is the host address of guest address 0 (the two records are read from it); nothing is written.
PlaneBoxWhy plane_box(const uint8_t* mem, uint64_t a, uint64_t b, PlaneBoxOut& out);

}  // namespace hl::math

#endif
