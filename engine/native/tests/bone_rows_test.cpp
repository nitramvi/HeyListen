// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the bone-row loop (hl/math/BoneRows.h) with no game. A fake guest memory image; a reference that runs the
// guest's sequential semantics directly on a copy of the image (its stores land at once, so a later index reads an earlier output), with
// std::fmaf for the fused steps; the kernel must give the same bytes for every call it answers, and it must decline a call whose records
// lie on the output range. Mutation checks (sed on a copy of the kernel) are run by hand, see docs/native-engine/b2-p31.md.
//
// Build and run (game-free):
//   clang++ -std=c++20 -O2 -Wall -Wextra -ffp-contract=off -I engine/native/include engine/native/tests/bone_rows_test.cpp \
//       engine/native/src/math/BoneRows.cpp -o bone_rows_test && ./bone_rows_test
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

#include "hl/math/BoneRows.h"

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

static const uint64_t kRecs = 0x1000, kMats = 0x20000, kTable = 0x60000, kSize = 0x80000;

struct Image {
    std::vector<uint8_t> b = std::vector<uint8_t>(kSize, 0);
};

static int read_image(void* ctx, uint64_t a, void* p, uint64_t n) {
    const Image* im = static_cast<const Image*>(ctx);
    if (a + n > kSize || a + n < a) return 0;
    std::memcpy(p, im->b.data() + a, n);
    return 1;
}

static float ldf(const uint8_t* p) {
    float f;
    std::memcpy(&f, p, 4);
    return f;
}
static uint32_t ldu(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}
static void stf(uint8_t* p, float f) { std::memcpy(p, &f, 4); }

// the reference: the guest's order on the image itself (each output lands before the next index reads)
static void reference(Image& im, int32_t first, int32_t last) {
    for (int32_t i = first; i < last; i++) {
        const uint8_t* kp = &im.b[kTable + 88 * (int64_t)i + 34];
        const uint32_t K = kp[0] | (kp[1] << 8);
        const uint32_t F = ldu(&im.b[kRecs + 96 * (int64_t)i]);
        const uint32_t W = ldu(&im.b[kRecs + 96 * (uint64_t)K]);
        float M[4][4], Lr[4][4], S[4][4], O[4][4], V[4], Vi[4];
        for (int r = 0; r < 4; r++)
            for (int l = 0; l < 4; l++) M[r][l] = ldf(&im.b[kMats + 64 * (uint64_t)K + 16 * r + 4 * l]);
        for (int r = 0; r < 4; r++)
            for (int l = 0; l < 4; l++) Lr[r][l] = ldf(&im.b[kRecs + 96 * (int64_t)i + 0x20 + 16 * r + 4 * l]);
        for (int l = 0; l < 4; l++) V[l] = ldf(&im.b[kRecs + 96 * (uint64_t)K + 0x10 + 4 * l]);
        for (int l = 0; l < 4; l++) Vi[l] = ldf(&im.b[kRecs + 96 * (int64_t)i + 0x10 + 4 * l]);
        auto combine = [](const float X[3][4], const float L[3], int l) {
            float acc = X[0][l] * L[0];
            acc = std::fmaf(X[1][l], L[1], acc);
            acc = std::fmaf(X[2][l], L[2], acc);
            return acc;
        };
        const bool scale = (F & 0x800000u) && (0x3000000u & ~W) != 0;
        if (scale) {
            const float rc[3] = {1.0f / V[0], 1.0f / V[1], 1.0f / V[2]};
            for (int j = 0; j < 3; j++)
                for (int l = 0; l < 4; l++) S[j][l] = M[j][l] * rc[j];
            for (int l = 0; l < 4; l++) S[3][l] = M[3][l];
            if ((0xc000000u & ~F) != 0) {
                for (int k = 0; k < 3; k++) {
                    float L[3] = {Lr[k][0], Lr[k][1], Lr[k][2]};
                    for (int l = 0; l < 4; l++) O[k][l] = combine(reinterpret_cast<const float(*)[4]>(&S[0][0]), L, l);
                }
                float L3[3];
                for (int j = 0; j < 3; j++) L3[j] = Lr[3][j] * V[j];
                for (int l = 0; l < 4; l++) O[3][l] = combine(reinterpret_cast<const float(*)[4]>(&S[0][0]), L3, l) + M[3][l];
            } else {
                for (int r = 0; r < 4; r++)
                    for (int l = 0; l < 4; l++) O[r][l] = S[r][l];
            }
        } else if ((0xc000000u & ~F) != 0) {
            for (int k = 0; k < 3; k++) {
                float L[3] = {Lr[k][0], Lr[k][1], Lr[k][2]};
                for (int l = 0; l < 4; l++) O[k][l] = combine(reinterpret_cast<const float(*)[4]>(&M[0][0]), L, l);
            }
            float L3[3] = {Lr[3][0], Lr[3][1], Lr[3][2]};
            for (int l = 0; l < 4; l++) O[3][l] = combine(reinterpret_cast<const float(*)[4]>(&M[0][0]), L3, l) + M[3][l];
        } else {
            for (int r = 0; r < 4; r++)
                for (int l = 0; l < 4; l++) O[r][l] = M[r][l];
        }
        if ((0x3000000u & ~F) != 0)
            for (int k = 0; k < 3; k++)
                for (int l = 0; l < 4; l++) O[k][l] = O[k][l] * Vi[k];
        for (int r = 0; r < 4; r++)
            for (int l = 0; l < 4; l++) stf(&im.b[kMats + 64 * (int64_t)i + 16 * r + 4 * l], O[r][l]);
    }
}

