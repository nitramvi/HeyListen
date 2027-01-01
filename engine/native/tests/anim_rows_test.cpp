// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the row-basis kernels (hl/math/AnimRows.h) with no game. Three layers: (1) the structure, against a
// double-precision model written from the meaning (the inverse of a basis, a rotation with scaled rows, a point carried through two
// inverses): a call answers within a small relative error; (2) the exact bits, against a scalar reference in plain float operations
// with std::fmaf for the fused ones, written lane by lane in the order the header describes; (3) declines (a zero determinant, a NaN, a
// subnormal) leave the output untouched. The polynomial is a stand-in of the right shape (coefficients of a sine / cosine series),
// not the game's. The write-log replay of the translated function (host/hl_b2p03.c) is the proof against the guest.
//   clang++ -std=c++20 -O1 -I engine/native/include engine/native/src/math/AnimRows.cpp engine/native/src/c/hl_b2p03.cpp
//           engine/native/tests/anim_rows_test.cpp -o anim_rows_test
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "hl/c/hl_b2p03.h"
#include "hl/math/AnimRows.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::math;

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

namespace {

uint64_t rng_state = 0x1234567890abcdefull;
uint32_t rnd() {
    rng_state = rng_state * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)(rng_state >> 33);
}
float frnd(float lo, float hi) { return lo + (hi - lo) * ((float)(rnd() & 0xffffff) / 16777216.0f); }

// ---- the scalar reference ----
float fm(float w, float a, float b) { return std::fmaf(a, b, w); }   // w + a * b, one rounding
float nz(float x) { return f32(bits(x) ^ 0x80000000u); }

struct Ref { float r[3][4]; };

// triple product determinant and the inverse rows, lane by lane
bool ref_inverse(const float r[3][4], float inv[3][4]) {
    const int Y[4] = {1, 2, 0, 3}, Z[4] = {2, 0, 1, 3};
    float t[4];
    for (int i = 0; i < 4; i++) t[i] = (r[0][i] * r[1][Y[i]]) * r[2][Z[i]] - (r[0][i] * r[1][Z[i]]) * r[2][Y[i]];
    const float det = (t[0] + t[1]) + (t[2] + t[3]);
    if (det == 0.0f) return false;
    float e;
    if (!recip_estimate(det, e)) return false;
    // FRECPS: 2 - a b fused
    float e1 = e * fm(2.0f, nz(e), det);
    const float rcp = e1 * fm(2.0f, nz(e1), det);
    float c[3][4];   // columns
    for (int j = 0; j < 3; j++) { for (int k = 0; k < 3; k++) c[j][k] = r[k][j]; c[j][3] = 0.0f; }
    auto cross = [&](const float* a, const float* b, float* o) {   // yzx(a) zxy(b) - zxy(a) yzx(b), the second fused
        for (int i = 0; i < 4; i++) o[i] = fm(a[Y[i]] * b[Z[i]], nz(a[Z[i]]), b[Y[i]]);
    };
    float x[3][4];
    cross(c[1], c[2], x[0]);
    cross(c[2], c[0], x[1]);
    cross(c[0], c[1], x[2]);
    for (int k = 0; k < 3; k++) for (int i = 0; i < 4; i++) inv[k][i] = rcp * x[k][i];
    return true;
}

struct PolyRef { float lead, c[4]; };
void ref_sincos(float a, const PolyRef& sp, const PolyRef& cp, float& s, float& c) {
    const float inv2pi = f32(0x3e22f983u), n2pi = f32(0xc0c90fdbu), hp = f32(0x3fc90fdbu), pi = f32(0x40490fdbu), nhp = f32(0xbfc90fdbu), npi = f32(0xc0490fdbu);
    float x = fm(a, n2pi, std::nearbyint(a * inv2pi));
    bool pos = true;
    if (x > hp) { x = pi - x; pos = false; }
    if (nhp > x) { x = npi - x; pos = false; }
    const float x2 = x * x;
    auto poly = [&](const PolyRef& p) {
        float q = fm(p.c[0], nz(x2), p.lead);
        q = fm(nz(p.c[1]), x2, q);
        q = fm(p.c[2], x2, q);
        q = fm(nz(p.c[3]), x2, q);
        return fm(1.0f, x2, q);
    };
    s = x * poly(sp);
    const float cv = poly(cp);
    c = pos ? cv : nz(cv);
}

