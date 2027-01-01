// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// hl::math::powf_answer (hl/math/PowfKernel.h): the domain decisions (the game's tables are not in the repo).
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "hl/c/hl_b2r2.h"
#include "hl/math/Exact.h"
#include "hl/math/PowfKernel.h"

using namespace hl::math;

static int failures;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

int main() {
    // zero tables: only the domain decisions are checked here; the values, bit for bit against the real function and the game's tables, are
    // engine/tests/test_powf_oracle.py
    std::vector<uint8_t> lg(0x128, 0), ex(0x148, 0);
    const HlB2R2PowfTables t{lg.data(), ex.data()};
    uint32_t out = 0;
    int why = 0;
    // y == +1.0: the guest returns x untouched, for any x
    CHECK(hl_b2r2_powf(0x7fc00000u, 0x3f800000u, &t, &out, &why) == 2);
    CHECK(hl_b2r2_powf(0x80000001u, 0x3f800000u, &t, &out, &why) == 2);
    CHECK(hl_b2r2_powf(0x40000000u, 0x3f800000u, &t, &out, &why) == 2);
    // y == -1.0: declined (the guest takes the reciprocal path)
    CHECK(hl_b2r2_powf(0x40000000u, 0xbf800000u, &t, &out, &why) == 0 && why == (int)PowfWhy::y_minus_one);
    // x outside the normal positive range below 2^127
    const uint32_t xs[] = {0u, 1u, 0x007fffffu, 0x80000000u, 0xbf800000u, 0x7f000000u, 0x7f7fffffu, 0x7f800000u, 0x7fc00000u, 0xffffffffu};
    for (uint32_t x : xs) {
        CHECK(hl_b2r2_powf(x, 0x40000000u, &t, &out, &why) == 0);
        CHECK(why == (int)PowfWhy::x_domain);
    }
    // y with a zero or all-ones exponent field
    const uint32_t ys[] = {0u, 0x80000000u, 1u, 0x007fffffu, 0x80000001u, 0x7f800000u, 0xff800000u, 0x7fc00000u, 0xffc00000u, 0x7f800001u};
    for (uint32_t y : ys) {
        CHECK(hl_b2r2_powf(0x40000000u, y, &t, &out, &why) == 0);
        CHECK(why == (int)PowfWhy::y_domain);
    }
    // the range: y * log2(x) beyond about 126 is declined, and well inside is not declined for that reason
    CHECK(hl_b2r2_powf(0x40000000u, bits(200.0f), &t, &out, &why) == 0 && why == (int)PowfWhy::range);
    CHECK(hl_b2r2_powf(0x40000000u, bits(-200.0f), &t, &out, &why) == 0 && why == (int)PowfWhy::range);
    const int r = hl_b2r2_powf(0x40000000u, bits(3.0f), &t, &out, &why);
    CHECK(r == 1 || r == 0);   // (zero tables: any answer; the call must not fault)
    if (failures) {
        std::printf("%d failure(s)\n", failures);
        return 1;
    }
    std::printf("powf kernel: OK\n");
    return 0;
}
