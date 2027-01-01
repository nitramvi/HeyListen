// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// Game-free test of the libm kernels (hl/math/Libm.h). Build (clang, no game, no guest):
//   clang++ -std=c++20 -O2 -Wall -Wextra -march=x86-64-v3 -ffp-contract=off -I engine/native/include engine/native/tests/libm_test.cpp
//     engine/native/src/math/Libm.cpp -o libm_test   (one command line)
//
// What is checked here, without the game's code to compare against:
//   1. fmodf is exact by definition, so it is compared bit for bit with the host's fmodf over random and edge operands, subnormals included.
//   2. acosf, acos, atanf, atan2f, expf and log10f stay within a few units in the last place of the host's functions over their domains
//      (the guest's functions are the usual 1 ulp class ones: a slip in a constant or a fused step shows as a far larger error),
//      and give the exact special values the C standard names (acos(1) = 0, acos(-1) = pi, atan2(+-0, -x) = +-pi, ...).
//   3. the inputs the kernels decline (NaN, infinity, |x| > 1 for acos, subnormal operands) are declined, and the answers say how the
//      guest's registers end up (kind, d89).
// The bit-exactness against the guest itself is the job of the local harness over the lifted text (docs/native-engine/libm1.md): the
// game's code is not in this tree.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <bit>

#include "hl/math/Libm.h"

using namespace hl::math;

static int failures = 0;
#define CHECK(c)                                                     \
    do {                                                             \
        if (!(c)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            failures++;                                              \
        }                                                            \
    } while (0)

static uint64_t rs = 0x9e3779b97f4a7c15ull;
static uint64_t rnd() {
    rs ^= rs << 13;
    rs ^= rs >> 7;
    rs ^= rs << 17;
    return rs * 0x2545F4914F6CDD1DULL;
}
static float F(uint32_t b) { return std::bit_cast<float>(b); }
static uint32_t B(float f) { return std::bit_cast<uint32_t>(f); }
static double D(uint64_t b) { return std::bit_cast<double>(b); }
static float unit() { return (float)(rnd() & 0xffffff) / 16777216.0f; }

static double ulps(float got, float want) {
    if (got == want) return 0;
    const float u = std::nextafter(std::fabs(want), INFINITY) - std::fabs(want);
    return std::fabs((double)got - (double)want) / (double)u;
}