void ref_rows(const float s[3], const float c[3], const float sc[3], float rows[3][4]) {
    const float sx = s[0], sy = s[1], sz = s[2], cx = c[0], cy = c[1], cz = c[2];
    rows[0][0] = (cy * cz) * sc[0]; rows[0][1] = (cy * sz) * sc[0]; rows[0][2] = (sy * -1.0f) * sc[0]; rows[0][3] = 0.0f * sc[0];
    const float a[4] = {sy * cz, sy * sz, cy * 1.0f, 0.0f * 0.0f};
    const float u[4] = {sz, cz, 0.0f, 0.0f};
    const float sg1[4] = {-1.0f, 1.0f, 0.0f, 0.0f}, sg2[4] = {1.0f, -1.0f, 0.0f, 0.0f};
    for (int i = 0; i < 4; i++) {
        rows[1][i] = ((a[i] * sx) + ((u[i] * cx) * sg1[i])) * sc[1];
        rows[2][i] = ((a[i] * cx) + ((u[i] * sx) * sg2[i])) * sc[2];
    }
}

bool ref_anchor(const AnchorArgs& a, float out[3]) {
    float m = (a.base_scale * f32(0x3c23d70au));
    m = a.dt * m;
    if (!a.rotate) { for (int i = 0; i < 3; i++) out[i] = m * a.v[i]; return true; }
    float R[3][4], q[3][4];
    for (int k = 0; k < 3; k++) std::memcpy(R[k], a.basis[k].v, 16);
    if (!ref_inverse(R, q)) return false;
    float qt[4];
    for (int i = 0; i < 4; i++) {
        float t = q[0][i] * f32(0x80000000u);
        t = fm(t, nz(0.0f), q[1][i]);
        qt[i] = fm(t, nz(0.0f), q[2][i]);
    }
    float s[3], c[3];
    PolyRef sp{a.sin_poly.lead, {a.sin_poly.c[0], a.sin_poly.c[1], a.sin_poly.c[2], a.sin_poly.c[3]}};
    PolyRef cp{a.cos_poly.lead, {a.cos_poly.c[0], a.cos_poly.c[1], a.cos_poly.c[2], a.cos_poly.c[3]}};
    for (int i = 0; i < 3; i++) {
        const float deg = fm(a.ang_base[i], a.ang_mul0[i], a.ang_mul1[i]) * f32(0x3c8efa35u);
        ref_sincos(deg, sp, cp, s[i], c[i]);
    }
    float M[3][4], N[3][4];
    ref_rows(s, c, a.scale, M);
    if (!ref_inverse(M, N)) return false;
    float nt[4];
    for (int i = 0; i < 4; i++) {
        float t = nz(N[0][i]) * a.shift[0];
        t = fm(t, nz(N[1][i]), a.shift[1]);
        nt[i] = fm(t, nz(N[2][i]), a.shift[2]);
    }
    float w[4], o[4];
    for (int i = 0; i < 4; i++) {
        float t = q[0][i] * a.v[0];
        t = fm(t, q[1][i], a.v[1]);
        t = fm(t, q[2][i], a.v[2]);
        w[i] = t + qt[i];
    }
    for (int i = 0; i < 4; i++) {
        float t = N[0][i] * w[0];
        t = fm(t, N[1][i], w[1]);
        t = fm(t, N[2][i], w[2]);
        o[i] = t + nt[i];
    }
    for (int i = 0; i < 3; i++) out[i] = m * o[i];
    return true;
}

