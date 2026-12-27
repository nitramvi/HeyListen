// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the run iterator (hl/math/BoxRuns.h, 0x800a8120) with no game. A fake guest memory image; a brute-force
// reference that tests every box as a predicate (the box test, then each plane) and walks the list the way the guest's stores read,
// compared with the kernel on every call it answers. Plus the declines (a NaN lane in a compare, a subnormal, a cursor read that falls
// on the cursor) and the early outs. Mutation checks are run by hand (docs/native-engine/b2-p31.md).
//
// Build and run (game-free):
//   clang++ -std=c++20 -O2 -Wall -Wextra -ffp-contract=off -I engine/native/include engine/native/tests/box_runs_test.cpp \
//       engine/native/src/math/BoxRuns.cpp engine/native/src/math/BoneRows.cpp -o box_runs_test && ./box_runs_test
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

#include "hl/math/BoxRuns.h"

using namespace hl::math;

static int failures = 0, checks = 0;
#define CHECK(cond, ...)                                    \
    do {                                                    \
        checks++;                                           \
        if (!(cond)) {                                      \
            failures++;                                     \
            std::printf("FAIL %s:%d: ", __FILE__, __LINE__); \
            std::printf(__VA_ARGS__);                       \
            std::printf("\n");                              \
        }                                                   \
    } while (0)

static const uint64_t kP = 0x1000, kRecs = 0x2000, kCtx = 0x800, kBoxes = 0x4000, kCur = 0x900, kQb = 0xa00, kSize = 0x10000;

static int read_image(void* ctx, uint64_t a, void* p, uint64_t n) {
    const std::vector<uint8_t>* im = static_cast<const std::vector<uint8_t>*>(ctx);
    if (a + n > kSize || a + n < a) return 0;
    std::memcpy(p, im->data() + a, n);
    return 1;
}

static void put32(std::vector<uint8_t>& im, uint64_t a, uint32_t v) { std::memcpy(&im[a], &v, 4); }
static void put64(std::vector<uint8_t>& im, uint64_t a, uint64_t v) { std::memcpy(&im[a], &v, 8); }
static void putf(std::vector<uint8_t>& im, uint64_t a, float v) { std::memcpy(&im[a], &v, 4); }
static float getf(const std::vector<uint8_t>& im, uint64_t a) {
    float v;
    std::memcpy(&v, &im[a], 4);
    return v;
}
static uint32_t get32(const std::vector<uint8_t>& im, uint64_t a) {
    uint32_t v;
    std::memcpy(&v, &im[a], 4);
    return v;
}

// the brute-force model: the predicate of one box (no kernel code shared), plain float arithmetic (ordinary operands)
static bool visible_ref(const std::vector<uint8_t>& im, uint64_t box, uint64_t qb) {
    const uint32_t flag = get32(im, qb + 0xe4), pc = get32(im, qb + 0xe0);
    if (flag != 0) {
        for (int l = 0; l < 4; l++)
            if (getf(im, qb + 4 * l) > getf(im, box + 16 + 4 * l)) return false;   // Q0 > B1 in some lane
        for (int l = 0; l < 4; l++)
            if (getf(im, box + 4 * l) > getf(im, qb + 16 + 4 * l)) return false;   // B0 > Q1 in some lane
    }
    for (uint32_t k = 0; k < pc; k++) {
        const uint64_t nrm = qb + 0x20 + 32 * k, dist = qb + 0x30 + 32 * k;
        float p[4];
        for (int l = 0; l < 4; l++) {
            const float nl = getf(im, nrm + 4 * l);
            p[l] = nl * (nl >= 0.0f ? getf(im, box + 4 * l) : getf(im, box + 16 + 4 * l));
        }
        const float s = ((p[2] + p[0]) + (p[3] + p[1])) + getf(im, dist);
        if (s > 0.0f) return false;
    }
    return true;
}

struct Expect {
    int32_t w0;
    bool store;
    uint32_t idx, res, cnt;
};

// the guest's walk, written as a loop on the list
static Expect reference(const std::vector<uint8_t>& im, uint32_t idx0, int32_t w3, uint32_t base, int32_t n, uint64_t qb) {
    Expect e{0, false, 0, 0, 0};
    const int32_t i0 = (int32_t)idx0;
    if (i0 >= n) return Expect{0, true, idx0 + 1, idx0, 1};
    for (int32_t idx = i0;;) {
        const uint64_t box = kBoxes + 32ull * (base + (uint32_t)idx);
        if (visible_ref(im, box, qb)) {
            int32_t j = idx + 1;
            while (j < n && visible_ref(im, kBoxes + 32ull * (base + (uint32_t)j), qb)) j++;
            return Expect{1, true, (uint32_t)j, (uint32_t)idx, (uint32_t)(j - idx)};
        }
        idx++;
        if (idx == n) return Expect{0, true, (uint32_t)n + 1, (uint32_t)n, 1};
    }
    (void)w3;
    return e;
}

