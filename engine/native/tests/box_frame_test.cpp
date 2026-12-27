// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the P09 box frame kernel (hl/math/BoxFrame.h) with no game. The reference below is a second writing of the
// same formulas, in a different arithmetic route: plain binary32 operations with std::fma (one rounding), no Guard, no binary64
// detour; it declines on any operand or intermediate that is not zero or a normal above the smallest normal, the same region the
// kernel accepts. Rules tested:
//   - a kernel answer must equal the reference's bits (the four faces' normals and offsets, the eight corners), signed zeros included;
//   - a reference decline must be a kernel decline (the kernel may also decline where the reference answers: it is then exact-only);
//   - mutants of the reference (a changed association in the length or the dot product, the mode coefficients swapped, the epsilon
//     compare made strict) must each be caught by the comparison, or by the threshold probe for the epsilon.
// The replay check of the translated function (host/hl_b2p09.c) is the proof against the guest; the interpreter oracle used while
// writing the kernel is not part of the repository.
//
// Build and run (game-free):
//   clang++ -std=c++20 -O2 -Wall -Wextra -ffp-contract=off -I engine/native/include engine/native/tests/box_frame_test.cpp \
//       engine/native/src/math/BoxFrame.cpp engine/native/src/c/hl_b2p09.cpp -o box_frame_test && ./box_frame_test
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#include "hl/c/hl_b2p09.h"
#include "hl/math/BoxFrame.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace {

uint64_t rs = 0x9e3779b97f4a7c15ull;
uint32_t rnd32() {
    rs ^= rs << 13;
    rs ^= rs >> 7;
    rs ^= rs << 17;
    return (uint32_t)(rs >> 11);
}
float rnd_unit() { return (float)(rnd32() & 0xffffff) / 16777216.0f * 2.0f - 1.0f; }  // [-1, 1)

