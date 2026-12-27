// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the P31 curve kernel (hl/math/CurveKernels.h) and its C surface (hl/c/hl_b2p31.h) with no game. Checks:
// the interior of the Hermite segment against a reference built on std::fmaf (a fused multiply-add route independent of Guard::fma),
// at random keys with random dequantisation; the endpoints (t = 0 gives p_i exactly, t = 1 gives p_j within rounding) and the slopes;
// a hand-computed segment; the armed call against the general call that stored the coefficients (bit for bit); the 16-bit and 8-bit
// entry layouts through the C surface (the decode); the last entry (answered with a NaN key); the declines. The replay check of the
// translated functions (host/hl_b2p31.c) is the proof against the guest.
//
// Build and run (game-free; on Windows with clang the link needs /NODEFAULTLIB:oldnames.lib):
//   clang++ -std=c++20 -O2 -Wall -Wextra -ffp-contract=off -I engine/native/include engine/native/tests/curve_kernels_test.cpp \
//       engine/native/src/math/CurveKernels.cpp engine/native/src/math/BoneRows.cpp engine/native/src/c/hl_b2p31.cpp -o curve_kernels_test && ./curve_kernels_test
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>

#include "hl/c/hl_b2p31.h"
#include "hl/math/CurveKernels.h"
#include "hl/math/Exact.h"

using namespace hl::math;

static int failures = 0;
static int checks = 0;

#define CHECK(cond, ...)                                  \
    do {                                                  \
        checks++;                                         \
        if (!(cond)) {                                    \
            failures++;                                   \
            std::printf("FAIL %s:%d: ", __FILE__, __LINE__); \
            std::printf(__VA_ARGS__);                     \
            std::printf("\n");                            \
        }                                                 \
    } while (0)

static uint32_t BITS(float f) { return std::bit_cast<uint32_t>(f); }

// a call on a segment (index in range, not armed): the record and table values, the entries (u, v) of index and index + 1
struct Seg {
    float key, lo, hi, a, b, c0, c1;
    int32_t index;
    uint32_t n, ui, vi, uj, vj;
};

static CurveInput to_input(const Seg& s) {
    CurveInput in;
    in.key = s.key;
    in.cursor.lo = s.lo;
    in.cursor.hi = s.hi;
    in.cursor.index = s.index;
    in.cursor.armed = 0;
    in.table = {s.a, s.b, s.c0, s.c1, s.n};
    in.u_i = s.ui;
    in.v_i = s.vi;
    in.u_j = s.uj;
    in.v_j = s.vj;
    return in;
}

// the reference: the same Hermite segment, computed with std::fmaf (one rounding per fused operation, correctly rounded)
struct Ref {
    float D, C, B, A, span;
};
static Ref ref_coefficients(const Seg& s) {
    const float ti = std::fmaf((float)s.ui, s.a, s.b), tj = std::fmaf((float)s.uj, s.a, s.b);   // keyframe values
    const float mi = std::fmaf((float)s.vi, s.c0, s.c1), mj = std::fmaf((float)s.vj, s.c0, s.c1); // tangents
    const float span = s.hi - s.lo;
    const float dt = tj - ti;
    Ref r;
    r.span = span;
    r.D = ti;
    r.C = span * mi;
    r.B = std::fmaf(dt, 3.0f, -(span * std::fmaf(mi, 2.0f, mj)));
    r.A = std::fmaf(dt, -2.0f, span * (mi + mj));
    return r;
}
static float ref_answer(const Seg& s) {
    const Ref r = ref_coefficients(s);
    const float t = (s.key - s.lo) / r.span;
    const float p = std::fmaf(r.A, t, r.B);
    const float q = t * p;
    const float rr = std::fmaf(r.C, t, r.D);
    return std::fmaf(q, t, rr);
}

