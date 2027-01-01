// Copyright (C) 2026 Sacrappy

#include "hl/math/PlaneBox.h"

#include <cstring>

#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {
namespace {

float ld(const uint8_t* p) {
    float v;
    std::memcpy(&v, p, sizeof v);
    return v;
}

// a lane of a bound compare: a NaN (the guest's FCMGT raises Invalid Operation) or a subnormal (flushed under FZ, flagged) gives up; an infinity is exact
bool bound_lane(float v) {
    const uint32_t e = bits(v) & 0x7f800000u, m = bits(v) & 0x007fffffu;
    if (e == 0x7f800000u) return m == 0;   // an infinity compares exactly, a NaN does not
    return e != 0 || m == 0;               // a subnormal does not
}

// does any lane of x exceed the same lane of y (FCMGT then ADDV: the lanes are all ones or zero)
bool any_above(const uint8_t* x, const uint8_t* y, bool& ok) {
    bool any = false;
    for (int i = 0; i < 4; i++) {
        const float p = ld(x + 4 * i), q = ld(y + 4 * i);
        if (!bound_lane(p) || !bound_lane(q)) ok = false;
        any |= p > q;
    }
    return any;
}

// did the rounded sum / product differ from the exact one (the guest's inexact flag). Operands ordinary, results checked by the Guard.
bool add_inexact(float a, float b, float s) {
    const float bb = s - a, err = (a - (s - bb)) + (b - bb);   // two-sum: the rounding error of a + b, exact
    return err != 0.0f;
}
bool mul_inexact(float a, float b, float p) { return (double)a * (double)b != (double)p; }   // the product is exact in binary64

}  // namespace

PlaneBoxWhy plane_box(const uint8_t* mem, uint64_t a, uint64_t b, PlaneBoxOut& out) {
    const uint8_t* A = mem + a;
    const uint8_t* B = mem + b;
    out = PlaneBoxOut{};
    uint32_t flag, countw;
    std::memcpy(&flag, A + 0xe4, 4);
    std::memcpy(&countw, A + 0xe0, 4);
    const int32_t count = (int32_t)countw;
    if (count > kPlaneBoxMaxPlanes) return PlaneBoxWhy::shape;
    bool ok = true;
    if (flag != 0) {
        // the bound's two compares, in the guest's order; a rejection ends the test before the second one is read
        const bool first = any_above(A, B + 0x10, ok);
        if (!ok) return PlaneBoxWhy::value;
        if (first) { out.result = 0; return PlaneBoxWhy::answered; }
        const bool second = any_above(B, A + 0x10, ok);
        if (!ok) return PlaneBoxWhy::value;
        if (second) { out.result = 0; return PlaneBoxWhy::answered; }
    }
    if (count < 1) { out.result = 1; return PlaneBoxWhy::answered; }
    Guard g;
    bool inexact = false;
    uint32_t result = 1;
    uint32_t planes = 0;
    for (int32_t k = 0; k < count; k++) {
        const uint8_t* pl = A + 0x20 + 0x20 * (uint64_t)k;
        float n[4], m[4];
        for (int i = 0; i < 4; i++) {
            n[i] = g.in(ld(pl + 4 * i));            // FCMGE raises Invalid Operation on a NaN, flushes a subnormal: both give up
            const float pick = n[i] >= 0.0f ? ld(B + 4 * i) : ld(B + 0x10 + 4 * i);   // -0 >= 0: the low lane
            g.in(pick);
            m[i] = g.mul(n[i], pick);
            inexact |= mul_inexact(n[i], pick, m[i]);
        }
        const float t0 = g.add(m[2], m[0]), t1 = g.add(m[3], m[1]);
        inexact |= add_inexact(m[2], m[0], t0) || add_inexact(m[3], m[1], t1);
        const float t = g.add(t0, t1);
        inexact |= add_inexact(t0, t1, t);
        const float d = g.in(ld(pl + 0x10));
        const float s = g.add(t, d);
        inexact |= add_inexact(t, d, s);
        planes++;
        if (!g.ok) return PlaneBoxWhy::value;
        if (s > 0.0f) { result = 0; break; }
    }
    out.result = result;
    out.inexact = inexact;
    out.planes = planes;
    return PlaneBoxWhy::answered;
}

}  // namespace hl::math
