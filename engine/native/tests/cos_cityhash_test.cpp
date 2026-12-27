// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// Game-free test of the packet P19 kernels (hl/math/CosSinf.h, hl/math/CityHash.h). Build (clang, no game, no guest):
//   clang++ -std=c++20 -O2 -Wall -Wextra -ffp-contract=off -I engine/native/include engine/native/tests/cos_cityhash_test.cpp \
//     engine/native/src/math/CosSinf.cpp engine/native/src/math/CityHash.cpp engine/native/src/math/Sinf.cpp -o cos_cityhash_test
//
// The 232-byte table is synthetic here: the layout of the guest's table (sign words, 2/pi, pi/2, the two sine sets, the two cosine
// sets: the second set negated for the cosine, as a quadrant turn needs) with the Taylor coefficients of sin and cos, so the kernels
// must approximate the true functions. The game's table is not in the tree.
//   1. sincos.sin is bit-identical to sinf_fast (the guest's sinf, validated in the game) wherever sinf_fast answers.
//   2. cosf and sincos.cos are bit-identical wherever both answer; sincos stores the cosine first exactly on odd quadrants.
//   3. both are within 4e-7 of the true sine and cosine on |x| < 1000 (the synthetic coefficients are exact to the kernel's order).
//   4. special values, subnormals and the boundaries are declined or answered as the guest's branches say.
//   5. the hash: lengths 0..64 answered, 65 declined, length 0 is the length-0 constant, every length class gives distinct values
//      for distinct inputs, and one byte changed changes the hash. (The hash has no independent reference here: the integrator's
//      replay is its check against the guest.)
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "hl/math/CityHash.h"
#include "hl/math/CosSinf.h"
#include "hl/math/Sinf.h"
#include "hl/math/Exact.h"

using namespace hl::math;

static int failures = 0;
#define CHECK(c)                                                  \
    do {                                                          \
        if (!(c)) {                                               \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            failures++;                                           \
        }                                                         \
    } while (0)