static void test_hand_segment() {
    // a = 1, b = 0, c0 = 1, c1 = 0: keyframe values are the raw u values, tangents the raw v values. Segment [0, 4] in values with
    // tangents 2 and 2 over span 1: A = 4 - 8 = -4, B = 12 - 6 = 6, C = 2, D = 0; answer = -4 t^3 + 6 t^2 + 2 t
    CurveOutput o;
    CHECK(curve_eval(to_input({0.5f, 0.0f, 1.0f, 1, 0, 1, 0, 0, 3, 0, 2, 4, 2}), o) == 1 && o.stores, "hand segment: answered, stores");
    CHECK(o.coef[0] == 0.0f && o.coef[1] == 2.0f && o.coef[2] == 6.0f && o.coef[3] == -4.0f,
          "hand segment: coefficients D C B A = %g %g %g %g", o.coef[0], o.coef[1], o.coef[2], o.coef[3]);
    CHECK(o.result == 2.0f, "hand segment: t = 0.5 gives 2 (got %g)", o.result);
    CurveOutput p;
    CHECK(curve_eval(to_input({0.25f, 0.0f, 1.0f, 1, 0, 1, 0, 0, 3, 0, 2, 4, 2}), p) == 1 && p.result == 0.8125f,
          "hand segment: t = 0.25 gives 0.8125 (got %g)", p.result);
}

static void test_reference(uint32_t seed) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> fr(-4.0f, 4.0f), fs(0.25f, 4.0f), fa(0.001f, 0.2f);
    std::uniform_int_distribution<uint32_t> iu(0, 65535);
    int answered = 0, total = 0;
    for (int it = 0; it < 4000; it++) {
        Seg s;
        s.lo = fr(rng);
        s.hi = s.lo + fs(rng);
        s.a = fa(rng);
        s.b = fr(rng);
        s.c0 = fa(rng) * 0.5f;
        s.c1 = fr(rng);
        s.n = 8;
        s.index = (int32_t)(iu(rng) % 7);
        s.ui = iu(rng);
        s.uj = iu(rng);
        s.vi = iu(rng);
        s.vj = iu(rng);
        s.key = s.lo + (s.hi - s.lo) * (0.05f + 0.9f * (float)(iu(rng) % 1000) / 1000.0f);   // interior keys
        total++;
        CurveOutput o;
        if (!curve_eval(to_input(s), o)) continue;   // a Guard decline: rare, counted below
        answered++;
        const float want = ref_answer(s);
        CHECK(BITS(o.result) == BITS(want), "seed %u it %d: interior %.9g, fmaf reference %.9g", seed, it, o.result, want);
        const Ref r = ref_coefficients(s);
        CHECK(BITS(o.coef[0]) == BITS(r.D) && BITS(o.coef[1]) == BITS(r.C) && BITS(o.coef[2]) == BITS(r.B) && BITS(o.coef[3]) == BITS(r.A),
              "seed %u it %d: coefficients differ from the fmaf reference", seed, it);
    }
    CHECK(answered > total * 9 / 10, "seed %u: most interior segments answered (%d of %d)", seed, answered, total);
}

static void test_endpoints(uint32_t seed) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> fr(-4.0f, 4.0f), fs(0.5f, 3.0f), fa(0.01f, 0.5f);
    std::uniform_int_distribution<uint32_t> iu(0, 65535);
    for (int it = 0; it < 2000; it++) {
        Seg s;
        s.lo = fr(rng);
        s.hi = s.lo + fs(rng);
        s.a = fa(rng);
        s.b = fr(rng);
        s.c0 = fa(rng);
        s.c1 = fr(rng);
        s.n = 8;
        s.index = (int32_t)(iu(rng) % 7);
        s.ui = iu(rng) & 0x3fff;
        s.uj = s.ui + 1 + (iu(rng) & 0x3ff);
        s.vi = iu(rng);
        s.vj = iu(rng);
        CurveOutput o;
        if (!curve_eval(to_input(s), o)) continue;
        Seg z = s;
        z.key = s.lo;
        CurveOutput zo;
        CHECK(curve_eval(to_input(z), zo) == 1 && BITS(zo.result) == BITS(o.coef[0]), "seed %u it %d: t = 0 gives p_i exactly", seed, it);
        Seg w = s;
        w.key = s.hi;
        CurveOutput wo;
        curve_eval(to_input(w), wo);
        // t = 1 is (hi - lo) / span rounded, and the polynomial's terms cancel: the bound carries the tangents' size
        const double pj = (double)s.b + (double)s.uj * (double)s.a;
        const double mi = (double)s.c1 + (double)s.vi * (double)s.c0;
        const double mj = (double)s.c1 + (double)s.vj * (double)s.c0;
        const double span = (double)s.hi - (double)s.lo;
        const double tol = 1e-5 * (1.0 + std::fabs(pj) + 4.0 * span * (std::fabs(mi) + std::fabs(mj)));
        CHECK(std::fabs((double)wo.result - pj) <= tol, "seed %u it %d: t = 1 gives p_j (%.9g vs %.9g)", seed, it, wo.result, pj);
    }
}

