// Copyright (C) 2026 Sacrappy

// HeyListen native engine (native/b2-g6): the box-against-frustum test the culling job's big per-model function (guest
// 0x8009bb80) holds three times, once in each of its inlined variants (at 0x8009dd50, 0x800a3fa0 and 0x800a6290: the same
// 48 instructions). Notes and the map of the whole function: docs/native-engine/b2-g6.md.
//
// What it computes, in our words. A model's per-view record (rec) holds an inner and an outer lower bound (three floats each,
// +0x25c and +0x250), five planes (x y z d: three at +0x1f0, +0x200, +0x210 and two at +0x230, +0x240; the one at +0x220 is read and
// dropped), and the view object (view) a size (three floats at +0x80). The box is lo (three floats) to hi (three floats). The
// model is rejected when
//   - any inner lower bound is below lo,
//   - any of view's three floats is below the outer lower bound's,
//   - for any plane, the box corner nearest the outside (per axis the high corner where the plane's component is negative, else
//     the low one) lies outside it: d + (x sx + (y sy + z sz)) > 0, the first product rounded, the next two fused.
// Each operation is the guest's, in the guest's order (Exact.h: it gives up, writing nothing, on a NaN, infinity or subnormal
// input and on any result the translation could tell differently).
#ifndef HL_MATH_CULL_H
#define HL_MATH_CULL_H

#include <cstdint>

namespace hl::math {

enum class BoxCull : uint8_t {
    give_up,    // a value outside the exact set: run the translation
    visible,    // not rejected: the guest goes on
    out_inner,  // rejected by the inner lower bound
    out_outer,  // rejected by the outer lower bound
    out_planes_a,  // rejected by one of the three planes at +0x1f0 / +0x200 / +0x210
    out_planes_b,  // rejected by one of the two planes at +0x230 / +0x240
};

// rec: the per-view record's base (reads +0x1f0 .. +0x25f and +0x264), view: the view object's base (reads +0x80 .. +0x8b), lo / hi: the
// box's corners, three floats each; lo_w is the float after lo[2] in the guest (the first word of the high corner), which the guest
// also reads, subtracts and drops. Nothing is written.
BoxCull frustum_box(const uint8_t* rec, const uint8_t* view, const float lo[3], float lo_w, const float hi[3]);

}   // namespace hl::math

#endif
