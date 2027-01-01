// Copyright (C) 2026 Sacrappy

// HeyListen native engine: hl/math/Cull.h. One line a guest operation, in the guest's order (0x8009dd50 .. 0x8009de58).
#include "hl/math/Cull.h"

#include <cstring>

#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

float ld(const uint8_t* p, uint32_t off) {
    float f;
    std::memcpy(&f, p + off, 4);
    return f;
}

// d + (x sx + (y sy + z sz)) as the guest's lanes do it: the product of x, then two fused adds, then d added; sx, sy, sz picked by the sign of x, y, z
float plane_value(Guard& g, const uint8_t* rec, uint32_t off, const float lo[3], const float hi[3]) {
    const float nx = g.in(ld(rec, off)), ny = g.in(ld(rec, off + 4)), nz = g.in(ld(rec, off + 8)), d = g.in(ld(rec, off + 12));
    const float sx = nx < 0.0f ? hi[0] : lo[0], sy = ny < 0.0f ? hi[1] : lo[1], sz = nz < 0.0f ? hi[2] : lo[2];
    float v = g.mul(nx, sx);
    v = g.fma(v, sy, ny);
    v = g.fma(v, sz, nz);
    return g.add(d, v);
}

}   // namespace

BoxCull frustum_box(const uint8_t* rec, const uint8_t* view, const float lo[3], float lo_w, const float hi[3]) {
    Guard g;
    const float l[3] = {g.in(lo[0]), g.in(lo[1]), g.in(lo[2])};
    g.in(lo_w);   // the lane the guest subtracts and then zeroes
    // the inner bound: lane k = rec[0x25c + 4k] - lo[k]; the fourth lane (0 - lo_w) is zeroed before the minimum
    float a[3];
    for (int k = 0; k < 3; k++) a[k] = g.sub(g.in(ld(rec, 0x25c + 4 * k)), l[k]);
    g.sub(0.0f, lo_w);
    if (!g.ok) return BoxCull::give_up;
    if (a[0] < 0.0f || a[1] < 0.0f || a[2] < 0.0f) return BoxCull::out_inner;
    // the outer bound: view[0x80 + 4k] - rec[0x250 + 4k]; the fourth lane (0 - rec[0x25c]) zeroed
    float b[3];
    for (int k = 0; k < 3; k++) b[k] = g.sub(g.in(ld(view, 0x80 + 4 * k)), g.in(ld(rec, 0x250 + 4 * k)));
    g.sub(0.0f, ld(rec, 0x25c));
    if (!g.ok) return BoxCull::give_up;
    if (b[0] < 0.0f || b[1] < 0.0f || b[2] < 0.0f) return BoxCull::out_outer;
    // the planes of the first group: three used, the fourth computed (its flags) and dropped
    const float h[3] = {g.in(hi[0]), g.in(hi[1]), g.in(hi[2])};
    float pa[3];
    for (int k = 0; k < 3; k++) pa[k] = plane_value(g, rec, 0x1f0 + 16 * k, l, h);
    plane_value(g, rec, 0x220, l, h);
    if (!g.ok) return BoxCull::give_up;
    if (pa[0] > 0.0f || pa[1] > 0.0f || pa[2] > 0.0f) return BoxCull::out_planes_a;
    // the second group (two planes), reached only when the first rejected nothing
    float pb[2];
    for (int k = 0; k < 2; k++) pb[k] = plane_value(g, rec, 0x230 + 16 * k, l, h);
    if (!g.ok) return BoxCull::give_up;
    if (pb[0] > 0.0f || pb[1] > 0.0f) return BoxCull::out_planes_b;
    return BoxCull::visible;
}

}   // namespace hl::math