uint32_t fbits(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

// the reference's own decline rule: zero or a normal above the smallest normal (the same region as the kernel's Guard accepts)
bool good(float x) {
    const float a = std::fabs(x);
    return a == 0.0f || (std::isfinite(a) && a >= 1.17549435e-38f);
}

// the guest's epsilon, bit for bit (0x29cccccd)
float eps_value() {
    const uint32_t b = 0x29cccccdu;
    float f;
    std::memcpy(&f, &b, 4);
    return f;
}

// mutants: 0 none; 1 length: y squared last (association changed); 2 dot: the x product fused last; 3 mode: the m-coefficient is k;
// 4 epsilon compare strict
int g_mutant = 0;

struct Result {
    bool ok;
    float out[40];
};

bool ref_normal(const float c[3], float n[3]) {
    const float cx = c[0], cy = c[1], cz = c[2];
    // std::fma(a, b, c) is a*b + c with one rounding: the guest's order is y*y, then + x*x, then + z*z
    float l2;
    if (g_mutant == 1) {
        l2 = std::fma(cz, cz, std::fma(cy, cy, cx * cx));  // mutant: the first square is x's, not y's
    } else {
        l2 = std::fma(cz, cz, std::fma(cx, cx, cy * cy));
    }
    if (!good(l2) && l2 != 0.0f) return false;
    const float ln = std::sqrt(l2);
    const float eps = eps_value();
    const bool skip = g_mutant == 4 ? (ln < eps) : (ln <= eps);
    if (skip) {
        n[0] = n[1] = n[2] = 0.0f;
        return true;
    }
    if (!good(ln)) return false;
    const float inv = 1.0f / ln;
    if (!good(inv)) return false;
    n[0] = cx * inv;
    n[1] = cy * inv;
    n[2] = cz * inv;
    return true;
}

// the cross product (the guest's sign and fusing: each component is a fused sum of a product and its negated partner)
void ref_cross(const float a[3], const float b[3], float c[3]) {
    c[0] = std::fma(a[1], b[2], -(b[1] * a[2]));
    c[1] = std::fma(a[2], b[0], -(b[2] * a[0]));
    c[2] = std::fma(a[0], b[1], -(b[0] * a[1]));
}

float ref_dot(const float p[3], const float n[3]) {
    if (g_mutant == 2) return std::fma(p[2], n[2], std::fma(p[1], n[1], p[0] * n[0]));  // mutant: the first product is x's
    return std::fma(p[2], n[2], std::fma(p[0], n[0], p[1] * n[1]));
}

// a row's value: the third component coefficient coef, the sign pattern t
bool ref_row(const float* p, int t, float coef, float& v) {
    float a;
    if (t == 1) a = (-p[1]) - p[0];
    else if (t == 2) a = p[1] - p[0];
    else if (t == 3) a = p[0] + p[1];
    else a = p[0] - p[1];
    if (!good(a) && a != 0.0f) return false;
    const float fused = std::fma(p[2], coef, a);
    if (!good(fused) && fused != 0.0f) return false;
    v = p[3] + fused;
    return good(v) || v == 0.0f;
}

bool ref_project(const float* P, int t, float coef, float q[3]) {
    float X, Y, Z, W;
    if (!ref_row(P + 0, t, coef, X) || !ref_row(P + 4, t, coef, Y) || !ref_row(P + 8, t, coef, Z) || !ref_row(P + 12, t, coef, W))
        return false;
    if (W == 0.0f) return false;
    const float inv = 1.0f / W;
    if (!good(inv)) return false;
    q[0] = X * inv;
    q[1] = Y * inv;
    q[2] = Z * inv;
    return good(q[0]) || q[0] == 0.0f;
}

Result ref_box_frame(const float* in, uint32_t mode) {
    Result r{false, {}};
    for (int i = 0; i < 16; i++)
        if (!good(in[i]) && in[i] != 0.0f) return r;
    const float m = mode == 0 ? -1.0f : 0.0f;
    float k = mode >= 2 ? 0.0f : 1.0f;
    float mm = g_mutant == 3 ? k : m;  // mutant 3: the mode-0 coefficient taken from k
    float P[8][3];
    const int tp[8] = {1, 2, 3, 4, 1, 2, 3, 4};
    for (int c = 0; c < 8; c++)
        if (!ref_project(in, tp[c], c < 4 ? mm : k, P[c])) return r;
    const float *A = P[0], *B = P[1], *C = P[2], *D = P[3], *E = P[4], *F = P[5], *G = P[6], *H = P[7];
    auto diff = [](const float* a, const float* b, float* d) {
        for (int i = 0; i < 3; i++) d[i] = a[i] - b[i];
    };
    float u[3], v[3], c3[3], nn[3], dd;
    // face 1: cross(A - E, B - E)
    diff(A, E, u);
    diff(B, E, v);
    ref_cross(u, v, c3);
    if (!ref_normal(c3, nn)) return r;
    for (int i = 0; i < 3; i++) r.out[i] = nn[i];
    dd = ref_dot(A, nn);
    r.out[3] = dd;
    // face 2: cross(C - G, D - G)
    diff(C, G, u);
    diff(D, G, v);
    ref_cross(u, v, c3);
    if (!ref_normal(c3, nn)) return r;
    for (int i = 0; i < 3; i++) r.out[4 + i] = nn[i];
    r.out[7] = ref_dot(C, nn);
    // face 3: cross(B - F, C - F)
    diff(B, F, u);
    diff(C, F, v);
    ref_cross(u, v, c3);
    if (!ref_normal(c3, nn)) return r;
    for (int i = 0; i < 3; i++) r.out[8 + i] = nn[i];
    r.out[11] = ref_dot(B, nn);
    // face 4: cross(D - H, A - H)
    diff(D, H, u);
    diff(A, H, v);
    ref_cross(u, v, c3);
    if (!ref_normal(c3, nn)) return r;
    for (int i = 0; i < 3; i++) r.out[12 + i] = nn[i];
    r.out[15] = ref_dot(D, nn);
    for (int c = 0; c < 8; c++)
        for (int i = 0; i < 3; i++) r.out[16 + 3 * c + i] = P[c][i];
    r.ok = true;
    return r;
}

// the C entry point (hl_b2p09.h) and the C++ kernel must agree; the test checks the C++ kernel and the C entry point on a few
int kernel_answer(const float* in, uint32_t mode, float* out) {
    float buf[40];
    for (int i = 0; i < 40; i++) buf[i] = -7777.0f;
    const int r = hl::math::box_frame(in, mode, buf);
    if (r == hl::math::kBoxFrameAnswered) {
        std::memcpy(out, buf, sizeof buf);
        return 1;
    }
    return 0;
}

#define CHECK(cond)                                                                 \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            std::exit(1);                                                           \
        }                                                                           \
    } while (0)

