// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the rotation step of 0x814f7080 (hl/math/RotQuat.h). Exact rules: hl/math/Exact.h.
#include "hl/math/RotQuat.h"

#include <cstring>

#include "hl/math/Exact.h"

namespace hl::math {

namespace {

float f32at(const uint8_t* b, unsigned off) {
    float f;
    std::memcpy(&f, b + off, 4);
    return f;
}
uint32_t u32at(const uint8_t* b, unsigned off) {
    uint32_t v;
    std::memcpy(&v, b + off, 4);
    return v;
}

// the quaternion's two rows (the guest's operations in its order; the products of the doubled components are exact scalings)
void quaternion_rows(Guard& g, float x, float y, float z, float w, float R0[4], float R1[4]) {
    const float x2 = g.add(x, x), y2 = g.add(y, y), z2 = g.add(z, z), w2 = g.add(w, w);
    const float yy = g.mul(y, y2);            // y * 2y
    const float yz = g.mul(y2, z);            // 2y * z
    const float xx = g.mul(x, x2);            // x * 2x
    const float yx = g.mul(y, x2);            // y * 2x
    const float zx = g.mul(z, x2);            // z * 2x
    const float zz = g.mul(z, z2);            // z * 2z
    const float yw = g.mul(y, w2);            // y * 2w
    const float zw = g.mul(z, w2);            // z * 2w
    const float xw = g.mul(x, w2);            // x * 2w
    const float one_yy = g.sub(1.0f, yy);
    const float one_xx = g.sub(1.0f, xx);
    R0[0] = g.sub(one_yy, zz);
    R0[1] = g.sub(yx, zw);
    R0[2] = g.add(zx, yw);
    R1[0] = g.add(yx, zw);
    R1[1] = g.sub(one_xx, zz);
    R1[2] = g.sub(yz, xw);
    R0[3] = R1[3] = 0.0f;
}

// one angle: the fixed-point turn (the angle times 2^32 / 2 pi as the guest scales it), its top byte the table row, its low 24 bits the
// fraction; A = e1 + e3 f and B = e0 + e2 f of the row's four floats e. 0: declined
bool angle_pair(Guard& g, const uint8_t* tbl, float scaled, float& A, float& B) {
    if (!(scaled > -4.0e18f && scaled < 4.0e18f)) return false;   // the guest's conversion saturates out there
    const int64_t x = (int64_t)scaled;
    const unsigned row = (unsigned)((x >> 24) & 0xff);
    const float f = (float)((uint32_t)(x & 0xffffff)) * (1.0f / 16777216.0f);
    float e[4];
    std::memcpy(e, tbl + row * 16, 16);
    for (int i = 0; i < 4; i++) g.in(e[i]);
    A = g.fma(e[1], e[3], f);
    B = g.fma(e[0], e[2], f);
    return g.ok;
}

// the angle mode's two rows from three angles (the guest's products: the first angle's pair A1, B1, and so on)
bool angle_rows(Guard& g, const uint8_t* tbl, float a1, float a2, float a3, float R0[4], float R1[4]) {
    const float K = f32(0x4e22f983u);   // the fixed-point scale of the guest
    float A1, B1, A2, B2, A3, B3;
    if (!angle_pair(g, tbl, g.mul(a1, K), A1, B1)) return false;
    if (!angle_pair(g, tbl, g.mul(a2, K), A2, B2)) return false;
    if (!angle_pair(g, tbl, g.mul(a3, K), A3, B3)) return false;
    const float B1B3 = g.mul(B1, B3), A1A3 = g.mul(A1, A3), B1A3 = g.mul(B1, A3), B2B3 = g.mul(B2, B3);
    const float minusB3A1 = -g.mul(B3, A1);
    const float A1A2 = g.mul(A1, A2);
    R0[0] = B2B3;
    R0[1] = g.fma(-B1A3, A1A2, B3);          // A1A2 * B3 - B1A3, one rounding
    R0[2] = g.fma(A1A3, B1B3, A2);
    R1[0] = g.mul(B2, A3);
    R1[1] = g.fma(B1B3, A1A2, A3);
    R1[2] = g.fma(minusB3A1, B1A3, A2);
    R0[3] = R1[3] = 0.0f;
    return g.ok;
}

}   // namespace

int rot_quat_step(const RotQuatIn& a, RotQuatOut& out) {
    Guard g;
    const uint8_t* p = a.p;
    const uint8_t* e = a.e;
    const bool quaternion = (p[2] & 0x30) != 0;
    const float h = g.in(a.h);
    float E0[4], E10[4], E20[4], E30[4];
    for (int i = 0; i < 4; i++) {
        E0[i] = g.in(f32at(e, 0x00 + 4 * i));
        E10[i] = g.in(f32at(e, 0x10 + 4 * i));
        E20[i] = g.in(f32at(e, 0x20 + 4 * i));
        E30[i] = g.in(f32at(e, 0x30 + 4 * i));
    }
    const float E44 = g.in(f32at(e, 0x44));
    const float P4 = g.in(f32at(p, 0x04)), P8 = g.in(f32at(p, 0x08)), P0c = g.in(f32at(p, 0x0c));
    const float P10 = g.in(f32at(p, 0x10)), P14 = g.in(f32at(p, 0x14)), P18 = g.in(f32at(p, 0x18));
    const float P20 = g.in(f32at(p, 0x20)), P24 = g.in(f32at(p, 0x24)), P28 = g.in(f32at(p, 0x28));
    if (!g.ok) return 2;

    float R0[4], R1[4];
    if (quaternion) {
        const float P2c = g.in(f32at(p, 0x2c));
        if (!g.ok) return 2;
        quaternion_rows(g, P20, P24, P28, P2c, R0, R1);
    } else {
        if (!a.tbl || !angle_rows(g, a.tbl, P20, P24, P28, R0, R1)) return 2;
    }
    if (!g.ok) return 2;

    // the two rotation vectors, scaled by the step and added
    for (int i = 0; i < 4; i++) {
        out.e20[i] = g.add(E20[i], g.mul(R0[i], h));
        out.e30[i] = g.add(E30[i], g.mul(R1[i], h));
    }
    const float pv2[4] = {P10, P14, P18, 0.0f};
    for (int i = 0; i < 4; i++) out.e10[i] = g.add(E10[i], g.mul(pv2[i], h));
    if (!g.ok) return 2;

    if (!a.damped) {
        const float pv1[4] = {P4, P8, P0c, 0.0f};
        for (int i = 0; i < 4; i++) out.e0[i] = g.add(E0[i], g.mul(pv1[i], h));
    } else {
        // the powers, in the guest's order (the callbacks are pure, the translation runs them too on a decline)
        if (!a.powf || !a.ident) return 2;
        const float eps = f32(0x3727c5acu);
        const bool small = fabs_bits(E44) < eps;   // then the game's constant takes the place of the entry's vector
        float q2[4];
        for (int i = 0; i < 4; i++) q2[i] = g.in(small ? f32at(a.ident, 4 * i) : E0[i]);   // checked before the callbacks
        if (!g.ok) return 2;
        // the three powers (translated callbacks: pure, they write nothing the guest keeps; a decline after them re-runs them)
        const float pw0 = a.powf(a.user, P4, h);
        const float pw1 = a.powf(a.user, P8, h);
        const float pw2 = a.powf(a.user, P0c, h);
        const float pw[4] = {pw0, pw1, pw2, 0.0f};
        for (int i = 0; i < 4; i++) out.e0[i] = g.mul(g.in(pw[i]), q2[i]);
        if (!g.ok) return 2;
    }

    out.w40 = u32at(e, 0x40) | ~u32at(p, 0x00);
    out.s44 = g.add(h, E44);
    return g.ok ? 1 : 2;
}

}   // namespace hl::math
