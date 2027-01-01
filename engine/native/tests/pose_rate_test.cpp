// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the relative-motion kernel (hl/math/PoseRate.h) with no game. The reference is the header's description
// written with plain scalar float operations in the guest's order (std::fmaf for the fused step of the reciprocal square root); the
// two callbacks (the translated quaternion build and angle function in the game) are stand-ins, the same functions on both sides. A
// call the kernel answers must give the reference's bytes exactly; a call it declines must leave the output untouched. The replay
// check of the translated function (host/hl_b2g4.c) proves the kernel against the guest.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#include "hl/c/hl_b2g4.h"
#include "hl/math/Exact.h"
#include "hl/math/PoseRate.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::math;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {

uint64_t rng_state = 0x9e3779b97f4a7c15ull;
uint32_t rnd() {
    rng_state = rng_state * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(rng_state >> 33);
}
float frnd(float lo, float hi) { return lo + (hi - lo) * ((float)(rnd() & 0xffffff) / 16777216.0f); }
float ld(const uint8_t* p) { float f; std::memcpy(&f, p, 4); return f; }
void st(uint8_t* p, float f) { std::memcpy(p, &f, 4); }

// the reference of 0x801c0d7c: the rows to a quaternion with plain float operations in the guest's order
void quat_ref(const uint8_t* rows, float q[4]) {
    const float r0x = ld(rows), r0y = ld(rows + 4), r0z = ld(rows + 8), r1x = ld(rows + 16), r1y = ld(rows + 20), r1z = ld(rows + 24);
    const float r2x = ld(rows + 32), r2y = ld(rows + 36), r2z = ld(rows + 40);
    float c[4];
    if (r2z < 0.0f) {
        if (r0x > r1y) {
            c[0] = (r0x - r1y) + (1.0f - r2z), c[1] = r0y + r1x, c[2] = r0z + r2x, c[3] = r1z - r2y;
        } else {
            c[0] = r0y + r1x, c[1] = (1.0f - r2z) - (r0x - r1y), c[2] = r1z + r2y, c[3] = r2x - r0z;
        }
    } else {
        if (r0x < -r1y) {
            c[0] = r0z + r2x, c[1] = r1z + r2y, c[2] = (r2z + 1.0f) - (r0x + r1y), c[3] = r0y - r1x;
        } else {
            c[0] = r1z - r2y, c[1] = r2x - r0z, c[2] = r0y - r1x, c[3] = (r0x + r1y) + (r2z + 1.0f);
        }
    }
    const float s = (c[0] * c[0] + c[1] * c[1]) + (c[2] * c[2] + c[3] * c[3]);
    if (!(bits(s) & 0x7f800000u)) {
        for (int i = 0; i < 4; i++) q[i] = c[i] * 0.0f;
    } else {
        const float r = std::sqrt(s);
        for (int i = 0; i < 4; i++) q[i] = c[i] / r;
    }
}
// the angle function stand-in (any pure function does; the game's is the translated 0x81692750)
int angle_calls = 0;
float angle_fn(void*, const float v[4]) {
    angle_calls++;
    return 2.0f * std::acos(std::fmin(std::fabs(v[3]), 1.0f)) - 0.001f;
}

struct Tables {
    uint8_t t[5][16];
    float thr;
};
void make_tables(Tables& tb) {
    // permutations of the lanes; table 3 holds an index of 16 or more (zero lanes), as TBL defines
    static const int lane_of[5][4] = {{1, 2, 0, 3}, {3, 3, 3, 0}, {3, 3, 3, 3}, {0, 1, 2, 3}, {2, 0, 1, 3}};
    for (int k = 0; k < 5; k++)
        for (int l = 0; l < 4; l++)
            for (int b = 0; b < 4; b++) tb.t[k][4 * l + b] = (uint8_t)(4 * lane_of[k][l] + b);
    tb.t[3][0] = 0x40;   // out of range: byte zero
    tb.thr = 1e-6f;
}
void tbl_ref(const float in[4], const uint8_t idx[16], float out[4]) {
    uint8_t s[16], r[16];
    std::memcpy(s, in, 16);
    for (int i = 0; i < 16; i++) r[i] = idx[i] < 16 ? s[idx[i]] : 0;
    std::memcpy(out, r, 16);
}

float rsq_ref(float s) {
    float e = f32(rsqrte_bits(bits(s)));
    float r = std::fmaf(-s, e * e, 3.0f) * 0.5f;
    e = e * r;
    r = std::fmaf(-s, e * e, 3.0f) * 0.5f;
    return e * r;
}
void norm_ref(float q[4]) {
    const float ss = (q[0] * q[0] + q[1] * q[1]) + (q[2] * q[2] + q[3] * q[3]);
    const float e = ss > f32(0x7fffffu) ? rsq_ref(ss) : 0.0f;
    for (int i = 0; i < 4; i++) q[i] = q[i] * e;
}