struct Counts {
    long cases = 0, answered = 0, declined = 0, ref_declined_kernel_answered = 0, mismatches = 0, kernel_declined_ref_ok = 0;
};

// one case: returns 1 on a mismatch of the rule above
void check_case(const float* in, uint32_t mode, Counts& cnt) {
    cnt.cases++;
    float out[40];
    const int kans = kernel_answer(in, mode, out);
    const Result ref = ref_box_frame(in, mode);
    if (!ref.ok) {
        if (kans) cnt.ref_declined_kernel_answered++;
        cnt.declined++;
        return;
    }
    if (!kans) {
        cnt.kernel_declined_ref_ok++;
        return;
    }
    cnt.answered++;
    for (int i = 0; i < 40; i++)
        if (fbits(out[i]) != fbits(ref.out[i])) {
            cnt.mismatches++;
            return;
        }
}

float rnd_special(int pick) {
    static const float v[] = {0.0f, -0.0f, 1.0f, -1.0f, 0.5f, -0.5f, 2.0f, -2.0f, 3.0f, 1e-3f, -1e-3f, 1e3f, 7.25f, 0.125f};
    return v[pick % (sizeof v / sizeof v[0])];
}

void gen_case(int kind, float* in) {
    if (kind == 0) {
        for (int i = 0; i < 16; i++) in[i] = 3.0f * rnd_unit();
    } else if (kind == 1) {
        for (int i = 0; i < 16; i++) in[i] = (rnd32() & 1) ? rnd_special((int)(rnd32() % 14)) : 2.0f * rnd_unit();
    } else if (kind == 2) {
        float base[4];
        for (int i = 0; i < 4; i++) base[i] = 2.0f * rnd_unit();
        for (int r = 0; r < 4; r++)
            for (int i = 0; i < 4; i++) in[4 * r + i] = (rnd32() & 1) ? base[i] : 2.0f * rnd_unit();
    } else {
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++) in[4 * r + c] = (c == r ? 1.0f : 0.0f) + 1e-6f * rnd_unit();
    }
}

const uint32_t kModes[] = {0, 1, 2, 3, 7, 0xffffffffu};

}  // namespace

