// Copyright (C) 2026 Sacrappy

// Game-free differential test of hl::math::palette_build (NATIVE batch 2, packet P33, guest 0x81500200).
// Build: clang++ -std=c++20 -O2 -Wall -Wextra -ffp-contract=off -I engine/native/include engine/native/tests/palette_blend_test.cpp
//        engine/native/src/math/PaletteBlend.cpp engine/native/src/c/hl_b2p33.cpp -o palette_blend_test
// The reference below is written independently: plain float operations, std::fmaf (one rounding), its own decline predicate.
// Exit code 0 when every check passes.
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdint>

#include "hl/c/hl_b2p33.h"
#include "hl/math/PaletteBlend.h"

using namespace hl::math;

static int failures = 0;
#define CHECK(cond, ...)                                  \
    do {                                                  \
        if (!(cond)) {                                    \
            failures++;                                   \
            if (failures < 20) {                          \
                std::fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
                std::fprintf(stderr, __VA_ARGS__);        \
                std::fprintf(stderr, "\n");               \
            }                                             \
        }                                                 \
    } while (0)

static uint32_t bitsof(float f) { uint32_t b; std::memcpy(&b, &f, 4); return b; }

struct Rng {
    uint64_t s;
    uint64_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
    double unit() { return (double)(next() >> 11) / 9007199254740992.0; }
};

// a value from a mix: ordinary values over a wide exponent range, zeros of both signs, subnormals, huge values, NaN and infinity
static float gen(Rng &r) {
    const double u = r.unit();
    const bool neg = r.next() & 1;
    float v;
    if (u < 0.05) return neg ? -0.0f : 0.0f;
    if (u < 0.07) return std::bit_cast<float>((uint32_t)(r.next() % 0x7fffff) | (neg ? 0x80000000u : 0));   // subnormal
    if (u < 0.085) return neg ? -3.0e38f : 3.0e38f;
    if (u < 0.09) return std::bit_cast<float>(neg ? 0xffc00000u : 0x7fc00000u);   // NaN
    if (u < 0.095) return neg ? -INFINITY : INFINITY;
    const int e = (int)(r.next() % 41) - 20;
    v = (float)(0.5 + r.unit()) * std::ldexp(1.0f, e);
    return neg ? -v : v;
}

static bool ordinary_f(float f) { const int c = std::fpclassify(f); return c == FP_NORMAL || c == FP_ZERO; }
static bool zero_f(float f) { return f == 0.0f; }

// the independent reference: the guest's sequence of operations, one rounding each (fmaf for the fused ones)
static void reference(const PaletteBind &b, const PaletteMatrix &p, float out[3][4]) {
    for (int r = 0; r < 3; r++)
        for (int l = 0; l < 4; l++) {
            float t = b.v[0][l] * p.v[0][r];
            t = std::fmaf(b.v[1][l], p.v[1][r], t);
            t = std::fmaf(b.v[2][l], p.v[2][r], t);
            out[r][l] = l < 3 ? 0.0f + t : p.v[3][r] + t;
        }
}

// the reference's decline predicate: an input or an intermediate outside the rules (the kernel must decline), and the
// fused-sum midpoint case (where the kernel may decline, by its own rule)
static bool must_decline(const PaletteBind &b, const PaletteMatrix &p, bool &midpoint) {
    midpoint = false;
    bool bad = false;
    for (int k = 0; k < 3; k++) for (int l = 0; l < 4; l++) bad |= !ordinary_f(b.v[k][l]);
    for (int k = 0; k < 4; k++) for (int r = 0; r < 3; r++) bad |= !ordinary_f(p.v[k][r]);
    for (int r = 0; r < 3; r++)
        for (int l = 0; l < 4; l++) {
            const float a0 = b.v[0][l], x0 = p.v[0][r];
            float t = a0 * x0;
            if (!(std::fpclassify(t) == FP_NORMAL || (zero_f(t) && (zero_f(a0) || zero_f(x0))))) bad = true;
            for (int k = 1; k < 3; k++) {
                const float a = b.v[k][l], x = p.v[k][r];
                const double s = (double)a * (double)x + (double)t;
                const uint64_t sb = std::bit_cast<uint64_t>(s);
                if ((sb & 0x1fffffffull) == 0x10000000ull) midpoint = true;
                const float nt = std::fmaf(a, x, t);
                if (!(std::fpclassify(nt) == FP_NORMAL || (zero_f(nt) && (zero_f(a) || zero_f(x)) && zero_f(t)))) bad = true;
                t = nt;
            }
            const float addend = l < 3 ? 0.0f : p.v[3][r];
            const float sum = addend + t;
            if (!(std::fpclassify(sum) == FP_NORMAL || zero_f(sum))) bad = true;
        }
    return bad;
}

static void compare_bits(const PaletteRecord &got, const float ref[3][4], int iter) {
    for (int r = 0; r < 3; r++)
        for (int l = 0; l < 4; l++)
            CHECK(bitsof(got.row[r][l]) == bitsof(ref[r][l]), "iter %d row %d lane %d: got %08x want %08x", iter, r, l,
                  bitsof(got.row[r][l]), bitsof(ref[r][l]));
}

