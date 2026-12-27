// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the P21 kernel (hl/math/MaskKernels.h) with no game. A fake guest memory image holds a query record, a
// query vector, a table with one object per index, and the bit-3 object. The reference is written in another formulation: it reads
// the image through a peek, computes with fmaf (the single rounding of FMLA), and marks any operand or result it cannot compare
// as bad. An answered call must give the reference's store decision and word, and a bad reference must never be answered.
// Hand cases are worked out from the listing (0x835c1d10, plain path and bit-3 path). Decline codes are checked where the case is
// fixed (occlusion, overlap, a read outside the image, a NaN scalar).
//
// Build and run (game-free):
//   clang++ -std=c++20 -O2 -Wall -Wextra -ffp-contract=off -I engine/native/include engine/native/tests/mask_kernels_test.cpp \
//       engine/native/src/math/MaskKernels.cpp engine/native/src/c/hl_b2p21.cpp -o mask_kernels_test && ./mask_kernels_test
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "hl/c/hl_b2p21.h"
#include "hl/math/Exact.h"
#include "hl/math/MaskKernels.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using namespace hl::math;

#define CHECK(cond)                                                                                      \
    do {                                                                                                 \
        if (!(cond)) {                                                                                   \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);                \
            std::exit(1);                                                                                \
        }                                                                                                \
    } while (0)

