// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the skinning pose step's kernel (hl/math/SkinPose.h) with no game. The reference is the header's description
// written with plain scalar float operations in the guest's order. A call the kernel answers must give the reference's bytes exactly;
// a call it declines is any with a value outside the exact rules. The replay check of the translated function (host/hl_b2g4c.c) proves
// the kernel against the guest.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "hl/c/hl_b2g4c.h"
#include "hl/math/Exact.h"
#include "hl/math/SkinPose.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::math;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {

uint64_t rng_state = 0x243f6a8885a308d3ull;
uint32_t rnd() {
    rng_state = rng_state * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(rng_state >> 33);
}
float frnd(float lo, float hi) { return lo + (hi - lo) * ((float)(rnd() & 0xffffff) / 16777216.0f); }
float ld(const uint8_t* p) { float f; std::memcpy(&f, p, 4); return f; }
void st(uint8_t* p, float f) { std::memcpy(p, &f, 4); }

// the reference of 0x801c0d7c (the rows to a quaternion), plain float operations in the guest's order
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

void tbl_ref(const float in[4], const uint8_t idx[16], float out[4]) {
    uint8_t s[16], r[16];
    std::memcpy(s, in, 16);
    for (int i = 0; i < 16; i++) r[i] = idx[i] < 16 ? s[idx[i]] : 0;
    std::memcpy(out, r, 16);
}

struct Tables {
    uint8_t t[5][16];
};
void make_tables(Tables& tb, int variant) {
    // permutations of the lanes (as the guest's: it holds shuffles of lanes); variant 1 has bytes of 16 or more (zero lanes), as TBL defines
    static const int lane_of[5][4] = {{1, 2, 0, 3}, {3, 3, 3, 0}, {3, 3, 3, 3}, {0, 1, 2, 3}, {2, 0, 1, 3}};
    for (int k = 0; k < 5; k++)
        for (int l = 0; l < 4; l++)
            for (int b = 0; b < 4; b++) tb.t[k][4 * l + b] = (uint8_t)(4 * lane_of[k][l] + b);
    if (variant) {
        tb.t[3][0] = 0x40;
        tb.t[1][12] = 0x10;
        tb.t[2][4] = 0xff;
    }
}

// the whole function, one element after the other
void ref_all(const uint8_t* in, uint32_t n, const float refv[4], const float sc[2], const Tables& tb, std::vector<float>& out) {
    out.assign((size_t)n * 8, 0.0f);
    float ref[4];
    std::memcpy(ref, refv, 16);
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t* e = in + (size_t)i * 0x40;
        float q[4];
        quat_ref(e, q);
        const float d = (ref[0] * q[0] + ref[1] * q[1]) + (ref[2] * q[2] + ref[3] * q[3]);
        if (d < 0.0f)
            for (float& x : q) x = -x;
        const float v[4] = {sc[0] * ld(e + 0x30), sc[1] * ld(e + 0x34), sc[0] * ld(e + 0x38), 0.0f};
        float p0[4], p1[4], p2[4], p3[4];
        tbl_ref(v, tb.t[0], p0);
        tbl_ref(v, tb.t[1], p1);
        tbl_ref(q, tb.t[2], p2);
        tbl_ref(q, tb.t[3], p3);
        float h[4], s[4], hp[4], t[4];
        for (int k = 0; k < 4; k++) {
            h[k] = p1[k] * p3[k] - p0[k] * p2[k];
            s[k] = p1[k] * p2[k] + p0[k] * p3[k];
        }
        tbl_ref(h, tb.t[4], hp);
        for (int k = 0; k < 4; k++) t[k] = hp[k] - s[k];
        float* o = out.data() + 8 * (size_t)i;
        std::memcpy(o, q, 16);
        o[4] = -t[0], o[5] = -t[1], o[6] = -t[2], o[7] = t[3];
        if (i == 0) std::memcpy(ref, q, 16);
    }
}

void make_elem(uint8_t* e, int mode) {
    std::memset(e, 0, 0x40);
    float ax[3] = {frnd(-1, 1), frnd(-1, 1), frnd(-1, 1)};
    const float nn = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]) + 1e-3f;
    for (float& v : ax) v /= nn;
    const float th = frnd(-3.0f, 3.0f), c = std::cos(th), s = std::sin(th), k = 1.0f - c;
    const float m[3][3] = {{c + ax[0] * ax[0] * k, ax[0] * ax[1] * k - ax[2] * s, ax[0] * ax[2] * k + ax[1] * s},
                           {ax[1] * ax[0] * k + ax[2] * s, c + ax[1] * ax[1] * k, ax[1] * ax[2] * k - ax[0] * s},
                           {ax[2] * ax[0] * k - ax[1] * s, ax[2] * ax[1] * k + ax[0] * s, c + ax[2] * ax[2] * k}};
    for (int rr = 0; rr < 3; rr++)
        for (int cc = 0; cc < 3; cc++) st(e + 16 * rr + 4 * cc, m[rr][cc]);
    if (mode == 1)
        for (int rr = 0; rr < 3; rr++)
            for (int cc = 0; cc < 3; cc++) st(e + 16 * rr + 4 * cc, frnd(-1.0f, 1.0f));   // arbitrary rows
    if (mode == 2) std::memset(e, 0, 0x30);                                              // the zero path
    for (int k = 0; k < 4; k++) st(e + 0x30 + 4 * k, frnd(-30.0f, 30.0f));
    st(e + 0x0c, frnd(-5, 5));   // the rows' fourth lanes are not read
    st(e + 0x1c, frnd(-5, 5));
    st(e + 0x2c, frnd(-5, 5));
}