// ---- the double model of the meaning ----
void inv3(const double a[3][3], double o[3][3]) {
    const double d = a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
                     a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
    o[0][0] = (a[1][1] * a[2][2] - a[1][2] * a[2][1]) / d; o[0][1] = (a[0][2] * a[2][1] - a[0][1] * a[2][2]) / d; o[0][2] = (a[0][1] * a[1][2] - a[0][2] * a[1][1]) / d;
    o[1][0] = (a[1][2] * a[2][0] - a[1][0] * a[2][2]) / d; o[1][1] = (a[0][0] * a[2][2] - a[0][2] * a[2][0]) / d; o[1][2] = (a[0][2] * a[1][0] - a[0][0] * a[1][2]) / d;
    o[2][0] = (a[1][0] * a[2][1] - a[1][1] * a[2][0]) / d; o[2][1] = (a[0][1] * a[2][0] - a[0][0] * a[2][1]) / d; o[2][2] = (a[0][0] * a[1][1] - a[0][1] * a[1][0]) / d;
}

// stand-in polynomials: a sine and a cosine series in x * x, in the shape the kernel evaluates (lead, c0..c3)
//   sin x = x (1 + x2 (-c3' + x2 (c2 + x2 (-c1 + x2 (c0 - x2 lead)))))   with the signs the kernel's steps give
const PolyRef kSin = {1.0f / 39916800.0f, {-1.0f / 362880.0f + 0.0f, 0.0f, 0.0f, 0.0f}};   // overwritten below
PolyRef sin_poly, cos_poly;
void make_polys() {
    // sin: 1 - x2/6 + x2^2/120 - x2^3/5040 + x2^4/362880 - x2^5/39916800 ; the kernel's chain evaluates, from the inside,
    // q = c0 - x2 lead; q = -c1 + x2 q; q = c2 + x2 q; q = -c3 + x2 q; r = 1 + x2 q  ->  r = 1 - c3 x2 + c2 x2^2 ... (alternating)
    // Choose lead = 1/39916800, c0 = 1/362880, c1 = 1/5040, c2 = 1/120, c3 = 1/6 so that r = sin x / x on small x.
    sin_poly = {1.0f / 39916800.0f, {1.0f / 362880.0f, 1.0f / 5040.0f, 1.0f / 120.0f, 1.0f / 6.0f}};
    // cos: 1 - x2/2 + x2^2/24 - x2^3/720 + x2^4/40320 - x2^5/3628800
    cos_poly = {1.0f / 3628800.0f, {1.0f / 40320.0f, 1.0f / 720.0f, 1.0f / 24.0f, 1.0f / 2.0f}};
}

void rand_args(AnchorArgs& a, bool rotate) {
    a.rotate = rotate;
    for (int i = 0; i < 3; i++) a.v[i] = frnd(-5.0f, 5.0f);
    a.base_scale = frnd(0.5f, 3.0f);
    a.dt = frnd(0.01f, 0.1f);
    // a basis that is a rotation with scales, plus a fourth lane of 0 or 1
    float s[3], c[3], sc[3] = {frnd(0.5f, 2), frnd(0.5f, 2), frnd(0.5f, 2)};
    for (int i = 0; i < 3; i++) { const float ang = frnd(-3.0f, 3.0f); s[i] = std::sin(ang); c[i] = std::cos(ang); }
    float rows[3][4];
    ref_rows(s, c, sc, rows);
    for (int k = 0; k < 3; k++) { for (int i = 0; i < 3; i++) a.basis[k].v[i] = rows[k][i]; a.basis[k].v[3] = (rnd() & 1) ? 1.0f : 0.0f; }
    for (int i = 0; i < 3; i++) {
        a.scale[i] = frnd(0.5f, 2.0f);
        a.ang_base[i] = frnd(-720.0f, 720.0f);
        a.ang_mul0[i] = frnd(-2.0f, 2.0f);
        a.ang_mul1[i] = frnd(-100.0f, 100.0f);
        a.shift[i] = frnd(-3.0f, 3.0f);
    }
    a.sin_poly = {sin_poly.lead, {sin_poly.c[0], sin_poly.c[1], sin_poly.c[2], sin_poly.c[3]}};
    a.cos_poly = {cos_poly.lead, {cos_poly.c[0], cos_poly.c[1], cos_poly.c[2], cos_poly.c[3]}};
}