static void test_armed_matches_general(uint32_t seed) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> fr(-4.0f, 4.0f);
    for (int it = 0; it < 2000; it++) {
        Seg s;
        s.lo = fr(rng);
        s.hi = s.lo + 1.0f + std::fabs(fr(rng));
        s.a = 0.05f;
        s.b = fr(rng);
        s.c0 = 0.02f;
        s.c1 = fr(rng);
        s.n = 6;
        s.index = 2;
        s.ui = 100;
        s.uj = 150;
        s.vi = 7;
        s.vj = 9;
        s.key = s.lo + 0.4f * (s.hi - s.lo);
        CurveOutput g;
        if (!curve_eval(to_input(s), g)) continue;
        CurveInput arm = to_input(s);
        arm.cursor.armed = 1;
        for (int k = 0; k < 4; k++) arm.cursor.coef[k] = g.coef[k];
        CurveOutput ao;
        CHECK(curve_eval(arm, ao) == 1 && BITS(ao.result) == BITS(g.result) && !ao.stores, "seed %u it %d: armed equals general", seed, it);
    }
}

static void test_surface() {
    // the same logical entries in both layouts through the C surface: the decode must give the kernel's answer on the same values
    const float a = 0.5f, b = 1.0f, c0 = 0.25f, c1 = -0.5f;
    const uint32_t ui = 0x34, vi = 0x42, uj = 0xF0, vj = 0x07;   // fit in 8 bits, so both layouts hold them
    Seg s{0.4f, 0.0f, 1.0f, a, b, c0, c1, 2, 6, ui, vi, uj, vj};
    CurveOutput direct;
    CHECK(curve_eval(to_input(s), direct) == 1, "surface: direct answered");

    uint8_t wide_bytes[8] = {(uint8_t)ui, (uint8_t)(ui >> 8), (uint8_t)vi, (uint8_t)(vi >> 8), (uint8_t)uj, (uint8_t)(uj >> 8), (uint8_t)vj,
                             (uint8_t)(vj >> 8)};
    uint8_t narrow_bytes[4] = {(uint8_t)ui, (uint8_t)vi, (uint8_t)uj, (uint8_t)vj};
    for (int wide = 0; wide <= 1; wide++) {
        HlB2P31In in;
        std::memset(&in, 0, sizeof in);
        in.key = s.key;
        in.lo = s.lo;
        in.hi = s.hi;
        in.index = s.index;
        in.armed = 0;
        in.a = a;
        in.b = b;
        in.c0 = c0;
        in.c1 = c1;
        in.n = s.n;
        in.wide = wide;
        in.entries = wide ? wide_bytes : narrow_bytes;
        HlB2P31Out out;
        CHECK(hl_b2p31_curve(&in, &out) == 1, "surface %s: answered", wide ? "16-bit" : "8-bit");
        CHECK(BITS(out.result) == BITS(direct.result) && out.stores == 1, "surface %s: decode gives the kernel's answer (%.9g vs %.9g)",
              wide ? "16-bit" : "8-bit", out.result, direct.result);
        in.entries = NULL;
        CHECK(hl_b2p31_curve(&in, &out) == 0, "surface %s: missing entry bytes declines", wide ? "16-bit" : "8-bit");
    }
    // a 16-bit value above 255 must not be read as an 8-bit one: the wide decode of 0x1234 is the kernel's answer for 0x1234
    uint8_t big[8] = {0x34, 0x12, 0x42, 0x00, 0xF0, 0x00, 0x07, 0x00};
    Seg t = s;
    t.ui = 0x1234;
    CurveOutput bo;
    CHECK(curve_eval(to_input(t), bo) == 1, "surface: 16-bit value direct");
    HlB2P31In in;
    std::memset(&in, 0, sizeof in);
    in.key = s.key;
    in.lo = s.lo;
    in.hi = s.hi;
    in.index = 2;
    in.a = a;
    in.b = b;
    in.c0 = c0;
    in.c1 = c1;
    in.n = 6;
    in.wide = 1;
    in.entries = big;
    HlB2P31Out out;
    CHECK(hl_b2p31_curve(&in, &out) == 1 && BITS(out.result) == BITS(bo.result), "surface: 16-bit decode of 0x1234");
}

