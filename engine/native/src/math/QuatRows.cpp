// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the rotation-rows-to-quaternion leaf of hl/math/QuatRows.h, operation for operation as the guest's
// two-lane vector instructions compute it (every lane pair holds one value twice: the scalar is the whole story), each tested by
// Guard (hl/math/Exact.h).
#include "hl/math/QuatRows.h"

#include <cstring>

#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

int quat_from_rows(const uint8_t* rows, float q[4]) {
    Guard g;
    auto ld = [&](int off) {
        float f;
        std::memcpy(&f, rows + off, 4);
        return g.in(f);
    };
    const float r0x = ld(0x00), r0y = ld(0x04), r0z = ld(0x08);
    const float r1x = ld(0x10), r1y = ld(0x14), r1z = ld(0x18);
    const float r2x = ld(0x20), r2y = ld(0x24), r2z = ld(0x28);
    if (!g.ok) return 2;
    float c[4];
    if (r2z < 0.0f) {
        const float d = g.sub(r0x, r1y), e = g.sub(1.0f, r2z), f = g.add(r0y, r1x);
        if (r0x > r1y) {
            c[0] = g.add(d, e);
            c[1] = f;
            c[2] = g.add(r0z, r2x);
            c[3] = g.sub(r1z, r2y);
        } else {
            c[0] = f;
            c[1] = g.sub(e, d);
            c[2] = g.add(r1z, r2y);
            c[3] = g.sub(r2x, r0z);
        }
    } else {
        const float s6 = g.add(r0x, r1y), s5 = g.sub(r0y, r1x), s7 = g.add(r2z, 1.0f);
        if (r0x < -r1y) {
            c[0] = g.add(r0z, r2x);
            c[1] = g.add(r1z, r2y);
            c[2] = g.sub(s7, s6);
            c[3] = s5;
        } else {
            c[0] = g.sub(r1z, r2y);
            c[1] = g.sub(r2x, r0z);
            c[2] = s5;
            c[3] = g.add(s6, s7);
        }
    }
    const float m0 = g.mul(c[0], c[0]), m1 = g.mul(c[1], c[1]), m2 = g.mul(c[2], c[2]), m3 = g.mul(c[3], c[3]);
    const float s = g.add(g.add(m0, m1), g.add(m2, m3));
    float out[4];
    if (!(bits(s) & 0x7f800000u)) {
        for (int i = 0; i < 4; i++) out[i] = g.in(c[i]) * 0.0f;
    } else {
        const float r = g.sqrt(s);
        for (int i = 0; i < 4; i++) out[i] = g.div(c[i], r);
    }
    if (!g.ok) return 2;
    std::memcpy(q, out, 16);
    return 0;
}

}   // namespace hl::math