int main() {
    // ---- fmodf: exact ----
    {
        uint64_t bad = 0, n = 0;
        auto one = [&](uint32_t x, uint32_t y) {
            const uint32_t ax = x & 0x7fffffffu, ay = y & 0x7fffffffu;
            const LibmF32 a = libm_fmodf(x, y);
            if (ay == 0 || ay > 0x7f800000u || ax >= 0x7f800000u) {
                CHECK(a.kind == 0);
                return;
            }
            n++;
            const float want = std::fmod(F(x), F(y));
            if (a.kind != 1 || a.bits != B(want)) {
                if (bad++ < 5) std::printf("  fmodf %08x %08x: got %08x want %08x kind %d\n", x, y, a.bits, B(want), a.kind);
            }
        };
        for (int i = 0; i < 3000000; i++) {
            const uint64_t r = rnd();
            uint32_t x = (uint32_t)r, y = (uint32_t)(r >> 32);
            if ((r >> 60) & 1) y = (y & 0x807fffffu) | ((x & 0x7f800000u) ^ ((uint32_t)(rnd() & 15) << 23));   // exponents close to x's
            if ((r >> 61) & 1) x &= 0x80ffffffu;   // small and subnormal x
            if ((r >> 62) & 1) y &= 0x80ffffffu;
            one(x, y);
        }
        static const uint32_t sp[] = {0, 0x80000000u, 1, 0x80000001u, 0x007fffffu, 0x00800000u, 0x3f800000u, 0x40000000u, 0x7f7fffffu, 0xff7fffffu, 0x7f800000u, 0x7fc00000u, 0x40c90fdbu};
        for (uint32_t x : sp) for (uint32_t y : sp) one(x, y);
        CHECK(bad == 0 && n > 2000000);
        std::printf("fmodf: %llu compared, %llu differ\n", (unsigned long long)n, (unsigned long long)bad);
    }
    // ---- acosf ----
    {
        double worst = 0;
        for (int i = 0; i < 2000000; i++) {
            const float x = unit() * 2 - 1;
            const LibmF32 a = libm_acosf(B(x));
            CHECK(a.kind == 1);
            const double u = ulps(F(a.bits), std::acos(x));
            if (u > worst) worst = u;
        }
        CHECK(worst < 2.0);
        std::printf("acosf: worst %.2f ulp\n", worst);
        CHECK(libm_acosf(B(1.0f)).bits == 0 && libm_acosf(B(1.0f)).kind == 1);
        CHECK(libm_acosf(B(-1.0f)).bits == 0x40490fdbu);
        CHECK(libm_acosf(0).bits == 0x3fc90fdbu && libm_acosf(0x80000000u).bits == 0x3fc90fdbu);
        CHECK(libm_acosf(B(1.0000001f)).kind == 0 && libm_acosf(0x7f800000u).kind == 0 && libm_acosf(0x7fc00000u).kind == 0);
        CHECK(libm_acosf(B(0.75f)).d89 == 1 && libm_acosf(B(0.25f)).d89 == 0 && libm_acosf(B(-0.75f)).d89 == 1);
    }
    // ---- acos (binary64) ----
    {
        double worst = 0;
        for (int i = 0; i < 2000000; i++) {
            const double x = (double)(rnd() >> 11) / 9007199254740992.0 * 2 - 1;
            const LibmF64 a = libm_acos(std::bit_cast<uint64_t>(x));
            CHECK(a.kind == 1 && a.d89 == 1);
            const double want = std::acos(x), got = D(a.bits);
            const double u = std::fabs(got - want) / (std::nextafter(std::fabs(want), INFINITY) - std::fabs(want));
            if (u > worst) worst = u;
        }
        CHECK(worst < 2.0);
        std::printf("acos: worst %.2f ulp\n", worst);
        CHECK(libm_acos(0x3ff0000000000000ull).bits == 0 && libm_acos(0xbff0000000000000ull).bits == 0x400921fb54442d18ull);
        CHECK(libm_acos(0x3ff0000000000001ull).kind == 0 && libm_acos(0x7ff8000000000000ull).kind == 0);
    }
    // ---- atanf ----
    {
        double worst = 0;
        for (int i = 0; i < 3000000; i++) {
            float x = (unit() - 0.5f) * 40;
            if (i & 1) x = F(((uint32_t)rnd() & 0x80000000u) | (0x38000000u + ((uint32_t)rnd() % 0x0d000000u)));
            const LibmF32 a = libm_atanf(B(x));
            CHECK(a.kind == 1 || a.kind == 2);
            const float got = a.kind == 1 ? F(a.bits) : x;
            const double u = ulps(got, std::atan(x));
            if (u > worst) worst = u;
        }
        CHECK(worst < 2.0);
        std::printf("atanf: worst %.2f ulp\n", worst);
        CHECK(libm_atanf(B(1e-6f)).kind == 2 && libm_atanf(0).kind == 2 && libm_atanf(1u).kind == 0);
        CHECK(libm_atanf(0x7f800000u).bits == 0x3fc90fdau && libm_atanf(0xff800000u).bits == 0xbfc90fdau && libm_atanf(0x7fc00001u).bits == 0x7fc00001u);
    }
    // ---- atan2f ----
    {
        double worst = 0;
        for (int i = 0; i < 3000000; i++) {
            float y = (unit() - 0.5f) * 20, x = (unit() - 0.5f) * 20;
            if (i % 5 == 0) x = F(((uint32_t)rnd() & 0x80000000u) | (0x30000000u + ((uint32_t)rnd() % 0x20000000u)));
            if (i % 7 == 0) y = F(((uint32_t)rnd() & 0x80000000u) | (0x30000000u + ((uint32_t)rnd() % 0x20000000u)));
            const LibmF32 a = libm_atan2f(B(y), B(x));
            if (a.kind == 0) continue;
            CHECK(a.kind == 1 || a.kind == 2 || a.kind == 3);
            float got = a.kind == 1 ? F(a.bits) : a.kind == 2 ? y : std::copysign(F(0x3fc90fdbu), y);
            const double u = ulps(got, std::atan2(y, x));
            if (u > worst) worst = u;
        }
        CHECK(worst < 3.0);
        std::printf("atan2f: worst %.2f ulp\n", worst);
        const float pi = F(0x40490fdbu);
        CHECK(libm_atan2f(B(0.0f), B(-1.0f)).bits == B(pi) && libm_atan2f(B(-0.0f), B(-1.0f)).bits == B(-pi));
        CHECK(libm_atan2f(B(0.0f), B(1.0f)).kind == 2 && libm_atan2f(B(0.0f), B(2.0f)).kind == 2);
        CHECK(libm_atan2f(0x7f800000u, 0x7f800000u).bits == 0x3f490fdbu && libm_atan2f(0x7f800000u, 0xff800000u).bits == 0x4016cbe4u);
        CHECK(libm_atan2f(B(1.0f), 0u).kind == 3 && libm_atan2f(0x7fc00000u, B(1.0f)).kind == 0);
    }
    // ---- tanf ----
    {
        double worst = 0;
        int answered = 0;
        for (int i = 0; i < 3000000; i++) {
            const float x = (unit() - 0.5f) * 14.2f;
            const LibmF32 a = libm_tanf(B(x));
            if (a.kind == 0) continue;
            answered++;
            CHECK(a.kind == 1);
            const double want = std::tan((double)x);
            if (std::fabs(want) > 1e30) continue;   // next to a pole the float result is all error of the argument's rounding: not compared
            const double u = ulps(F(a.bits), (float)want);
            if (u > worst) worst = u;
        }
        CHECK(worst < 2.0 && answered > 2900000);
        std::printf("tanf: worst %.2f ulp, %d of 3000000 answered\n", worst, answered);
        CHECK(libm_tanf(0u).kind == 2 && libm_tanf(0x80000000u).kind == 2 && libm_tanf(B(1e-6f)).kind == 0);
        CHECK(libm_tanf(B(100.0f)).kind == 0 && libm_tanf(0x7f800000u).kind == 0 && libm_tanf(0x7fc00000u).kind == 0);
    }
    // ---- expf, with a table made from the definition ----
    {
        static uint64_t T[32];
        for (int i = 0; i < 32; i++) T[i] = std::bit_cast<uint64_t>(std::exp2((double)i / 32.0)) - ((uint64_t)i << 47);
        const double a = std::log(2.0) / 32.0;
        static double K[4] = {32.0 / std::log(2.0), a * a * a / 6.0, a * a / 2.0, a};
        const LibmExpTab t{T, K};
        double worst = 0;
        int answered = 0;
        for (int i = 0; i < 2000000; i++) {
            const float x = unit() * 170 - 85;
            const LibmF32 r = libm_expf(B(x), t);
            if (r.kind == 0) continue;
            answered++;
            CHECK(r.kind == 1 && r.d89 == 1);
            const double u = ulps(F(r.bits), std::exp(x));
            if (u > worst) worst = u;
        }
        CHECK(worst < 2.0 && answered > 1900000);
        std::printf("expf: worst %.2f ulp, %d of 2000000 answered\n", worst, answered);
        CHECK(libm_expf(0u, t).bits == B(1.0f) && libm_expf(0u, t).ixc == 0);
        CHECK(libm_expf(B(88.0f), t).kind == 0 && libm_expf(0x7f800000u, t).kind == 0 && libm_expf(B(-88.0f), t).kind == 0);
        CHECK(libm_expf(B(-87.5f), t).kind == 0);   // a subnormal result
    }
    // ---- log10f ----
    {
        double worst = 0;
        for (int i = 0; i < 3000000; i++) {
            float x = std::exp((unit() - 0.5f) * 80);
            if (i & 1) x = unit() * 100 + 0.001f;
            const LibmF32 a = libm_log10f(B(x));
            CHECK(a.kind == 1);
            const double u = ulps(F(a.bits), (float)std::log10((double)x));   // (the double, rounded: glibc's own log10f is up to 1 ulp off)
            if (u > worst) worst = u;
        }
        CHECK(worst < 2.0);
        std::printf("log10f: worst %.2f ulp\n", worst);
        CHECK(libm_log10f(B(1.0f)).kind == 4 && libm_log10f(0).kind == 0 && libm_log10f(B(-1.0f)).kind == 0 && libm_log10f(1u).kind == 0);
        CHECK(libm_log10f(0x7f800000u).kind == 2 && libm_log10f(0x7fc00000u).kind == 2);
    }
    std::printf(failures ? "FAILED %d\n" : "ok\n", failures);
    return failures ? 1 : 0;
}