static void random_cases(uint64_t seed, int iters, int &answered, int &declined, int &midpoints) {
    Rng r{seed};
    for (int it = 0; it < iters; it++) {
        const uint32_t n1 = (uint32_t)(r.next() % 6), n2 = (uint32_t)(r.next() % 4);
        PaletteBind bind[6];
        PaletteMatrix pose[10];
        PaletteRecord out[10];
        for (uint32_t j = 0; j < n1; j++)
            for (auto &row : bind[j].v) for (float &x : row) x = gen(r);
        for (uint32_t j = 0; j < n1 + n2; j++)
            for (auto &vec : pose[j].v) for (float &x : vec) x = gen(r);
        const bool ok = palette_build(bind, pose, n1, n2, out);
        // the blend records against the reference; the transposes exactly
        bool anyBad = false, anyMid = false;
        for (uint32_t j = 0; j < n1; j++) {
            bool mid = false;
            const bool bad = must_decline(bind[j], pose[j], mid);
            anyBad |= bad;
            anyMid |= mid;
        }
        if (ok) {
            CHECK(!anyBad, "iter %d: answered where the predicate declines", it);
            answered++;
            for (uint32_t j = 0; j < n1; j++) {
                float ref[3][4];
                reference(bind[j], pose[j], ref);
                compare_bits(out[j], ref, it);
            }
        } else {
            CHECK(anyBad || anyMid, "iter %d: declined where the predicate allows an answer", it);
            declined++;
            if (!anyBad) midpoints++;
        }
        // the transposes: for j in [n1, n1+n2): record row k lane l = pose[j] vector l, lane k
        if (ok)
            for (uint32_t j = n1; j < n1 + n2; j++)
                for (int k = 0; k < 3; k++)
                    for (int l = 0; l < 4; l++)
                        CHECK(bitsof(out[j].row[k][l]) == bitsof(pose[j].v[l][k]), "iter %d transpose j %u", it, j);
    }
}

static void hand_cases() {
    // a -0 blend: every product is -0, so the sum's +0 addend turns the three first lanes +0; lane 3 is P3 + (-0)
    PaletteBind b{};
    PaletteMatrix p{};
    for (auto &row : b.v) for (float &x : row) x = -0.0f;
    for (int k = 0; k < 4; k++) for (int r = 0; r < 4; r++) p.v[k][r] = 1.0f;
    PaletteRecord out{};
    CHECK(palette_build(&b, &p, 1, 0, &out), "-0 blend answered");
    for (int r = 0; r < 3; r++) {
        for (int l = 0; l < 3; l++) CHECK(bitsof(out.row[r][l]) == 0u, "-0 lane %d row %d: %08x (want +0)", l, r, bitsof(out.row[r][l]));
        CHECK(out.row[r][3] == 1.0f, "lane 3 row %d", r);
    }
    // a NaN in a used input declines; a NaN in an unused lane (pose lane 3 of rows 0..2) does not
    PaletteBind b2{};
    PaletteMatrix p2{};
    for (auto &row : b2.v) for (float &x : row) x = 1.0f;
    for (int k = 0; k < 4; k++) for (int r = 0; r < 4; r++) p2.v[k][r] = 2.0f;
    p2.v[1][1] = std::bit_cast<float>(0x7fc00000u);
    CHECK(!palette_build(&b2, &p2, 1, 0, &out), "NaN in a used pose lane declines");
    p2.v[1][1] = 2.0f;
    p2.v[0][3] = std::bit_cast<float>(0x7fc00000u);
    CHECK(palette_build(&b2, &p2, 1, 0, &out), "NaN in an unused lane answers");
    // a subnormal bind lane declines
    b2.v[2][0] = std::bit_cast<float>(1u);
    CHECK(!palette_build(&b2, &p2, 1, 0, &out), "subnormal bind lane declines");
    // the transpose: out[j].row[k][l] = pose[j].v[l][k], exact, zeros and NaN included
    PaletteMatrix q{};
    for (int k = 0; k < 4; k++) for (int r = 0; r < 4; r++) q.v[k][r] = (float)(10 * k + r) + 0.5f;
    q.v[2][1] = std::bit_cast<float>(0x7fc00001u);
    PaletteRecord tr[2];
    CHECK(palette_build(nullptr, &q, 0, 1, tr), "transpose-only answers");
    for (int k = 0; k < 3; k++)
        for (int l = 0; l < 4; l++) CHECK(bitsof(tr[0].row[k][l]) == bitsof(q.v[l][k]), "transpose %d %d", k, l);
    CHECK(palette_build(nullptr, nullptr, 0, 0, tr), "empty call answers");
    // the C surface agrees with the C++ kernel
    HlB2P33Matrix cq;
    std::memcpy(&cq, &q, sizeof cq);
    HlB2P33Record cr[1];
    CHECK(hl_b2p33_palette(nullptr, &cq, 0, 1, cr) == 1, "C surface answers the transpose");
    CHECK(std::memcmp(cr, tr, sizeof cr[0]) == 0, "C surface record equals the C++ record");
}

int main() {
    hand_cases();
    int answered = 0, declined = 0, midpoints = 0;
    random_cases(0x9e3779b97f4a7c15ull, 200000, answered, declined, midpoints);
    std::printf("palette_blend_test: random answered %d declined %d (of them %d only by the fused midpoint rule)\n", answered, declined, midpoints);
    CHECK(answered > 20000, "too few answered calls to mean anything: %d", answered);
    if (failures) {
        std::printf("palette_blend_test: %d FAILURES\n", failures);
        return 1;
    }
    std::printf("palette_blend_test: all checks pass\n");
    return 0;
}