static void fill_random(Image& im, std::mt19937& rng, int32_t first, int32_t last) {
    std::uniform_real_distribution<float> fv(-2.0f, 2.0f), fvs(0.5f, 3.0f);
    std::uniform_int_distribution<int> bit(0, 1), sgn(0, 1);
    std::uniform_int_distribution<uint32_t> key(0, 63);
    for (int n = 0; n < 64; n++) {
        uint32_t F = 0;
        for (int b = 23; b <= 27; b++)
            if (bit(rng)) F |= 1u << b;
        std::memcpy(&im.b[kRecs + 96 * n], &F, 4);
        for (int l = 0; l < 4; l++) {
            float v = fvs(rng);
            if (sgn(rng)) v = -v;
            stf(&im.b[kRecs + 96 * n + 0x10 + 4 * l], v);
        }
        for (int k = 0; k < 16; k++) stf(&im.b[kRecs + 96 * n + 0x20 + 4 * k], fv(rng));
        for (int k = 0; k < 16; k++) stf(&im.b[kMats + 64 * n + 4 * k], fv(rng));
        const uint32_t key_v = (last > first && bit(rng)) ? (uint32_t)(first + (int32_t)(key(rng) % (uint32_t)(last - first))) : key(rng);
        im.b[kTable + 88 * n + 34] = (uint8_t)(key_v & 0xff);
        im.b[kTable + 88 * n + 35] = (uint8_t)(key_v >> 8);
    }
}

static void test_random(uint32_t seed) {
    std::mt19937 rng(seed);
    int answered = 0, total = 0;
    for (int it = 0; it < 1500; it++) {
        const int32_t first = (int32_t)(rng() % 20);
        const int32_t last = first + (int32_t)(rng() % 24);
        Image base;
        fill_random(base, rng, first, last);
        Image ref = base;
        reference(ref, first, last);
        std::vector<uint8_t> out(64 * 32, 0);
        const BoneMem mem{read_image, &base};
        total++;
        if (!bone_rows(mem, kRecs, kMats, kTable, first, last, out.data(), (uint32_t)out.size())) continue;
        answered++;
        bool same = true;
        for (int32_t i = first; i < last && same; i++)
            same = std::memcmp(&out[64 * (size_t)(i - first)], &ref.b[kMats + 64 * (int64_t)i], 64) == 0;
        CHECK(same, "seed %u it %d: kernel bytes differ from the sequential reference", seed, it);
    }
    CHECK(answered > total * 9 / 10, "seed %u: most calls answered (%d of %d)", seed, answered, total);
}

static void test_empty_and_small_cap() {
    Image im;
    std::vector<uint8_t> out(64, 0);
    const BoneMem mem{read_image, &im};
    CHECK(bone_rows(mem, kRecs, kMats, kTable, 5, 5, out.data(), 0) == 1, "empty range answers with no bytes");
    CHECK(bone_rows(mem, kRecs, kMats, kTable, 0, 2, out.data(), 64) == 0, "output capacity below the range declines");
}

static void test_records_on_output_decline() {
    // the records start on the output range: the guest's stores would change what it reads, so the kernel declines
    Image im;
    const BoneMem mem{read_image, &im};
    std::vector<uint8_t> out(64 * 4, 0);
    CHECK(bone_rows(mem, kMats, kMats, kTable, 0, 4, out.data(), (uint32_t)out.size()) == 0, "records on the output range declines");
}

static void test_operand_checks() {
    // a copy-only record (bits 24..27 set, bit 23 clear): the matrix is moved as bits, a NaN lane is answered bit for bit
    Image im;
    std::vector<uint8_t> out(64, 0);
    const BoneMem mem{read_image, &im};
    const uint32_t copy_flags = 0x0f000000u;
    std::memcpy(&im.b[kRecs], &copy_flags, 4);
    im.b[kTable + 34] = 0;
    im.b[kTable + 35] = 0;   // K = 0: M is matrix 0, its own record (K == i == 0 is read from memory)
    const float nan = std::nanf("");
    stf(&im.b[kMats + 4], nan);
    for (int k = 0; k < 16; k++)
        if (k != 1) stf(&im.b[kMats + 4 * k], 0.5f * (float)k);
    CHECK(bone_rows(mem, kRecs, kMats, kTable, 0, 1, out.data(), 64) == 1, "copy-only with a NaN lane answers");
    CHECK(std::memcmp(out.data(), &im.b[kMats], 64) == 0, "copy-only: the NaN lane is moved as bits");

    // a transform path (bit 26 clear) with a subnormal matrix lane: the guest's FZ flag for the input is the native's decline
    Image jm;
    const uint32_t transform_flags = 0x07000000u;
    std::memcpy(&jm.b[kRecs], &transform_flags, 4);
    jm.b[kTable + 34] = 0;
    jm.b[kTable + 35] = 0;
    for (int k = 0; k < 16; k++) stf(&jm.b[kMats + 4 * k], 1.0f);
    stf(&jm.b[kMats + 8], 1.0e-40f);   // subnormal
    for (int k = 0; k < 16; k++) stf(&jm.b[kRecs + 0x20 + 4 * k], 1.0f);
    const BoneMem jmem{read_image, &jm};
    CHECK(bone_rows(jmem, kRecs, kMats, kTable, 0, 1, out.data(), 64) == 0, "transform with a subnormal matrix lane declines");
}

int main() {
    for (uint32_t s = 1; s <= 5; s++) test_random(s);
    test_empty_and_small_cap();
    test_records_on_output_decline();
    test_operand_checks();
    std::printf("bone rows: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