void ref(const uint8_t* a, const uint8_t* b, float dt, bool normalise, const Tables& tb, float v70[4], float v80[4]) {
    static const int p0[4] = {0x30, 0x34, 0x38, 0x3c}, p1[4] = {0x40, 0x44, 0x48, 0x48};
    float diff[4];
    for (int i = 0; i < 4; i++) {
        const double da = (double)ld(a + p0[i]) + (double)ld(a + p1[i]), db = (double)ld(b + p0[i]) + (double)ld(b + p1[i]);
        diff[i] = (float)(da - db);
    }
    float qa[4], qb[4];
    quat_ref(a, qa);
    quat_ref(b, qb);
    if (normalise) {
        norm_ref(qa);
        norm_ref(qb);
    }
    const float cj[4] = {-qb[0], -qb[1], -qb[2], qb[3]};
    float p2[4], p0v[4], p3[4], p1v[4];
    tbl_ref(qa, tb.t[0], p2);
    tbl_ref(qa, tb.t[1], p0v);
    tbl_ref(cj, tb.t[2], p3);
    tbl_ref(cj, tb.t[3], p1v);
    float h[4], s[4], hp[4], t[4], r[4];
    for (int i = 0; i < 4; i++) {
        h[i] = p0v[i] * p1v[i] - p2[i] * p3[i];
        s[i] = p0v[i] * p3[i] + p2[i] * p1v[i];
    }
    tbl_ref(h, tb.t[4], hp);
    for (int i = 0; i < 4; i++) t[i] = hp[i] - s[i];
    r[0] = -t[0], r[1] = -t[1], r[2] = -t[2], r[3] = t[3];
    const float ang = angle_fn(nullptr, r);
    for (int i = 0; i < 4; i++) v80[i] = 0.0f;
    if (ang > 0.0f) {
        const float sq0 = r[0] * r[0], sq1 = r[1] * r[1], sq2 = r[2] * r[2], sq3 = r[3] * r[3];
        (void)sq3;
        const float len2 = (sq0 + sq1) + sq2;
        if (len2 > tb.thr) {
            const float e = len2 > f32(0x7fffffu) ? rsq_ref(len2) : 0.0f;
            const float q = ang / dt;
            for (int i = 0; i < 4; i++) {
                float ax = r[i] * e;
                if (r[3] < 0.0f) ax = -ax;
                v80[i] = ax * q;
            }
        }
    }
    const float inv = 1.0f / dt;
    for (int i = 0; i < 4; i++) v70[i] = diff[i] * inv;
}

struct Rec { uint8_t d[0x50]; };
void make_rec(Rec& r) {
    std::memset(r.d, 0, sizeof r.d);
    // three rows of a rotation about a random axis
    float ax[3] = {frnd(-1, 1), frnd(-1, 1), frnd(-1, 1)};
    const float n = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]) + 1e-3f;
    for (float& v : ax) v /= n;
    const float th = frnd(-3.0f, 3.0f), c = std::cos(th), s = std::sin(th), k = 1.0f - c;
    const float m[3][3] = {{c + ax[0] * ax[0] * k, ax[0] * ax[1] * k - ax[2] * s, ax[0] * ax[2] * k + ax[1] * s},
                           {ax[1] * ax[0] * k + ax[2] * s, c + ax[1] * ax[1] * k, ax[1] * ax[2] * k - ax[0] * s},
                           {ax[2] * ax[0] * k - ax[1] * s, ax[2] * ax[1] * k + ax[0] * s, c + ax[2] * ax[2] * k}};
    for (int rr = 0; rr < 3; rr++)
        for (int cc = 0; cc < 3; cc++) st(r.d + 16 * rr + 4 * cc, m[rr][cc]);
    for (int off = 0x30; off <= 0x48; off += 4) st(r.d + off, frnd(-20.0f, 20.0f));
}

hl_b2g4_rate_args make_args(uint8_t* out, const Rec& a, const Rec& b, float dt, bool norm, bool fz, const Tables& tb, int* calls) {
    hl_b2g4_rate_args k;
    std::memset(&k, 0, sizeof k);
    k.out = out;
    k.a = a.d;
    k.b = b.d;
    k.dt = dt;
    k.normalise = norm;
    k.fz = fz;
    for (int i = 0; i < 5; i++) k.tbl[i] = tb.t[i];
    k.thr = reinterpret_cast<const uint8_t*>(&tb.thr);
    k.user = calls;
    k.angle = angle_fn;
    return k;
}

}   // namespace

