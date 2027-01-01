// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the relative angle of hl/math/QuatAngle.h, the guest's sequence of operations in its order (names are
// the guest's registers where it helps: s0 the scalar part, s1..s3 / s4.. the vector parts).
#include "hl/math/QuatAngle.h"

#include <cstring>

#include "hl/math/Exact.h"
#include "hl/math/FmaZero.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {
inline float ld(const uint8_t* p) { float v; std::memcpy(&v, p, 4); return v; }
inline float neg(float v) { return f32(bits(v) ^ 0x80000000u); }
}   // namespace

int quat_angle(const uint8_t* a, const uint8_t* b, float thr, bool want_axis, QuatAngleOut& out) {
    Guard g;
    const float ax = g.in(ld(a)), ay = g.in(ld(a + 4)), az = g.in(ld(a + 8)), aw = g.in(ld(a + 12));
    const float bx = g.in(ld(b)), by = g.in(ld(b + 4)), bz = g.in(ld(b + 8)), bw = g.in(ld(b + 12));
    if (!ordinary(thr)) return 2;
    if (!g.ok) return 2;
    const float tiny = f32(0x34000000u);   // 2^-23
    // the squared length of a (w, x, y, z fused in that order) and its inverse's parts
    float n2 = g.mul(aw, aw);
    n2 = fmz(g, n2, ax, ax);
    n2 = fmz(g, n2, ay, ay);
    n2 = fmz(g, n2, az, az);
    if (!g.ok) return 2;
    float ix, iy, iz, iw;
    if (n2 <= tiny) {
        ix = neg(ax), iy = neg(ay), iz = neg(az), iw = aw;
    } else {
        const float r = g.div(1.0f, n2);
        iw = g.mul(r, aw);
        ix = neg(g.mul(r, ax));
        iy = neg(g.mul(r, ay));
        iz = neg(g.mul(r, az));
    }
    // the scalar part of inverse(a) * b
    float s0 = g.mul(bx, ix);
    s0 = fmz(g, s0, by, iy);
    s0 = fmz(g, s0, bz, iz);
    s0 = fmz(g, neg(s0), bw, iw);
    if (!g.ok) return 2;
    if (want_axis) {
        float s19 = g.mul(bw, iy), s17 = g.mul(iy, bx);
        const float s21 = neg(ix);
        const bool mi = s0 < 0.0f;
        s19 = fmz(g, s19, bx, iz);
        s17 = fmz(g, neg(s17), bw, iz);
        s19 = fmz(g, s19, by, iw);
        s17 = fmz(g, s17, by, ix);
        const float s20 = fmz(g, s19, neg(ix), bz);
        float s3 = g.mul(bw, ix);
        const float s18 = fmz(g, s17, bz, iw);
        s3 = fmz(g, s3, bx, iw);
        s3 = fmz(g, s3, neg(iz), by);
        const float s4 = fmz(g, s3, bz, iy);
        const float s2 = fmz(g, neg(s3), neg(bz), iy);
        const float s3b = fmz(g, neg(s19), neg(s21), bz);
        const float s5b = fmz(g, neg(s17), neg(bz), iw);
        float x = mi ? s2 : s4, y = mi ? s3b : s20, z = mi ? s5b : s18;
        if (!g.ok) return 2;
        float len2 = g.mul(x, x);
        len2 = fmz(g, len2, y, y);
        len2 = fmz(g, len2, z, z);
        const float len = g.sqrt(len2);
        if (!g.ok) return 2;
        float nx = 0.0f, ny = 0.0f, nz = 0.0f;
        if (len > thr) {
            if (len == f32(0x7f800000u)) return 2;
            const float r = g.div(1.0f, len);
            nx = g.mul(r, x), ny = g.mul(r, y), nz = g.mul(r, z);
            if (!(len >= tiny)) nx = ny = nz = 0.0f;
        }
        if (!g.ok) return 2;
        // the axis rotated by a's own parts (a is not normalised here, as in the guest)
        float t6 = g.mul(az, ny), t17 = g.mul(ax, nz), t18 = g.mul(ay, nx);
        t6 = fmz(g, neg(t6), ay, nz);
        t17 = fmz(g, neg(t17), az, nx);
        t18 = fmz(g, neg(t18), ax, ny);
        t6 = fmz(g, t6, aw, nx);
        float t1 = g.mul(nx, ax);
        t17 = fmz(g, t17, aw, ny);
        t18 = fmz(g, t18, aw, nz);
        t1 = fmz(g, t1, ay, ny);
        float t2 = g.mul(t6, aw);
        t1 = fmz(g, neg(t1), neg(nz), az);
        t2 = fmz(g, t2, t18, ay);
        float t3 = g.mul(t1, ax);
        t3 = fmz(g, t3, t17, az);
        const float o0 = g.sub(t2, t3);
        float u2 = g.mul(az, t6), u4 = g.mul(ax, t18);
        u4 = fmz(g, u4, ay, t1);
        u2 = fmz(g, u2, t17, aw);
        const float o1 = g.sub(u2, u4);
        const float v3 = g.mul(ax, t17), v2 = g.mul(ay, t6);
        const float v1 = fmz(g, v2, az, t1);
        const float v2b = fmz(g, v3, aw, t18);
        const float o2 = g.sub(v2b, v1);
        if (!g.ok) return 2;
        out.axis[0] = o0, out.axis[1] = o1, out.axis[2] = o2;
    }
    // the argument of the arc cosine: |s0| clamped to 1 (a negative zero stays as it is, as the guest's select leaves it)
    float d = s0 < 0.0f ? neg(s0) : s0;
    out.acos_arg = d > 1.0f ? 1.0f : d;
    return 0;
}

}   // namespace hl::math
