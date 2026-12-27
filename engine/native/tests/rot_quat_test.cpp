// Copyright (C) 2026 Sacrappy

// Game-free differential test of hl/math/RotQuat.h (0x814f7080's rotation step). The reference is written from the meaning of the function in
// plain float operations in the same order, with std::fma for the guest's fused operations; the kernel (Guard-based) is checked against it
// where the kernel answers, in the quaternion mode, the angle mode, plain and damped, with a deterministic stand-in for the game's powf.
// Build: see docs/native-engine/b2-p12.md.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>

#include "hl/math/Exact.h"
#include "hl/math/RotQuat.h"

using hl::math::RotQuatIn;
using hl::math::RotQuatOut;
using hl::math::rot_quat_step;

namespace {

float fget(const uint8_t* b, unsigned off) {
    float f;
    std::memcpy(&f, b + off, 4);
    return f;
}

struct RefOut {
    float e0[4], e10[4], e20[4], e30[4];
    uint32_t w40;
    float s44;
};

float stand_in_powf(void*, float x, float y) { return 1.0f + 0.5f * std::sin(x * y + 0.25f); }

// the reference: the same formulas in the guest's order (a product then a sum is two roundings, a fused sum one)
bool ref_rot(const uint8_t* p, const uint8_t* e, const uint8_t* tbl, const uint8_t* ident, bool damped, float h, RefOut& o) {
    const bool quat = (p[2] & 0x30) != 0;
    const float P20 = fget(p, 0x20), P24 = fget(p, 0x24), P28 = fget(p, 0x28);
    float R0[4], R1[4];
    if (quat) {
        const float P2c = fget(p, 0x2c);
        const float x = P20, y = P24, z = P28, w = P2c;
        const float x2 = x + x, y2 = y + y, z2 = z + z, w2 = w + w;
        R0[0] = (1.0f - y * y2) - z * z2;
        R0[1] = (y * x2) - (z * w2);
        R0[2] = (z * x2) + (y * w2);
        R1[0] = (y * x2) + (z * w2);
        R1[1] = (1.0f - x * x2) - z * z2;
        R1[2] = (y2 * z) - (x * w2);
    } else {
        const float K = hl::math::f32(0x4e22f983u);
        float A[3], B[3];
        const float ang[3] = {P20, P24, P28};
        for (int i = 0; i < 3; i++) {
            const float v = ang[i] * K;
            if (!(v > -4.0e18f && v < 4.0e18f)) return false;
            const int64_t xi = (int64_t)v;
            const unsigned row = (unsigned)((xi >> 24) & 0xff);
            const float f = (float)((uint32_t)(xi & 0xffffff)) / 16777216.0f;
            float en[4];
            std::memcpy(en, tbl + row * 16, 16);
            A[i] = std::fma(en[3], f, en[1]);
            B[i] = std::fma(en[2], f, en[0]);
        }
        const float B1B3 = B[0] * B[2], A1A3 = A[0] * A[2], B1A3 = B[0] * A[2], B2B3 = B[1] * B[2];
        const float A1A2 = A[0] * A[1];
        R0[0] = B2B3;
        // std::fma(a, b, c) = a * b + c with one rounding: the guest's fused forms, written with the product first
        R0[1] = std::fma(A1A2, B[2], -B1A3);
        R0[2] = std::fma(B1B3, A[1], A1A3);
        R1[0] = B[1] * A[2];
        R1[1] = std::fma(A1A2, A[2], B1B3);
        R1[2] = std::fma(B1A3, A[1], -(B[2] * A[0]));
    }
    R0[3] = R1[3] = 0.0f;
    for (int i = 0; i < 4; i++) {
        o.e20[i] = fget(e, 0x20 + 4 * i) + R0[i] * h;
        o.e30[i] = fget(e, 0x30 + 4 * i) + R1[i] * h;
    }
    const float pv2[4] = {fget(p, 0x10), fget(p, 0x14), fget(p, 0x18), 0.0f};
    for (int i = 0; i < 4; i++) o.e10[i] = fget(e, 0x10 + 4 * i) + pv2[i] * h;
    const float E44 = fget(e, 0x44);
    if (!damped) {
        const float pv1[4] = {fget(p, 0x04), fget(p, 0x08), fget(p, 0x0c), 0.0f};
        for (int i = 0; i < 4; i++) o.e0[i] = fget(e, 4 * i) + pv1[i] * h;
    } else {
        const float pw[4] = {stand_in_powf(nullptr, fget(p, 0x04), h), stand_in_powf(nullptr, fget(p, 0x08), h),
                             stand_in_powf(nullptr, fget(p, 0x0c), h), 0.0f};
        const bool small = std::fabs(E44) < hl::math::f32(0x3727c5acu);
        for (int i = 0; i < 4; i++) {
            const float q = small ? fget(ident, 4 * i) : fget(e, 4 * i);
            o.e0[i] = pw[i] * q;
        }
    }
    uint32_t p0;
    std::memcpy(&p0, p, 4);
    uint32_t e40;
    std::memcpy(&e40, e + 0x40, 4);
    o.w40 = e40 | ~p0;
    o.s44 = h + E44;
    return true;
}

float pw_cb(void* u, float x, float y) { return stand_in_powf(u, x, y); }

bool same(const float* a, const float* b, int n) { return std::memcmp(a, b, 4u * n) == 0; }

float tiny_powf(void*, float, float) { return 1.0e-40f; }   // a subnormal power: outside the exact rules after the callback

// the declines the kernel must make (and a plain answered case for contrast): a NaN in the entry, a subnormal parameter, an angle past the
// fixed-point range, a subnormal power (after its callbacks); 0 when all behave
int hand_declines() {
    uint8_t p[0x30] = {}, e[0x48] = {}, tbl[256 * 16] = {}, ident[16] = {};
    const float one = 1.0f, half = 0.5f;
    std::memcpy(p + 0x20, &half, 4);
    std::memcpy(p + 0x24, &half, 4);
    std::memcpy(p + 0x28, &half, 4);
    std::memcpy(p + 0x04, &one, 4);
    std::memcpy(p + 0x08, &one, 4);
    std::memcpy(p + 0x0c, &one, 4);
    for (int i = 0; i < 256 * 16; i += 4) {
        const float v = 0.25f;
        std::memcpy(tbl + i, &v, 4);
    }
    const float h = 0.01f;
    RotQuatOut o{};
    int bad = 0;
    auto expect = [&](int want, const char* name, RotQuatIn in) {
        const int st = rot_quat_step(in, o);
        if (st != want) {
            std::printf("hand %s: got %d want %d\n", name, st, want);
            bad++;
        }
    };
    RotQuatIn ok{p, e, tbl, ident, false, h, nullptr, pw_cb};
    expect(1, "plain baseline", ok);
    const float nan = std::nanf("");
    uint8_t e_nan[0x48];
    std::memcpy(e_nan, e, sizeof e);
    std::memcpy(e_nan, &nan, 4);
    expect(2, "NaN in the entry", RotQuatIn{p, e_nan, tbl, ident, false, h, nullptr, pw_cb});
    uint8_t p_sub[0x30];
    std::memcpy(p_sub, p, sizeof p);
    const float sub = 1.0e-40f;
    std::memcpy(p_sub + 0x04, &sub, 4);
    expect(2, "subnormal parameter", RotQuatIn{p_sub, e, tbl, ident, false, h, nullptr, pw_cb});
    uint8_t p_big[0x30];
    std::memcpy(p_big, p, sizeof p);
    const float huge = 1.0e10f;
    std::memcpy(p_big + 0x20, &huge, 4);
    p_big[2] = 0;   // angle mode: the angle times the fixed-point scale is past the int64 range
    expect(2, "angle out of range", RotQuatIn{p_big, e, tbl, ident, false, h, nullptr, pw_cb});
    expect(2, "subnormal power after its callbacks", RotQuatIn{p, e, tbl, ident, true, h, nullptr, tiny_powf});
    std::printf(bad ? "hand declines: FAILED (%d)\n" : "hand declines: ok\n", bad);
    return bad;
}

}   // namespace