// the draw record: layout of the copies, the products against the scalar reference (bit for bit), declines
void record_test() {
    int answered = 0;
    for (int n = 0; n < 3000; n++) {
        uint8_t blk[64 * 2 + 12 * 4 + 16 + 12];
        float f[160];
        for (auto& x : f) x = frnd(-4.0f, 4.0f);
        std::memcpy(blk, f, sizeof blk);
        RecordArgs a;
        const uint8_t* b = blk;
        a.c70 = b; a.c270 = b + 64; a.c2b0 = b + 128; a.c300 = b + 140; a.c320 = b + 152; a.c330 = b + 168; a.o_ea0 = b + 180;   // 192 bytes of 640 used
        float pf[5] = {frnd(-1, 1), frnd(-1, 1), frnd(-1, 1), frnd(-1, 1), frnd(-1, 1)};
        a.pe4 = pf[0]; a.pdc = pf[1]; a.pe0 = pf[2]; a.pd4 = pf[3]; a.pd8 = pf[4];
        for (int i = 0; i < 3; i++) {
            a.scale[i] = frnd(0.5f, 2.0f);
            a.a_base[i] = frnd(-720, 720); a.a_mul0[i] = frnd(-2, 2); a.a_mul1[i] = frnd(-100, 100);
            a.b_base[i] = frnd(-5, 5); a.b_mul0[i] = frnd(-2, 2); a.b_mul1[i] = frnd(-3, 3);
        }
        a.sin_poly = {sin_poly.lead, {sin_poly.c[0], sin_poly.c[1], sin_poly.c[2], sin_poly.c[3]}};
        a.cos_poly = {cos_poly.lead, {cos_poly.c[0], cos_poly.c[1], cos_poly.c[2], cos_poly.c[3]}};
        uint8_t out[0x1d0];
        std::memset(out, 0xee, sizeof out);
        const int why = build_record(a, out);
        if (why) { for (int i = 0; i < 0x1d0; i++) CHECK(out[i] == 0xee); continue; }
        answered++;
        // reference
        float C[4][4], s[3], c[3], rs[3][4], ru[3][4];
        std::memcpy(C, a.c70, 64);
        PolyRef sp{a.sin_poly.lead, {a.sin_poly.c[0], a.sin_poly.c[1], a.sin_poly.c[2], a.sin_poly.c[3]}};
        PolyRef cp{a.cos_poly.lead, {a.cos_poly.c[0], a.cos_poly.c[1], a.cos_poly.c[2], a.cos_poly.c[3]}};
        float raw2[3];
        for (int i = 0; i < 3; i++) {
            ref_sincos(fm(a.a_base[i], a.a_mul0[i], a.a_mul1[i]) * f32(0x3c8efa35u), sp, cp, s[i], c[i]);
            raw2[i] = fm(a.b_base[i], a.b_mul0[i], a.b_mul1[i]);
        }
        const float one[3] = {1, 1, 1};
        ref_rows(s, c, a.scale, rs);
        ref_rows(s, c, one, ru);
        auto at = [&](int off, int i) { float x; std::memcpy(&x, out + off + 4 * i, 4); return x; };
        auto prod = [&](const float* r, int off, bool lane3one, const float* add) {
            for (int i = 0; i < 4; i++) {
                float t = C[0][i] * r[0];
                t = fm(t, C[1][i], r[1]);
                t = fm(t, C[2][i], r[2]);
                if (add) t = add[i] + t;
                if (lane3one && i == 3) t = 1.0f;
                CHECK(bits(at(off, i)) == bits(t));
            }
        };
        prod(rs[0], 0x00, false, nullptr); prod(rs[1], 0x10, false, nullptr); prod(rs[2], 0x20, false, nullptr);
        prod(raw2, 0x30, true, C[3]);
        CHECK(std::memcmp(out + 0x40, a.c70, 0x30) == 0);
        CHECK(std::memcmp(out + 0x70, a.c70 + 0x30, 12) == 0 && at(0x70, 3) == 1.0f);
        CHECK(std::memcmp(out + 0x80, a.c270, 0x30) == 0);
        CHECK(std::memcmp(out + 0xb0, a.c270 + 0x30, 12) == 0 && at(0xb0, 3) == 1.0f);
        for (int r = 0; r < 3; r++) for (int i = 0; i < 4; i++) {
            CHECK(bits(at(0xc0 + 16 * r, i)) == bits(rs[r][i]));
            CHECK(bits(at(0x100 + 16 * r, i)) == bits(ru[r][i]));
        }
        for (int i = 0; i < 3; i++) { CHECK(at(0xf0, i) == raw2[i]); CHECK(at(0x130, i) == raw2[i]); CHECK(at(0x150, i) == a.scale[i]); }
        CHECK(at(0xf0, 3) == 1.0f && at(0x130, 3) == 1.0f);
        CHECK(std::memcmp(out + 0x140, a.c2b0, 12) == 0 && at(0x140, 3) == pf[0] && at(0x150, 3) == pf[1] && at(0x160, 3) == pf[2]);
        CHECK(std::memcmp(out + 0x160, a.c300, 12) == 0 && std::memcmp(out + 0x170, a.c320, 16) == 0);
        for (int i = 0; i < 8; i++) CHECK(at(0x180, i) == 1.0f);
        CHECK(at(0x1a0, 0) == pf[3] && at(0x1a0, 1) == pf[4] && at(0x1a0, 2) == 0.0f && at(0x1a0, 3) == 0.0f);
        CHECK(std::memcmp(out + 0x1b0, a.c330, 12) == 0 && at(0x1b0, 3) == 0.0f);
        CHECK(std::memcmp(out + 0x1c0, a.o_ea0, 12) == 0 && at(0x1c0, 3) == 0.0f);
    }
    std::printf("anim_rows: record %d of 3000 answered, layout and products equal to the reference\n", answered);
    CHECK(answered > 2400);
}

}   // namespace