const uint8_t* const* ptrs(const Tables& tb, const uint8_t* out[5]) {
    for (int i = 0; i < 5; i++) out[i] = tb.t[i];
    return out;
}

}   // namespace

int main() {
    int answered = 0, declined = 0;
    for (int it = 0; it < 20000; it++) {
        Tables tb;
        make_tables(tb, it % 4 == 3);
        const uint32_t n = 1 + rnd() % 12;
        std::vector<uint8_t> in((size_t)n * 0x40);
        for (uint32_t i = 0; i < n; i++) make_elem(in.data() + (size_t)i * 0x40, it % 7 == 0 ? 1 : (it % 997 == 0 && i == 1 ? 2 : 0));
        float refv[4];
        for (float& x : refv) x = frnd(-1.0f, 1.0f);
        float sc[2] = {frnd(0.1f, 3.0f), frnd(0.1f, 3.0f)};
        if (it % 11 == 0) sc[0] = sc[1] = 1.0f;
        std::vector<float> e, g(n * 8, 7.0f);
        ref_all(in.data(), n, refv, sc, tb, e);
        const uint8_t* tp[5];
        const int fz = rnd() & 1;
        const int why = hl_b2g4c_skin_pose(in.data(), n, reinterpret_cast<const uint8_t*>(refv), reinterpret_cast<const uint8_t*>(sc), ptrs(tb, tp), fz,
                                           g.data());
        if (why == 0) {
            answered++;
            CHECK(std::memcmp(e.data(), g.data(), (size_t)n * 32) == 0);
        } else {
            declined++;
        }
    }
    CHECK(answered > 18000);

    // the declines: a NaN, an infinity, a subnormal (FZ), in the vector's fourth lane (multiplied and discarded), the rows, the reference, the scale
    Tables tb;
    make_tables(tb, 0);
    const uint8_t* tp[5];
    ptrs(tb, tp);
    std::vector<uint8_t> in(0x40 * 3);
    for (int i = 0; i < 3; i++) make_elem(in.data() + 0x40 * i, 0);
    float refv[4] = {0.5f, 0.5f, 0.5f, 0.5f}, sc[2] = {1.5f, 2.5f};
    float g[24];
    const uint8_t* ref8 = reinterpret_cast<const uint8_t*>(refv);
    const uint8_t* sc8 = reinterpret_cast<const uint8_t*>(sc);
    CHECK(hl_b2g4c_skin_pose(in.data(), 3, ref8, sc8, tp, 0, g) == 0);
    for (uint32_t bad : {0x7fc00000u, 0x7f800000u, 0xff800000u}) {
        for (size_t off : {size_t(0x3c), size_t(0x30), size_t(0x04), size_t(0x28), size_t(0x40 + 0x38), size_t(0x80 + 0x14)}) {
            std::vector<uint8_t> x = in;
            st(x.data() + off, f32(bad));
            CHECK(hl_b2g4c_skin_pose(x.data(), 3, ref8, sc8, tp, 0, g) == 2);
        }
        float r2[4] = {0.5f, f32(bad), 0.5f, 0.5f};
        CHECK(hl_b2g4c_skin_pose(in.data(), 3, reinterpret_cast<const uint8_t*>(r2), sc8, tp, 0, g) == 2);
        float s2[2] = {1.5f, f32(bad)};
        CHECK(hl_b2g4c_skin_pose(in.data(), 3, ref8, reinterpret_cast<const uint8_t*>(s2), tp, 1, g) == 2);
    }
    {   // a subnormal vector field: answered without FZ when the product is exact zero..., declined under FZ
        std::vector<uint8_t> x = in;
        st(x.data() + 0x3c, f32(0x00000123u));
        CHECK(hl_b2g4c_skin_pose(x.data(), 3, ref8, sc8, tp, 1, g) == 2);
        // a product that overflows (a clean array: the subnormal above is gone)
        x = in;
        st(x.data() + 0x38, 1e30f);
        float big[2] = {1e30f, 1.0f};
        CHECK(hl_b2g4c_skin_pose(x.data(), 3, ref8, reinterpret_cast<const uint8_t*>(big), tp, 0, g) == 2);
        CHECK(hl_b2g4c_skin_pose(x.data(), 3, ref8, sc8, tp, 0, g) == 0);   // (1e30 times an ordinary scale is fine: the huge scale made it overflow)
        // a product that is tiny (below the smallest normal, not a zero of a zero operand); the other lanes ordinary
        x = in;
        CHECK(hl_b2g4c_skin_pose(x.data(), 3, ref8, sc8, tp, 0, g) == 0);
        float tiny[2] = {1e-30f, 1.0f};
        st(x.data() + 0x30, 1e-20f);
        CHECK(hl_b2g4c_skin_pose(x.data(), 3, ref8, reinterpret_cast<const uint8_t*>(tiny), tp, 0, g) == 2);
    }
    // a one element array and the hemisphere: the reference opposite to the quaternion negates it
    {
        float q[4];
        quat_ref(in.data(), q);
        float opp[4] = {-q[0], -q[1], -q[2], -q[3]};
        std::vector<float> e;
        ref_all(in.data(), 1, opp, sc, tb, e);
        float o[8];
        CHECK(hl_b2g4c_skin_pose(in.data(), 1, reinterpret_cast<const uint8_t*>(opp), sc8, tp, 0, o) == 0);
        CHECK(std::memcmp(e.data(), o, 32) == 0);
        CHECK(std::memcmp(o, q, 4) != 0 || q[0] == 0.0f);   // negated
    }
    std::printf("skin_pose_test: ok (%d answered, %d declined)\n", answered, declined);
    return 0;
}