static void build(std::vector<uint8_t>& im, std::mt19937& rng, int32_t& w3_out, uint32_t& cur_out, int32_t& n_out, uint32_t& base_out) {
    std::uniform_real_distribution<float> fv(-2.0f, 2.0f);
    std::uniform_int_distribution<int> cnt(0, 6), bit(0, 1);
    const int nlist = 1 + (int)(rng() % 5);
    const int32_t w3 = (int32_t)(rng() % (uint32_t)nlist) + ((rng() % 8 == 0) ? nlist : 0);   // sometimes past the list
    im[kP + 0x5b] = (uint8_t)nlist;
    put64(im, kP + 0x18, kRecs);
    put64(im, kCtx, kP);
    put64(im, kCtx + 0x40, kBoxes);
    uint32_t base = 0;
    int32_t n = 0;
    for (int r = 0; r < nlist; r++) {
        const uint32_t c = (uint32_t)cnt(rng);
        im[kRecs + 0x38 * r + 0x34] = (uint8_t)(c & 0xff);
        im[kRecs + 0x38 * r + 0x35] = (uint8_t)(c >> 8);
        if (r < w3) base += c;
        if (r == w3) n = (int32_t)c;
    }
    for (int k = 0; k < 64; k++)
        for (int l = 0; l < 8; l++) putf(im, kBoxes + 32 * k + 4 * l, fv(rng) * 0.5f);
    // boxes: min <= max lane by lane, so most boxes overlap the query some of the time
    for (int k = 0; k < 64; k++)
        for (int l = 0; l < 4; l++) {
            const float a = getf(im, kBoxes + 32 * k + 4 * l), b = getf(im, kBoxes + 32 * k + 16 + 4 * l);
            putf(im, kBoxes + 32 * k + 4 * l, std::fmin(a, b));
            putf(im, kBoxes + 32 * k + 16 + 4 * l, std::fmax(a, b));
        }
    for (int l = 0; l < 4; l++) {
        putf(im, kQb + 4 * l, fv(rng));
        putf(im, kQb + 16 + 4 * l, fv(rng) + 1.0f);
    }
    const uint32_t pc = (uint32_t)(rng() % 4);
    put32(im, kQb + 0xe0, pc);
    put32(im, kQb + 0xe4, (uint32_t)bit(rng));
    for (uint32_t k = 0; k < 4; k++) {
        for (int l = 0; l < 4; l++) putf(im, kQb + 0x20 + 32 * k + 4 * l, fv(rng));
        putf(im, kQb + 0x30 + 32 * k, fv(rng));
    }
    const uint32_t c0 = (uint32_t)(rng() % (uint32_t)(n + 2));
    put32(im, kCur, c0);
    w3_out = w3;
    cur_out = c0;
    n_out = n;
    base_out = base;
}

static void test_random(uint32_t seed) {
    std::mt19937 rng(seed);
    int answered = 0, total = 0, ran = 0;
    for (int it = 0; it < 3000; it++) {
        std::vector<uint8_t> im(kSize, 0);
        int32_t w3 = 0, n = 0;
        uint32_t cur = 0, base = 0;
        build(im, rng, w3, cur, n, base);
        if (w3 < 0) continue;
        total++;
        const uint32_t idx0 = get32(im, kCur);
        // the reference: the list index past the count answers nothing (no store)
        uint8_t nb = im[kP + 0x5b];
        RunResult r;
        const BoneMem mem{read_image, &im};
        const int ok = box_run(mem, kCtx, kCur, kQb, w3, r);
        if (!ok) continue;
        answered++;
        if (w3 >= (int32_t)nb) {
            CHECK(r.w0 == 0 && !r.store, "seed %u it %d: index past the list: no store", seed, it);
            continue;
        }
        const Expect e = reference(im, idx0, w3, base, n, kQb);
        CHECK(r.w0 == e.w0 && r.store == e.store, "seed %u it %d: w0 %d/%d store %d/%d", seed, it, r.w0, e.w0, (int)r.store, (int)e.store);
        if (e.store) {
            CHECK(r.idx == e.idx && r.res == e.res && r.cnt == e.cnt, "seed %u it %d: idx %u/%u res %u/%u cnt %u/%u", seed, it, r.idx, e.idx,
                  r.res, e.res, r.cnt, e.cnt);
            ran++;
        }
    }
    CHECK(answered > total / 2, "seed %u: most calls answered (%d of %d)", seed, answered, total);
    CHECK(ran > 0, "seed %u: some calls stored", seed);
}