int main() {
    // hand cases ------------------------------------------------------------------------------------------------------------------
    {
        Counts cnt;
        // a box of unit corners (rows: (x,y,z,w) homogeneous with w = 1): every mode
        float unit[16];
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++) unit[4 * r + c] = c == 3 ? 1.0f : (c == r ? 1.0f : 0.0f);
        for (uint32_t md : kModes) check_case(unit, md, cnt);
        // all zero: W = 0 in every weighting -> both decline
        float zero[16] = {};
        for (uint32_t md : kModes) check_case(zero, md, cnt);
        // a NaN and a subnormal operand: decline
        float nanin[16] = {};
        nanin[5] = std::nanf("");
        float subin[16] = {};
        subin[9] = 1e-40f;
        for (uint32_t md : kModes) {
            check_case(nanin, md, cnt);
            check_case(subin, md, cnt);
        }
        // huge operands: the sums and products overflow to infinity; both decline, the kernel must not answer
        float huge[16];
        for (int i = 0; i < 16; i++) huge[i] = (i % 3 == 0) ? 3e38f : -2e38f;
        for (uint32_t md : kModes) check_case(huge, md, cnt);
        {
            float out[40];
            CHECK(!kernel_answer(huge, 1, out));
            CHECK(!kernel_answer(huge, 0, out));
        }
        // mode >= 2 with negative coordinates: the plane distances can be -0 (the zero-normal products keep their sign)
        float neg[16];
        for (int i = 0; i < 16; i++) neg[i] = -1.0f - 0.25f * (float)i;
        neg[3] = 1.0f;
        neg[7] = 1.0f;
        neg[11] = 1.0f;
        neg[15] = 1.0f;
        for (uint32_t md : {2u, 3u, 0xffffffffu}) check_case(neg, md, cnt);
        // a grid of small integers (exact sums and products)
        for (int s = 0; s < 64; s++) {
            float g[16];
            for (int i = 0; i < 16; i++) g[i] = (float)((int)((s * 7 + i * 13) % 9) - 4);
            for (uint32_t md : kModes) check_case(g, md, cnt);
        }
        std::printf("hand cases: %ld, answered %ld, declined %ld, kernel declined where the reference answers %ld, mismatches %ld\n",
                    cnt.cases, cnt.answered, cnt.declined, cnt.kernel_declined_ref_ok, cnt.mismatches);
        CHECK(cnt.mismatches == 0);
        CHECK(cnt.ref_declined_kernel_answered == 0);
    }
    // random cases, four kinds -------------------------------------------------------------------------------------------------------
    {
        Counts cnt;
        for (int kind = 0; kind < 4; kind++)
            for (int t = 0; t < 6000; t++) {
                float in[16];
                gen_case(kind, in);
                check_case(in, kModes[rnd32() % 6], cnt);
            }
        std::printf("random cases: %ld, answered %ld, declined %ld (reference %ld, kernel-only %ld), mismatches %ld, reference answered "
                    "but kernel declined %ld, kernel answered where reference declined %ld\n",
                    cnt.cases, cnt.answered, cnt.declined, cnt.declined - cnt.ref_declined_kernel_answered, cnt.kernel_declined_ref_ok,
                    cnt.mismatches, cnt.kernel_declined_ref_ok, cnt.ref_declined_kernel_answered);
        CHECK(cnt.mismatches == 0);
        CHECK(cnt.ref_declined_kernel_answered == 0);
        CHECK(cnt.answered > 10000);
    }
    // the C entry point agrees with the C++ kernel --------------------------------------------------------------------------------
    {
        float in[16];
        for (int i = 0; i < 16; i++) in[i] = 0.5f + 0.25f * (float)i;
        float a[40], b[40];
        const int ra = kernel_answer(in, 1, a);
        const int rb = hl_b2p09_box_frame(in, 1, b) == 0;
        CHECK(ra == rb);
        if (ra) CHECK(std::memcmp(a, b, sizeof a) == 0);
    }
    // mutants: each must be caught ------------------------------------------------------------------------------------------------------
    {
        const int mutants[] = {1, 2, 3};
        for (int mu : mutants) {
            g_mutant = mu;
            Counts cnt;
            for (int kind = 0; kind < 4; kind++)
                for (int t = 0; t < 1500; t++) {
                    float in[16];
                    gen_case(kind, in);
                    check_case(in, kModes[rnd32() % 6], cnt);
                }
            g_mutant = 0;
            std::printf("mutant %d: %ld mismatches caught (of %ld answered)\n", mu, cnt.mismatches, cnt.answered);
            CHECK(cnt.mismatches > 0);
        }
        // the epsilon: a cross of length exactly the epsilon (the square root of its rounded square) is not normalised; the strict
        // mutant normalises it. A probe of the reference's normaliser: (eps, 0, 0).
        const float eps = eps_value();
        float c[3] = {eps, 0.0f, 0.0f}, n[3];
        g_mutant = 0;
        CHECK(ref_normal(c, n) && n[0] == 0.0f && n[1] == 0.0f && n[2] == 0.0f);
        g_mutant = 4;
        const bool strict_normalises = ref_normal(c, n) && n[0] != 0.0f;
        g_mutant = 0;
        std::printf("mutant 4 (epsilon strict): %s\n", strict_normalises ? "caught by the threshold probe" : "NOT caught");
        CHECK(strict_normalises);
    }
    std::printf("box_frame_test: PASS\n");
    return 0;
}