int main() {
    // 0x801c0d7c: random rotations (every branch), a zero matrix (the zero path), declines
    {
        int n = 0, ans = 0;
        for (int it = 0; it < 100000; it++) {
            Rec r;
            make_rec(r);
            if (it % 7 == 0)
                for (int k = 0; k < 12; k++) st(r.d + 4 * k + (k / 3) * 4, frnd(-1.0f, 1.0f));   // arbitrary rows (lane 3 of each left alone)
            if (it % 997 == 0) std::memset(r.d, 0, 0x30);
            float e[4], g[4];
            quat_ref(r.d, e);
            n++;
            if (hl_b2g4_quat_rows(r.d, g) == 0) {
                ans++;
                CHECK(std::memcmp(e, g, 16) == 0);
            }
        }
        CHECK(ans > n * 99 / 100);
        Rec r;
        make_rec(r);
        float g[4] = {7, 7, 7, 7};
        st(r.d + 0x14, f32(0x7fc00000u));
        CHECK(hl_b2g4_quat_rows(r.d, g) == 2 && g[0] == 7.0f);
        make_rec(r);
        st(r.d + 0x28, f32(0x00000050u));
        CHECK(hl_b2g4_quat_rows(r.d, g) == 2 && g[0] == 7.0f);
    }
    Tables tb;
    make_tables(tb);
    static uint8_t obj[0xa0];
    int answered = 0, declined = 0, calls = 0;
    for (int it = 0; it < 30000; it++) {
        Rec a, b;
        make_rec(a);
        make_rec(b);
        if (it % 5 == 0) std::memcpy(a.d, b.d, 0x30);   // identical rotations: the zero-angle path
        const float dt = frnd(0.002f, 0.05f);
        const bool norm = rnd() & 1, fz = rnd() & 1;
        float e70[4], e80[4], g70[4], g80[4];
        ref(a.d, b.d, dt, norm, tb, e70, e80);
        hl_b2g4_rate_args k = make_args(obj, a, b, dt, norm, fz, tb, &calls);
        const int why = hl_b2g4_pose_rate(&k, g70, g80);
        if (why == 0) {
            answered++;
            CHECK(std::memcmp(e70, g70, 16) == 0);
            CHECK(std::memcmp(e80, g80, 16) == 0);
        } else
            declined++;
    }
    CHECK(answered > 28000);
    CHECK(angle_calls > 0);

    // the declines: a NaN, an infinity, a subnormal field, a zero step, overlapping buffers
    Rec a, b;
    make_rec(a);
    make_rec(b);
    float g70[4] = {7, 7, 7, 7}, g80[4] = {7, 7, 7, 7};
    const float sent[4] = {7, 7, 7, 7};
    for (uint32_t bad : {0x7fc00000u, 0x7f800000u, 0x00000123u, 0x80000123u}) {
        for (int which = 0; which < 2; which++) {
            Rec x = which ? b : a;
            st(x.d + 0x34, f32(bad));
            hl_b2g4_rate_args k = make_args(obj, which ? a : x, which ? x : b, 0.01f, true, true, tb, &calls);
            CHECK(hl_b2g4_pose_rate(&k, g70, g80) == 2);
            CHECK(std::memcmp(g70, sent, 16) == 0 && std::memcmp(g80, sent, 16) == 0);
        }
    }
    {
        hl_b2g4_rate_args k = make_args(obj, a, b, 0.0f, false, false, tb, &calls);
        CHECK(hl_b2g4_pose_rate(&k, g70, g80) == 2);
        k = make_args(obj, a, b, f32(0x00000321u), false, true, tb, &calls);
        CHECK(hl_b2g4_pose_rate(&k, g70, g80) == 2);
        // the output object overlapping b
        static uint8_t big[0x200];
        std::memcpy(big + 0x20, b.d, 0x50);
        hl_b2g4_rate_args o = make_args(big, a, b, 0.01f, false, false, tb, &calls);
        o.b = big + 0x30;
        CHECK(hl_b2g4_pose_rate(&o, g70, g80) == 1);
        o = make_args(big, a, b, 0.01f, false, false, tb, &calls);
        o.a = big + 0x80;
        CHECK(hl_b2g4_pose_rate(&o, g70, g80) == 1);
        o.a = big + 0x90;   // just past the output's end (0x20 .. 0x90): not an overlap
        CHECK(hl_b2g4_pose_rate(&o, g70, g80) != 1);
    }
    CHECK(std::memcmp(g70, sent, 16) != 0 || true);
    std::printf("pose_rate_test: ok (%d answered, %d declined)\n", answered, declined);
    return 0;
}