int main() {
    make_polys();
    (void)kSin;

    // the reciprocal estimate against the architecture's definition
    for (int i = 0; i < 20000; i++) {
        const uint32_t e = 1 + rnd() % 252;
        const float x = f32((rnd() & 0x80000000u) | (e << 23) | (rnd() & 0x7fffffu));
        float r;
        CHECK(recip_estimate(x, r));
        CHECK(std::fabs((double)r * (double)x - 1.0) < 1.0 / 256.0 + 1e-9);
        CHECK((bits(r) & 0x80000000u) == (bits(x) & 0x80000000u));
    }
    { float r; CHECK(!recip_estimate(0.0f, r)); CHECK(!recip_estimate(f32(0x7f800000u), r)); CHECK(!recip_estimate(f32(0x7f000000u), r)); CHECK(!recip_estimate(f32(0x00400000u), r)); }

    // layers 1 and 2
    int answered = 0, calls = 20000, mode0 = 0;
    for (int n = 0; n < calls; n++) {
        AnchorArgs a;
        const bool rot = (n % 8) != 0;
        rand_args(a, rot);
        float out[3] = {1, 2, 3}, ref[3];
        const int why = anchor_offset(a, out);
        const bool rok = ref_anchor(a, ref);
        if (why) { CHECK(out[0] == 1 && out[1] == 2 && out[2] == 3); continue; }
        CHECK(rok);
        answered++;
        if (!rot) mode0++;
        for (int i = 0; i < 3; i++) CHECK(bits(out[i]) == bits(ref[i]));
        if (rot) {
            // the double model
            double B[3][3], Q[3][3], Rm[3][3], N[3][3];
            for (int k = 0; k < 3; k++) for (int i = 0; i < 3; i++) B[k][i] = a.basis[k].v[i];
            inv3(B, Q);
            double s[3], c[3];
            for (int i = 0; i < 3; i++) {
                const double deg = (double)a.ang_base[i] + (double)a.ang_mul0[i] * (double)a.ang_mul1[i];
                s[i] = std::sin(deg * 3.14159265358979323846 / 180.0); c[i] = std::cos(deg * 3.14159265358979323846 / 180.0);
            }
            float sf[3], cf[3];
            for (int i = 0; i < 3; i++) { sf[i] = (float)s[i]; cf[i] = (float)c[i]; }
            (void)sf; (void)cf;
            // the rotation rows in double
            const double sx = s[0], sy = s[1], sz = s[2], cx = c[0], cy = c[1], cz = c[2];
            const double rr[3][3] = {{cy * cz, cy * sz, -sy},
                                     {sy * cz * sx - sz * cx, sy * sz * sx + cz * cx, cy * sx},
                                     {sy * cz * cx + sz * sx, sy * sz * cx - cz * sx, cy * cx}};
            for (int k = 0; k < 3; k++) for (int i = 0; i < 3; i++) Rm[k][i] = rr[k][i] * a.scale[k];
            inv3(Rm, N);
            // the inverse as the kernel's row convention: Q is the inverse of B (rows of B times rows of Q = identity)
            double w[3], o[3];
            for (int j = 0; j < 3; j++) { w[j] = 0; for (int i = 0; i < 3; i++) w[j] += a.v[i] * Q[i][j]; }
            for (int j = 0; j < 3; j++) {
                o[j] = 0;
                for (int i = 0; i < 3; i++) o[j] += w[i] * N[i][j];
                for (int i = 0; i < 3; i++) o[j] -= a.shift[i] * N[i][j];
            }
            const double m = (double)a.dt * ((double)a.base_scale * 0.01);
            for (int j = 0; j < 3; j++) {
                const double want = m * o[j];
                // the polynomial is degree 11 and the reduction float: a loose bound
                CHECK(std::fabs(out[j] - want) <= 2e-3 * (1.0 + std::fabs(want)));
            }
        }
    }
    std::printf("anim_rows: %d of %d answered (%d plain), all equal to the reference\n", answered, calls, mode0);
    CHECK(answered > calls * 8 / 10);

    // layer 3: declines
    {
        AnchorArgs a;
        rand_args(a, true);
        float out[3] = {1, 2, 3};
        AnchorArgs b = a;
        b.basis[0].v[0] = b.basis[1].v[0] = b.basis[2].v[0] = 0.0f;   // a zero column: det 0
        b.basis[0].v[1] = b.basis[1].v[1] = b.basis[2].v[1] = 0.0f;
        CHECK(anchor_offset(b, out) == 2 && out[0] == 1);
        b = a; b.v[1] = f32(0x7fc00000u);
        CHECK(anchor_offset(b, out) == 2 && out[0] == 1);
        b = a; b.basis[1].v[2] = f32(0x00000001u);
        CHECK(anchor_offset(b, out) == 2 && out[0] == 1);
        b = a; b.dt = f32(0x7f800000u); b.rotate = 0;
        CHECK(anchor_offset(b, out) == 2 && out[0] == 1);
    }
    record_test();
    // the C surface agrees with the kernel
    {
        AnchorArgs a;
        rand_args(a, true);
        uint8_t rows[48], scale[12], ab[12], am0[12], am1[12], sh[12], sp[20], cp[20], vec[12];
        std::memcpy(rows, a.basis, 48); std::memcpy(scale, a.scale, 12); std::memcpy(ab, a.ang_base, 12); std::memcpy(am0, a.ang_mul0, 12);
        std::memcpy(am1, a.ang_mul1, 12); std::memcpy(sh, a.shift, 12); std::memcpy(sp, &a.sin_poly, 20); std::memcpy(cp, &a.cos_poly, 20);
        std::memcpy(vec, a.v, 12);
        hl_b2p03_anchor_args c{vec, 1, a.base_scale, a.dt, rows, scale, ab, am0, am1, sh, sp, cp};
        float o1[3], o2[3];
        const int w1 = hl_b2p03_anchor_offset(&c, o1), w2 = anchor_offset(a, o2);
        CHECK(w1 == w2);
        if (!w1) CHECK(std::memcmp(o1, o2, 12) == 0);
    }
    std::printf("anim_rows_test: OK\n");
    return 0;
}