namespace {

constexpr uint64_t BASE = 0x1000;
constexpr uint64_t REC = 0x1000, IN = 0x1100, BSTRUCT = 0x1080, TABLE = 0x1200;
constexpr uint64_t OCC = TABLE + 0x818;   // the occlusion object pointer
constexpr uint64_t O0 = 0x2800;           // the bit-3 object (table +0x30)

std::vector<uint8_t> img(0x4000, 0);

uint64_t rs = 0x2545F4914F6CDD1Dull;
uint32_t rnd() {
    rs ^= rs << 13;
    rs ^= rs >> 7;
    rs ^= rs << 17;
    return (uint32_t)(rs >> 11);
}
float frnd(float lo, float hi) { return lo + (hi - lo) * ((float)(rnd() & 0xffffff) / 16777216.0f); }

void put32(uint64_t a, uint32_t v) { std::memcpy(&img[a - BASE], &v, 4); }
void put64(uint64_t a, uint64_t v) { std::memcpy(&img[a - BASE], &v, 8); }
void putf(uint64_t a, float v) { std::memcpy(&img[a - BASE], &v, 4); }
void put8(uint64_t a, uint8_t v) { img[a - BASE] = v; }
uint32_t peek32(uint64_t a) {
    uint32_t v;
    std::memcpy(&v, &img[a - BASE], 4);
    return v;
}
uint64_t peek64(uint64_t a) {
    uint64_t v;
    std::memcpy(&v, &img[a - BASE], 8);
    return v;
}
float peekf(uint64_t a) {
    float f;
    std::memcpy(&f, &img[a - BASE], 4);
    return f;
}
uint8_t peek8(uint64_t a) { return img[a - BASE]; }

int host_read(void *, uint64_t a, void *p, uint64_t n) {
    if (a < BASE || a + n > BASE + img.size()) return 0;
    std::memcpy(p, &img[a - BASE], n);
    return 1;
}

HlB2P21Mem mem() { return HlB2P21Mem{host_read, nullptr}; }

// a random value from the mix a guest query meets: ordinary spreads, ties, zeros, large and small magnitudes, and the rare bad ones
float rvalue() {
    const uint32_t k = rnd() % 100;
    if (k < 60) return frnd(-4.0f, 4.0f);
    if (k < 70) return (float)((int)(rnd() % 7) - 3);
    if (k < 75) return (rnd() & 1) ? 0.0f : -0.0f;
    if (k < 85) return frnd(-1000.0f, 1000.0f);
    if (k < 88) return frnd(1e15f, 1e19f);
    if (k < 90) return frnd(1e-30f, 1e-20f);
    if (k < 92) return (rnd() & 1) ? 1e-40f : -1e-40f;   // subnormal
    if (k < 94) return (rnd() & 1) ? INFINITY : -INFINITY;
    if (k < 96) return NAN;
    return frnd(-0.01f, 0.01f);
}

// the reference's decision for the image: the guest's tests in their order, each float of the path read by peek
struct Ref {
    bool decl = false;     // the reference cannot give the answer (bad operand or result, or the occlusion branch)
    bool store = false;
    uint32_t word = 0;
};

bool ord(float f) { return std::isfinite(f) && (f == 0.0f || std::fabs(f) >= 1.17549435e-38f); }

Ref ref_mask(float s, uint32_t flags) {
    Ref R;
    const uint64_t a = peek64(REC), b = peek64(REC + 8);
    const uint8_t idx = peek8(b + 0x22);
    if ((flags & 0x10u) && peek64(a + 0x818) != 0) {
        R.decl = true;
        return R;
    }
    const uint64_t obj = peek64(a + 8 * (uint64_t)idx + 0x18);
    const float r = peekf(IN + 0xc), p0 = peekf(IN), p1 = peekf(IN + 4), p2 = peekf(IN + 8);
    const uint32_t word = peek32(REC + 0x10);
    const uint8_t f24 = peek8(REC + 0x24);
    R.word = word;
    if (!ord(s) || !ord(r) || !ord(p0) || !ord(p1) || !ord(p2)) {
        R.decl = true;
        return R;
    }
    const float T = peekf(obj + 0x1c8);
    if (!ord(T)) { R.decl = true; return R; }
    bool clearIdx = false;
    const float d1 = T - r;
    if (!ord(d1)) { R.decl = true; return R; }
    if (d1 > -s) {
        clearIdx = true;
    } else {
        // two planes: row k of the object's 8 floats at +0xa8 is floats 4k..4k+3 read as the lanes of ld4 (plane l = floats 4l..4l+3)
        float dist[2];
        for (int l = 0; l < 2; l++) {
            const float f0 = peekf(obj + 0xa8 + 16 * l + 0), f1 = peekf(obj + 0xa8 + 16 * l + 4);
            const float f2 = peekf(obj + 0xa8 + 16 * l + 8), f3 = peekf(obj + 0xa8 + 16 * l + 12);
            float t = f0 * p0;
            t = fmaf(f1, p1, t);
            t = fmaf(f2, p2, t);
            dist[l] = f3 + t;
            if (!ord(dist[l])) { R.decl = true; return R; }
        }
        float mx = -INFINITY;
        for (int l = 0; l < 4; l++) {
            const float g0 = peekf(obj + 8 + 16 * l + 0), g1 = peekf(obj + 8 + 16 * l + 4);
            const float g2 = peekf(obj + 8 + 16 * l + 8), g3 = peekf(obj + 8 + 16 * l + 12);
            float t = g0 * dist[0];
            t = fmaf(g1, dist[1], t);
            t = fmaf(g2, s, t);
            const float v = t - g3;
            if (!ord(v)) { R.decl = true; return R; }
            if (v > mx) mx = v;
        }
        clearIdx = !(mx < r);
    }
    bool clear3 = false;
    if (f24 & 8) {
        const uint64_t o0 = peek64(a + 0x30);
        float W[4];
        for (int l = 0; l < 4; l++) {
            const float q0 = peekf(o0 + 0x108 + 4 * l), q1 = peekf(o0 + 0x108 + 16 + 4 * l);
            const float q2 = peekf(o0 + 0x108 + 32 + 4 * l), q3 = peekf(o0 + 0x108 + 48 + 4 * l);
            float t = q0 * p0;
            t = fmaf(q1, p1, t);
            t = fmaf(q2, p2, t);
            W[l] = q3 + t;
            if (!ord(W[l])) { R.decl = true; return R; }
        }
        const float T0 = peekf(o0 + 0x1c8);
        const float d3 = T0 - r;
        if (!ord(T0) || !ord(d3)) { R.decl = true; return R; }
        if (d3 > -W[2]) {
            clear3 = true;
        } else {
            float mx = -INFINITY;
            for (int l = 0; l < 4; l++) {
                const float g0 = peekf(o0 + 8 + 16 * l + 0), g1 = peekf(o0 + 8 + 16 * l + 4);
                const float g2 = peekf(o0 + 8 + 16 * l + 8), g3 = peekf(o0 + 8 + 16 * l + 12);
                float t = g0 * W[0];
                t = fmaf(g1, W[1], t);
                t = fmaf(g2, W[2], t);
                const float v = t - g3;
                if (!ord(v)) { R.decl = true; return R; }
                if (v > mx) mx = v;
            }
            clear3 = !(mx < r);
        }
    }
    if (clearIdx || clear3) {
        R.store = true;
        if (clearIdx) R.word &= (idx == 0 ? 0xfffffffcu : ~(1u << (idx & 31)));
        if (clear3) R.word &= ~8u;
    }
    return R;
}

// the scene: a record at REC (table, index byte, word, flag byte), the query vector, the table's object pointers and the two objects
void build(uint8_t idx, uint8_t f24, float r, float p0, float p1, float p2) {
    std::fill(img.begin(), img.end(), 0);
    put64(REC, TABLE);
    put64(REC + 8, BSTRUCT);
    put8(BSTRUCT + 0x22, idx);
    put8(REC + 0x24, f24);
    putf(IN, p0);
    putf(IN + 4, p1);
    putf(IN + 8, p2);
    putf(IN + 0xc, r);
    for (uint64_t k = 0; k < 3; k++) put64(TABLE + 8 * k + 0x18, 0x2000 + 0x200 * k);
    put64(TABLE + 0x30, O0);   // the bit-3 object (also the index-3 slot)
    put64(OCC, 0);
}

void fill_obj(uint64_t obj) {
    for (uint64_t off = 8; off < 0x50; off += 4) putf(obj + off, rvalue());
    for (uint64_t off = 0xa8; off < 0xd0; off += 4) putf(obj + off, rvalue());
    for (uint64_t off = 0x108; off < 0x150; off += 4) putf(obj + off, rvalue());
    putf(obj + 0x1c8, rvalue());
}

// the bit-3 path's largest value V for the image (the reference's formulas): the radius at the boundary of the test
float bit3_mx() {
    const float p0 = peekf(IN), p1 = peekf(IN + 4), p2 = peekf(IN + 8);
    float W[4];
    for (int l = 0; l < 4; l++) {
        const float q0 = peekf(O0 + 0x108 + 4 * l), q1 = peekf(O0 + 0x108 + 16 + 4 * l);
        const float q2 = peekf(O0 + 0x108 + 32 + 4 * l), q3 = peekf(O0 + 0x108 + 48 + 4 * l);
        float t = q0 * p0;
        t = fmaf(q1, p1, t);
        t = fmaf(q2, p2, t);
        W[l] = q3 + t;
    }
    float mx = -INFINITY;
    for (int l = 0; l < 4; l++) {
        const float g0 = peekf(O0 + 8 + 16 * l), g1 = peekf(O0 + 8 + 16 * l + 4);
        const float g2 = peekf(O0 + 8 + 16 * l + 8), g3 = peekf(O0 + 8 + 16 * l + 12);
        float t = g0 * W[0];
        t = fmaf(g1, W[1], t);
        t = fmaf(g2, W[2], t);
        const float v = t - g3;
        if (v > mx) mx = v;
    }
    return mx;
}

// the plain path's largest value for the object at obj and the scalar s (the reference's formulas), for the boundary scenes
float plain_mx(uint64_t obj, float s) {
    const float p0 = peekf(IN), p1 = peekf(IN + 4), p2 = peekf(IN + 8);
    float dist[2];
    for (int l = 0; l < 2; l++) {
        const float f0 = peekf(obj + 0xa8 + 16 * l), f1 = peekf(obj + 0xa8 + 16 * l + 4);
        const float f2 = peekf(obj + 0xa8 + 16 * l + 8), f3 = peekf(obj + 0xa8 + 16 * l + 12);
        float t = f0 * p0;
        t = fmaf(f1, p1, t);
        t = fmaf(f2, p2, t);
        dist[l] = f3 + t;
    }
    float mx = -INFINITY;
    for (int l = 0; l < 4; l++) {
        const float g0 = peekf(obj + 8 + 16 * l), g1 = peekf(obj + 8 + 16 * l + 4);
        const float g2 = peekf(obj + 8 + 16 * l + 8), g3 = peekf(obj + 8 + 16 * l + 12);
        float t = g0 * dist[0];
        t = fmaf(g1, dist[1], t);
        t = fmaf(g2, s, t);
        const float v = t - g3;
        if (v > mx) mx = v;
    }
    return mx;
}

// the result of one call against the reference
// stats: [0] answered, [1..4] declines by code, [6] stores
int run_and_compare(float s, uint32_t flags, uint64_t *stats) {
    HlB2P21Out out{};
    const int code = mask_update(mem(), REC, IN, s, flags, out);
    if (code != HL_B2P21_ANSWERED) {
        stats[code]++;
        return code;
    }
    const Ref R = ref_mask(s, flags);
    CHECK(!R.decl);   // the kernel answered where the reference cannot compare: never allowed
    CHECK((bool)out.store == R.store);
    if (out.store) {
        CHECK(out.addr == REC + 0x10);
        CHECK(out.word == R.word);
        stats[6]++;
    }
    stats[0]++;
    return code;
}

void hand_cases() {
    // H1: index 2, the first test clears (T - r = 9 > -1): the bit 2 goes, the word 0xffffffff -> 0xfffffffb
    build(2, 0, 1.0f, 0, 0, 0);
    putf(0x2000 + 0x200 * 2 + 0x1c8, 10.0f);
    HlB2P21Out out{};
    put32(REC + 0x10, 0xffffffffu);
    CHECK(mask_update(mem(), REC, IN, 1.0f, 0, out) == HL_B2P21_ANSWERED);
    CHECK(out.store == 1 && out.word == 0xfffffffbu);

    // H2: index 0: the mask is ~3 (bits 0 and 1 go)
    build(0, 0, 1.0f, 0, 0, 0);
    putf(0x2000 + 0x1c8, 10.0f);
    put32(REC + 0x10, 0xffffffffu);
    CHECK(mask_update(mem(), REC, IN, 1.0f, 0, out) == HL_B2P21_ANSWERED);
    CHECK(out.store == 1 && out.word == 0xfffffffcu);

    // H3: index 1, no clear: planes give dist 3 for both lanes, the rows give G3 = 5 (so v = -5 < r = 1); word stays, no store
    build(1, 0, 1.0f, 0, 0, 0);
    const uint64_t o1 = 0x2000 + 0x200;
    putf(o1 + 0x1c8, -5.0f);   // T - r = -6 is not above -s = -1
    for (int l = 0; l < 2; l++) putf(o1 + 0xa8 + 16 * l + 12, 3.0f);
    for (int l = 0; l < 4; l++) putf(o1 + 8 + 16 * l + 12, 5.0f);
    put32(REC + 0x10, 0xffffffffu);
    CHECK(mask_update(mem(), REC, IN, 1.0f, 0, out) == HL_B2P21_ANSWERED);
    CHECK(out.store == 0);
    // ... and with G3 = -5 the rows give v = 5 >= r: index 1 clears
    for (int l = 0; l < 4; l++) putf(o1 + 8 + 16 * l + 12, -5.0f);
    CHECK(mask_update(mem(), REC, IN, 1.0f, 0, out) == HL_B2P21_ANSWERED);
    CHECK(out.store == 1 && out.word == 0xfffffffdu);

    // H4: bit 3 only (index 0, no first clear): W = row 3 (R3[2] = 1 gives W[2] = 1), T0 - r = -7 is not above -1, the rows give
    // v = 5 >= r: bit 3 goes
    build(0, 8, 1.0f, 0, 0, 0);
    putf(0x2000 + 0x1c8, -5.0f);   // index-0 object: first test -6 > -1 is false, rows at +0xa8 give dist 3 and v below
    for (int l = 0; l < 2; l++) putf(0x2000 + 0xa8 + 16 * l + 12, 3.0f);
    for (int l = 0; l < 4; l++) putf(0x2000 + 8 + 16 * l + 12, 3.0f);   // v = -3 for the index-0 object: no first clear
    for (int l = 0; l < 4; l++) putf(O0 + 0x108 + 48 + 4 * l, (l == 2) ? 1.0f : 0.0f);
    putf(O0 + 0x1c8, -6.0f);
    for (int l = 0; l < 4; l++) putf(O0 + 8 + 16 * l + 12, -5.0f);
    put32(REC + 0x10, 0xffffffffu);
    CHECK(mask_update(mem(), REC, IN, 1.0f, 0, out) == HL_B2P21_ANSWERED);
    CHECK(out.store == 1 && out.word == 0xfffffff7u);

    // H5: an overlap: the bit-3 object's rows begin at the mask word (decline before the store)
    build(0, 8, 1.0f, 0, 0, 0);
    put64(TABLE + 0x30, REC);   // the object's +0x8 span (0x1008..0x1048) holds the word at REC + 0x10
    CHECK(mask_update(mem(), REC, IN, 1.0f, 0, out) == HL_B2P21_OVERLAP);
    CHECK(out.store == 0);

    // H6: the occlusion branch (flags bit 4 with a non-null object at +0x818): declined, nothing written
    build(0, 0, 1.0f, 0, 0, 0);
    put64(OCC, 0x2000);
    put8(0x2000 + 0x6de, 1);   // a mode the walk does not take (its fillers stay translated)
    {   // (the early tests of the occlusion branch may still answer; the mode check comes after them. The occlusion branch is checked against the lifted function by tests/test_mask_oracle.py)
        const int rc = mask_update(mem(), REC, IN, 1.0f, 0x10, out);
        CHECK(rc == HL_B2P21_OCCLUSION || rc == HL_B2P21_ANSWERED);
        if (rc == HL_B2P21_OCCLUSION) CHECK(out.store == 0 && out.store30 == 0);
    }
    put64(OCC, 0);
    CHECK(mask_update(mem(), REC, IN, 1.0f, 0x10, out) == HL_B2P21_ANSWERED);   // a null object: the plain path

    // H7: a NaN scalar declines; a record outside the image declines to a read
    build(0, 0, 1.0f, 0, 0, 0);
    CHECK(mask_update(mem(), REC, IN, NAN, 0, out) == HL_B2P21_VALUE);
    CHECK(mask_update(mem(), 0x10, IN, 1.0f, 0, out) == HL_B2P21_READ);
    CHECK(out.store == 0);
    std::printf("mask hand cases: ok\n");
}

}   // namespace