static void test_declines() {
    std::vector<uint8_t> im(kSize, 0);
    std::mt19937 rng(9);
    int32_t w3;
    uint32_t cur, base;
    int32_t n;
    build(im, rng, w3, cur, n, base);
    // a list of one box at index 0 (count 2), the cursor at 0: the walk reaches the query's tests
    im[kP + 0x5b] = 1;
    im[kRecs + 0x34] = 2;
    im[kRecs + 0x35] = 0;
    put32(im, kCur, 0);
    put32(im, kQb + 0xe4, 1);
    RunResult r;
    // a NaN in the query's box test: the guest's compare raises the invalid flag, the native declines
    std::vector<uint8_t> nanim = im;
    put32(nanim, kQb + 0xe4, 1);
    putf(nanim, kQb, std::nanf(""));
    CHECK(box_run(BoneMem{read_image, &nanim}, kCtx, kCur, kQb, 0, r) == 0, "NaN in the box test declines");
    (void)nanim;
    // a subnormal box lane in a plane test (the selected one): an input flag under FZ, declines
    std::vector<uint8_t> sub = im;
    put32(sub, kQb + 0xe4, 0);   // no box test: the planes read the box's lanes (N >= 0 selects the min, B0)
    put32(sub, kQb + 0xe0, 1);
    putf(sub, kQb + 0x20, 1.0f);
    putf(sub, kQb + 0x20 + 4, 1.0f);
    putf(sub, kQb + 0x20 + 8, 1.0f);
    putf(sub, kQb + 0x20 + 12, 1.0f);
    for (int k = 0; k < 4; k++) putf(sub, kBoxes + 4 * k, 1.0e-40f);   // the selected lanes are subnormal
    putf(sub, kCur, 0);
    CHECK(box_run(BoneMem{read_image, &sub}, kCtx, kCur, kQb, 0, r) == 0, "subnormal plane operand declines");
    // the cursor's own bytes on the query block: the guest's stores would change what it reads, the native declines
    std::vector<uint8_t> ov = im;
    CHECK(box_run(BoneMem{read_image, &ov}, kCtx, kQb, kQb, 0, r) == 0, "query block on the cursor declines");
}

// directed cases for the strict compares and the sum's rounding order (random data hardly reaches them)
static void test_directed() {
    std::vector<uint8_t> im(kSize, 0);
    im[kP + 0x5b] = 1;
    put64(im, kCtx, kP);
    put64(im, kP + 0x18, kRecs);
    put64(im, kCtx + 0x40, kBoxes);
    im[kRecs + 0x34] = 1;   // one box at index 0
    im[kRecs + 0x35] = 0;
    put32(im, kCur, 0);
    const BoneMem mem{read_image, &im};
    RunResult r;
    // (1) strict box test: Q0 equal to B1 is not a cull
    for (int l = 0; l < 4; l++) {
        putf(im, kBoxes + 4 * l, -1.0f);
        putf(im, kBoxes + 16 + 4 * l, 0.0f);
        putf(im, kQb + 4 * l, 0.0f);
        putf(im, kQb + 16 + 4 * l, 1.0f);
    }
    put32(im, kQb + 0xe4, 1);
    put32(im, kQb + 0xe0, 0);
    CHECK(box_run(mem, kCtx, kCur, kQb, 0, r) == 1 && r.w0 == 1, "box test: equal lanes are not a cull");
    // (2) strict plane cull: s == 0 is not a cull
    put32(im, kQb + 0xe4, 0);
    put32(im, kQb + 0xe0, 1);
    for (int l = 0; l < 4; l++) {
        putf(im, kBoxes + 4 * l, 0.0f);
        putf(im, kBoxes + 16 + 4 * l, 0.0f);
        putf(im, kQb + 0x20 + 4 * l, l == 0 ? 1.0f : 0.0f);
    }
    putf(im, kQb + 0x30, 0.0f);
    CHECK(box_run(mem, kCtx, kCur, kQb, 0, r) == 1 && r.w0 == 1, "plane: s == 0 is not a cull");
    // (3) the sum's order: ((p2 + p0) + (p3 + p1)) + d culls here (1 > 0); the other order would not
    for (int l = 0; l < 4; l++) putf(im, kQb + 0x20 + 4 * l, 1.0f);
    const float bv[4] = {1.0e8f, 1.0f, 1.0f, -1.0e8f};
    for (int l = 0; l < 4; l++) putf(im, kBoxes + 4 * l, bv[l]);
    putf(im, kQb + 0x30, 1.0f);
    CHECK(box_run(mem, kCtx, kCur, kQb, 0, r) == 1 && r.w0 == 0, "plane: the sum's order: (1e8 + 1) + (-1e8 + 1) + 1 culls");
}

int main() {
    for (uint32_t s = 1; s <= 6; s++) test_random(s);
    test_declines();
    test_directed();
    std::printf("box runs: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
