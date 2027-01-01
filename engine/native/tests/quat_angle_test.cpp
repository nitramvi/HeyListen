// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the relative-angle kernel (hl/math/QuatAngle.h) with no game. The reference is the guest function written
// register by register (s0..s21 as the guest's, std::fmaf for the fused steps, FCSEL as selects). An answered call must give the
// reference's arc-cosine argument and, with an output, its three floats, bit for bit; a declined call is only counted.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "hl/math/Exact.h"
#include "hl/math/QuatAngle.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::math;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {
uint64_t rng_state = 0x0badc0ffee0ddf00ull;
uint32_t rnd() {
    rng_state = rng_state * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(rng_state >> 33);
}
float frnd(float lo, float hi) { return lo + (hi - lo) * ((float)(rnd() & 0xffffff) / 16777216.0f); }
inline float fmadd(float n, float m, float a) { return std::fmaf(n, m, a); }
inline float fmsub(float n, float m, float a) { return std::fmaf(-n, m, a); }
inline float fnmsub(float n, float m, float a) { return std::fmaf(n, m, -a); }
inline float fnmadd(float n, float m, float a) { return std::fmaf(-n, m, -a); }

// 0x8031c540 as the guest runs it, up to the arc cosine
void ref(const float* A, const float* B, float thr, bool axis, float* acos_arg, float* out) {
    float s0 = A[2], s1 = A[3], s3 = A[0], s2 = A[1], s4, s5, s6, s7, s16, s17, s18, s19, s20, s21;
    float v = s1 * s1;
    v = fmadd(s3, s3, v), v = fmadd(s2, s2, v), v = fmadd(s0, s0, v);
    s4 = v;
    if (s4 <= f32(0x34000000u)) {
        s3 = -s3, s2 = -s2, s4 = -s0;
    } else {
        s4 = 1.0f / s4;
        s1 = s4 * s1, s3 = -(s4 * s3), s2 = -(s4 * s2), s4 = -(s4 * s0);
    }
    s6 = B[0], s7 = B[1], s5 = B[2], s16 = B[3];
    s0 = s6 * s3;
    s0 = fmadd(s7, s2, s0), s0 = fmadd(s5, s4, s0), s0 = fnmsub(s16, s1, s0);
    if (axis) {
        s19 = s16 * s2;
        s17 = s2 * s6;
        s21 = -s3;
        const bool mi = s0 < 0.0f;
        s19 = fmadd(s6, s4, s19);
        s17 = fnmsub(s16, s4, s17);
        s19 = fmadd(s7, s1, s19);
        s17 = fmadd(s7, s3, s17);
        s20 = fmsub(s3, s5, s19);
        s3 = s16 * s3;
        s18 = fmadd(s5, s1, s17);
        s3 = fmadd(s6, s1, s3);
        s3 = fmsub(s4, s7, s3);
        s4 = fmadd(s5, s2, s3);
        s2 = fnmadd(s5, s2, s3);
        s3 = fnmadd(s21, s5, s19);
        s5 = fnmadd(s5, s1, s17);
        s1 = mi ? s2 : s4;
        s2 = mi ? s3 : s20;
        s3 = mi ? s5 : s18;
        s4 = s1 * s1;
        s4 = fmadd(s2, s2, s4), s4 = fmadd(s3, s3, s4);
        s4 = std::sqrt(s4);
        bool zero = true;
        if (!(s4 <= thr)) {
            CHECK(s4 != INFINITY);
            s5 = 1.0f / s4;
            s1 = s5 * s1, s2 = s5 * s2, s3 = s5 * s3;
            zero = !(s4 >= f32(0x34000000u));
        }
        if (zero) s1 = s2 = s3 = 0.0f;
        s4 = A[2], s5 = A[3], s16 = A[0], s7 = A[1];
        s6 = s4 * s2;
        s17 = s16 * s3;
        s18 = s7 * s1;
        s6 = fnmsub(s7, s3, s6);
        s17 = fnmsub(s4, s1, s17);
        s18 = fnmsub(s16, s2, s18);
        s6 = fmadd(s5, s1, s6);
        s1 = s1 * s16;
        s17 = fmadd(s5, s2, s17);
        s18 = fmadd(s5, s3, s18);
        s1 = fmadd(s7, s2, s1);
        s2 = s6 * s5;
        s1 = fnmadd(s3, s4, s1);
        s2 = fmadd(s18, s7, s2);
        s3 = s1 * s16;
        s3 = fmadd(s17, s4, s3);
        s2 = s2 - s3;
        out[0] = s2;
        s2 = A[2], s3 = A[3], s4 = A[0], s5 = A[1];
        s2 = s2 * s6;
        s4 = s4 * s18;
        s4 = fmadd(s5, s1, s4);
        s2 = fmadd(s17, s3, s2);
        s2 = s2 - s4;
        out[1] = s2;
        s3 = A[0], s2 = A[1], s5 = A[2], s4 = A[3];
        s3 = s3 * s17;
        s2 = s2 * s6;
        s1 = fmadd(s5, s1, s2);
        s2 = fmadd(s4, s18, s3);
        s1 = s2 - s1;
        out[2] = s1;
    }
    float s1b = -s0;
    s0 = s0 < 0.0f ? s1b : s0;
    s1b = 1.0f;
    s1b = s0 > 1.0f ? s1b : s0;
    *acos_arg = s1b;
}