int main() {
    hand_cases();
    uint64_t stats[8] = {};   // 0 answered, 1 occlusion, 2 read, 3 overlap, 4 value, 6 stores
    int answered = 0;
    for (int it = 0; it < 300000; it++) {
        const uint8_t idx = (uint8_t)(rnd() % 4);
        const uint8_t f24 = (rnd() & 1) ? 8 : 0;
        const uint32_t flags = (rnd() & 1) ? 0x10u : 0u;
        build(idx, f24, rvalue(), rvalue(), rvalue(), rvalue());
        if (rnd() % 10 == 0) put8(REC + 0x24, 8);
        for (int k = 0; k < 3; k++) fill_obj(0x2000 + 0x200 * k);
        fill_obj(O0);
        put32(REC + 0x10, rnd());
        // (the occlusion branch is not drawn here: its reference is the lifted function, tests/test_mask_oracle.py)
        const float s = rvalue();
        if (f24 == 0 && rnd() % 3 == 0) {
            // the plain path's boundary: the first test cannot clear, and the radius is the largest value of the projection
            putf(0x2000 + 0x200 * idx + 0x1c8, -1e4f);
            const float mx = plain_mx(0x2000 + 0x200 * idx, s);
            if (std::isfinite(mx)) putf(IN + 0xc, mx);
        }
        if (f24 == 8 && rnd() % 3 == 0) {
            // a boundary scene: the bit-3 object's first test cannot clear (T far below the radius), and the radius is the largest
            // value itself, so the one comparison of that path lies exactly on its rounding
            putf(O0 + 0x1c8, -1e4f);
            putf(0x2000 + 0x200 * idx + 0x1c8, -1e4f);
            const float mx = bit3_mx();
            if (std::isfinite(mx)) putf(IN + 0xc, mx);
        }
        run_and_compare(s, flags, stats);
    }
    answered = (int)stats[0];   // one line of counts; every answered call matched the reference
    std::printf("mask: %d answered (%llu with a store), %llu occlusion, %llu read, %llu overlap, %llu value (reference agrees on all)\n",
                answered, (unsigned long long)stats[6], (unsigned long long)stats[1], (unsigned long long)stats[2],
                (unsigned long long)stats[3], (unsigned long long)stats[4]);
    CHECK(answered > 50000);
    CHECK(stats[6] > 5000);
    std::printf("mask_kernels_test: all checks passed\n");
    return 0;
}