static uint64_t rng_state = 0x9e3779b97f4a7c15ull;
static uint64_t rnd() {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

static void put(uint8_t* t, int off, double d) { std::memcpy(t + off, &d, 8); }

static void make_table(uint8_t* t) {
    std::memset(t, 0, 232);
    const double pi = 3.14159265358979323846;
    put(t, 0, 1.0);
    put(t, 8, -1.0);
    put(t, 16, -1.0);
    put(t, 24, 1.0);
    put(t, 32, 2.0 / pi);
    put(t, 40, pi / 2.0);
    for (int d : {0, 0x70}) {   // sine sets: the same in both (the quadrant sign is applied to the sine)
        put(t, 0x58 + d, -1.0 / 6.0);
        put(t, 0x60 + d, 1.0 / 120.0);
        put(t, 0x68 + d, -1.0 / 5040.0);
    }
    const double c[5] = {1.0, -0.5, 1.0 / 24.0, -1.0 / 720.0, 1.0 / 40320.0};   // c30, c38, c40, c48, c50
    put(t, 0x30, c[0]);
    put(t, 0x38, c[1]);
    put(t, 0x40, c[2]);
    put(t, 0x48, c[3]);
    put(t, 0x50, c[4]);
    put(t, 0x30 + 0x70, -c[0]);   // the second cosine set is the negated first one
    put(t, 0x38 + 0x70, -c[1]);
    put(t, 0x40 + 0x70, -c[2]);
    put(t, 0x48 + 0x70, -c[3]);
    put(t, 0x50 + 0x70, -c[4]);
}

static uint32_t bits32(float f) { return hl::math::bits(f); }

int main() {
    uint8_t T[232];
    make_table(T);

    // 1 and 2: the kernels against each other and against sinf_fast
    long total = 0, sin_ok = 0, sin_declined = 0, cos_ok = 0, cos_declined = 0, cos_diff = 0, sin_diff = 0, order_bad = 0;
    double max_err_sin = 0, max_err_cos = 0;
    const double kPi = 3.14159265358979323846;
    auto one = [&](float x) {
        total++;
        SinCosfOut o{};
        const int k = sincosf_fast(T, x, &o);
        float c1 = 0;
        bool ix1 = false;
        const int kc = cosf_fast(T, x, &c1, &ix1);
        float sref = 0;
        bool ixs = false;
        const int sk = sinf_fast(T, x, &sref, &ixs);
        if (sk == kSinfValue || sk == kSinfUnchanged) {
            // the guest's sinf answers: the sine of sincosf must be the same bits (or the argument itself)
            if (k != 1) {
                sin_declined++;
            } else {
                const float want = sk == kSinfUnchanged ? x : sref;
                if (bits32(o.sin) != bits32(want)) sin_diff++;
                sin_ok++;
            }
        }
        if (k == 1 && kc == 1) {
            cos_ok++;
            if (bits32(o.cos) != bits32(c1)) cos_diff++;
        } else if (k != 1) {
            cos_declined++;
        }
        if (k == 1) {
            const double xd = (double)x;
            if (std::fabs(xd) < 1000.0) {
                const double ts = std::sin(xd), tc = std::cos(xd);
                const double es = std::fabs((double)o.sin - ts), ec = std::fabs((double)o.cos - tc);
                if (es > max_err_sin) max_err_sin = es;
                if (ec > max_err_cos) max_err_cos = ec;
                // the medium range starts at |x| = 0.75 (top 1012); its quadrant is n = round(2x/pi) (ties away): the cosine is the first
                // store on odd n, the sine on even n
                if (std::fabs(xd) >= 0.75) {
                    const double q = std::round(xd * 2.0 / kPi);
                    const bool odd = ((int64_t)q & 1) != 0;
                    if (odd != o.cos_first) order_bad++;
                }
            }
        }
    };
    for (int i = 0; i < 300000; i++) {
        uint32_t b = (uint32_t)rnd();
        switch (i % 3) {
            case 0: b = (uint32_t)rnd(); break;   // any bit pattern (mostly declined by the exponent)
            case 1: b = ((uint32_t)rnd() & 0x807fffffu) | (((uint32_t)(rnd() % 0x80) + 0x3c) << 23); break;   // exponents 60..187
            default: b = ((uint32_t)rnd() & 0x807fffffu) | (((uint32_t)(rnd() % 0x20) + 0x7c) << 23); break;   // exponents near 1
        }
        one(f32(b));
    }
    for (int k = -4000; k <= 4000; k++) one((float)(k * 0.1234f));
    for (int k = 1; k < 800; k++) {   // multiples of pi / 2 and the floats next to them
        const float m = (float)(k * 1.5707963267948966);
        for (int d = -3; d <= 3; d++) one(f32(bits32(m) + (uint32_t)d)), one(-f32(bits32(m) + (uint32_t)d));
    }
    std::printf("cos/sincos: %ld inputs; sinf-answered %ld (declined %ld, differing %ld); cos answered %ld (declined %ld, differing %ld);"
                " max error sin %.3g cos %.3g; order violations %ld\n",
                total, sin_ok, sin_declined, sin_diff, cos_ok, cos_declined, cos_diff, max_err_sin, max_err_cos, order_bad);
    CHECK(sin_diff == 0);
    CHECK(cos_diff == 0);
    CHECK(sin_ok > total / 4);
    CHECK(cos_ok > total / 4);
    CHECK(max_err_sin < 4e-7);
    CHECK(max_err_cos < 4e-7);
    CHECK(order_bad == 0);

    // 4: the guest's branches for special values
    float o;
    bool ix;
    CHECK(cosf_fast(T, 0.0f, &o, &ix) == 1 && bits32(o) == 0x3f800000u);            // cos 0 = 1 (tiny branch)
    CHECK(cosf_fast(T, -0.0f, &o, &ix) == 1 && bits32(o) == 0x3f800000u);
    CHECK(cosf_fast(T, 1e-30f, &o, &ix) == 1 && bits32(o) == 0x3f800000u);         // a normal tiny argument: 1.0
    CHECK(cosf_fast(T, f32(0x00000001u), &o, &ix) == 0);                           // subnormal: declined (input flag)
    CHECK(cosf_fast(T, f32(0x007fffffu), &o, &ix) == 0);
    CHECK(cosf_fast(T, f32(0x7f800000u), &o, &ix) == 0);                           // infinity
    CHECK(cosf_fast(T, f32(0x7fc00000u), &o, &ix) == 0);                           // NaN
    CHECK(cosf_fast(T, 200.0f, &o, &ix) == 0);                                     // above the medium range
    SinCosfOut so{};
    CHECK(sincosf_fast(T, 0.0f, &so) == 1 && bits32(so.sin) == 0 && bits32(so.cos) == 0x3f800000u && !so.cos_first);
    CHECK(sincosf_fast(T, -0.0f, &so) == 1 && bits32(so.sin) == 0x80000000u);      // sin(-0) = -0 stored as the argument
    CHECK(sincosf_fast(T, f32(0x7f800000u), &so) == 0);
    CHECK(sincosf_fast(T, f32(0x00000003u), &so) == 0);
    // (the tiny sine: sin x = x exactly, cos = 1)
    CHECK(sincosf_fast(T, 1.0e-5f, &so) == 1 && bits32(so.sin) == bits32(1.0e-5f) && bits32(so.cos) == 0x3f800000u);
    // the polynomial range without reduction (|x| < 0.75): the sine is stored first
    CHECK(sincosf_fast(T, 0.5f, &so) == 1 && !so.cos_first);
    // the medium range: n = round(2x / pi); the cosine is stored first on odd n
    CHECK(sincosf_fast(T, 1.0f, &so) == 1 && so.cos_first);                        // n = round(0.64) = 1
    CHECK(sincosf_fast(T, 2.0f, &so) == 1 && so.cos_first);                        // n = round(1.27) = 1
    CHECK(sincosf_fast(T, 4.0f, &so) == 1 && so.cos_first);                        // n = round(2.55) = 3
    CHECK(sincosf_fast(T, 3.0f, &so) == 1 && !so.cos_first);                       // n = round(1.91) = 2
    CHECK(sincosf_fast(T, 1.0f, &so) == 1 && std::fabs((double)so.sin - std::sin(1.0)) < 4e-7);

    // 5: the hash
    uint64_t h0 = 0, h1 = 0;
    CHECK(cityhash64_short(nullptr, 0, &h0) && h0 == 0x9ae16a3b2f90404full);
    CHECK(!cityhash64_short(nullptr, 65, &h1));
    std::vector<uint8_t> buf(64);
    for (uint8_t& b : buf) b = (uint8_t)rnd();
    const size_t lens[] = {1, 2, 3, 4, 5, 7, 8, 9, 12, 15, 16, 17, 20, 31, 32, 33, 40, 63, 64};
    for (size_t n : lens) {
        uint64_t a = 0, b = 0;
        CHECK(cityhash64_short(buf.data(), n, &a));
        CHECK(cityhash64_short(buf.data(), n, &b) && a == b);   // deterministic
        std::vector<uint8_t> m(buf.begin(), buf.begin() + (long)n);
        m[n - 1] ^= 0x01;   // the last byte matters
        uint64_t c = 0;
        CHECK(cityhash64_short(m.data(), n, &c) && c != a);
        m[n - 1] ^= 0x01;
        m[0] ^= 0x80;       // the first byte matters
        CHECK(cityhash64_short(m.data(), n, &c) && c != a);
    }
    uint64_t hz = 0;
    CHECK(cityhash64_short(buf.data(), 0, &hz) && hz == 0x9ae16a3b2f90404full);
    std::printf("cityhash: lengths 0..64 checked; the 65-byte path is declined\n");

    if (failures) {
        std::printf("cos_cityhash_test: %d FAILED\n", failures);
        return 1;
    }
    std::printf("cos_cityhash_test: all checks passed\n");
    return 0;
}