int main() {
    int hand_bad = hand_declines();
    std::mt19937 rng(20261207u);
    std::uniform_real_distribution<float> U(-1.0f, 1.0f);
    long answered = 0, declined = 0, mismatch = 0, quat_n = 0, angle_n = 0, damped_n = 0;
    for (int it = 0; it < 200000; it++) {
        uint8_t p[0x30], e[0x48], tbl[256 * 16], ident[16];
        for (auto& b : p) b = (uint8_t)rng();
        for (int i = 0; i < 0x30; i += 4) {
            const float v = (i == 0x00 || i == 0x08 || i == 0x0c) ? U(rng) * 2.0f : U(rng);
            std::memcpy(p + i, &v, 4);
        }
        p[2] = (uint8_t)((p[2] & ~0x30) | ((it & 1) ? 0x10 : 0x00));   // quaternion (bit 4) or angle mode (no bits 4 and 5)
        if (it % 4 == 0) p[2] |= 0x20;
        for (int i = 0; i < 0x48; i += 4) {
            float v = U(rng) * 5.0f;
            if (i == 0x44 && it % 3 == 0) v = U(rng) * 1e-6f;   // the small case selects the constant
            std::memcpy(e + i, &v, 4);
        }
        std::memset(e + 0x40, 0, 4);
        uint32_t w40 = (uint32_t)rng();
        std::memcpy(e + 0x40, &w40, 4);
        for (int i = 0; i < 256 * 16; i += 4) {
            const float v = U(rng);
            std::memcpy(tbl + i, &v, 4);
        }
        for (int i = 0; i < 16; i += 4) {
            const float v = U(rng);
            std::memcpy(ident + i, &v, 4);
        }
        const bool damped = (it % 5) < 2;
        const float h = U(rng) * 0.1f;

        RotQuatIn in{p, e, tbl, ident, damped, h, nullptr, pw_cb};
        RotQuatOut o{};
        const int st = rot_quat_step(in, o);
        if (st != 1) {
            declined++;
            continue;
        }
        answered++;
        if (p[2] & 0x30) quat_n++; else angle_n++;
        if (damped) damped_n++;
        RefOut r{};
        if (!ref_rot(p, e, tbl, ident, damped, h, r)) {
            mismatch++;
            continue;
        }
        if (!same(o.e0, r.e0, 4) || !same(o.e10, r.e10, 4) || !same(o.e20, r.e20, 4) || !same(o.e30, r.e30, 4) || o.w40 != r.w40 ||
            std::memcmp(&o.s44, &r.s44, 4) != 0) {
            if (mismatch < 5) std::printf("mismatch at case %d (quat %d damped %d)\n", it, (p[2] & 0x30) != 0, damped);
            mismatch++;
        }
    }
    std::printf("rot_quat: answered %ld (quaternion %ld, angle %ld, damped %ld) declined %ld mismatches %ld\n", answered, quat_n, angle_n,
                damped_n, declined, mismatch);
    const int ok = mismatch == 0 && hand_bad == 0 && answered > 50000 && quat_n > 10000 && angle_n > 10000 && damped_n > 10000;
    std::printf(ok ? "rot_quat_test: ok\n" : "rot_quat_test: FAILED\n");
    return ok ? 0 : 1;
}