static void test_last_entry() {
    CurveOutput o;
    // the guest returns the last entry's value before it reads the key, the span or the header: any key answers, nothing is stored
    Seg s{std::nanf(""), 1.0f, 2.0f, 2.0f, 1.0f, 0.5f, 0.25f, 4, 5, 3, 7, 0, 0};
    CHECK(curve_eval(to_input(s), o) == 1 && !o.stores && BITS(o.result) == BITS(2.0f * 3.0f + 1.0f), "last entry: value (%.9g), NaN key ignored",
          o.result);
}

static void test_declines() {
    CurveOutput o;
    const Seg base{0.5f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0, 3, 0, 2, 4, 2};
    CHECK(curve_eval(to_input(base), o) == 1, "baseline answered");
    Seg s = base;
    s.key = std::nanf("");
    CHECK(curve_eval(to_input(s), o) == 0, "NaN key on a segment declines");
    s = base;
    s.hi = s.lo;
    CHECK(curve_eval(to_input(s), o) == 0, "empty interval declines");
    s = base;
    s.index = -1;
    CHECK(curve_eval(to_input(s), o) == 0, "index below zero declines");
    s = base;
    s.n = 3;
    s.index = 3;
    CHECK(curve_eval(to_input(s), o) == 0, "index past the table declines");
    s = base;
    s.n = 0;
    CHECK(curve_eval(to_input(s), o) == 0, "empty table declines");
    s = base;
    s.a = 1.0e-42f;
    CHECK(curve_eval(to_input(s), o) == 0, "subnormal scale declines");
    s = base;
    s.lo = std::numeric_limits<float>::infinity();
    CHECK(curve_eval(to_input(s), o) == 0, "infinite lo declines");
    CurveOutput g;
    curve_eval(to_input(base), g);
    CurveInput arm = to_input(base);
    arm.cursor.armed = 1;
    for (int k = 0; k < 4; k++) arm.cursor.coef[k] = g.coef[k];
    CHECK(curve_eval(arm, o) == 1 && o.result == 2.0f, "armed baseline");
    arm.cursor.coef[3] = std::nanf("");
    CHECK(curve_eval(arm, o) == 0, "armed with a NaN coefficient declines");
    arm = to_input(base);
    arm.cursor.armed = 1;
    for (int k = 0; k < 4; k++) arm.cursor.coef[k] = g.coef[k];
    arm.key = 1.0e-40f;
    CHECK(curve_eval(arm, o) == 0, "armed with a subnormal key declines");
}

int main() {
    test_hand_segment();
    for (uint32_t s = 1; s <= 4; s++) test_reference(s);
    for (uint32_t s = 1; s <= 4; s++) test_endpoints(s);
    for (uint32_t s = 1; s <= 2; s++) test_armed_matches_general(s);
    test_surface();
    test_last_entry();
    test_declines();
    std::printf("curve kernels: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