void put(float* q, int kind) {
    float len = 0;
    for (int i = 0; i < 4; i++) { q[i] = frnd(-1, 1); len += q[i] * q[i]; }
    const float sc = kind == 0 ? 1.0f / std::sqrt(len) : kind == 1 ? frnd(0.3f, 2.5f) : kind == 2 ? 1e-4f : 1.0f;
    for (int i = 0; i < 4; i++) q[i] *= sc;
}
}   // namespace

int main() {
    int answered = 0, declined = 0, axes = 0, zero_axes = 0;
    const float thr = f32(0x2a8bcc77u);   // a stand-in of the guest's data value, about 2e-13
    for (int it = 0; it < 200000; it++) {
        float A[4], B[4];
        put(A, (int)(rnd() % 4));
        const int mode = (int)(rnd() % 6);
        if (mode == 0) std::memcpy(B, A, 16);                                   // identical: exact cancellations
        else if (mode == 1) { for (int i = 0; i < 4; i++) B[i] = -A[i]; }       // opposite
        else if (mode == 2) { for (int i = 0; i < 4; i++) B[i] = A[i] * 2.0f; }  // parallel
        else if (mode == 3) { for (int i = 0; i < 4; i++) B[i] = (i == 3) ? 1.0f : 0.0f; }
        else put(B, (int)(rnd() % 3));
        if (rnd() % 11 == 0) A[3] = 1, A[0] = A[1] = A[2] = 0;
        const bool axis = rnd() & 1;
        float want_arg, want_out[3] = {0, 0, 0};
        ref(A, B, thr, axis, &want_arg, want_out);
        QuatAngleOut o{};
        const int why = quat_angle((const uint8_t*)A, (const uint8_t*)B, thr, axis, o);
        if (why) { declined++; CHECK(why == 2); continue; }
        answered++;
        CHECK(bits(o.acos_arg) == bits(want_arg));
        if (axis) {
            axes++;
            for (int i = 0; i < 3; i++) CHECK(bits(o.axis[i]) == bits(want_out[i]));
            if (is_zero(want_out[0]) && is_zero(want_out[1]) && is_zero(want_out[2])) zero_axes++;
        }
    }
    std::printf("quat_angle_test: answered %d (with axis %d, zero axis %d), declined %d\n", answered, axes, zero_axes, declined);
    CHECK(answered > 120000 && axes > 60000);
    // a NaN and a subnormal decline
    {
        float A[4] = {0, 0, 0, 1}, B[4] = {0.1f, 0.2f, 0.3f, 0.9f};
        QuatAngleOut o{};
        B[1] = f32(0x7fc00000u);
        CHECK(quat_angle((const uint8_t*)A, (const uint8_t*)B, thr, true, o) == 2);
        B[1] = f32(1);
        CHECK(quat_angle((const uint8_t*)A, (const uint8_t*)B, thr, true, o) == 2);
    }
    std::printf("quat_angle_test: ok\n");
    return 0;
}
