// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

#include "hl/math/PowfKernel.h"

#include <immintrin.h>

#include <cmath>
#include <cstring>

#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

inline double rd(const uint8_t* p, uint32_t off) {
    double d;
    std::memcpy(&d, p + off, 8);
    return d;
}
// a * b + c with one rounding, as the guest's FMADD: std::fma is the hardware's FMA under the build's -march (x86-64-v3) and the C
// library's exact one on a CPU without it (the build's level follows the CPU, nx2/host_cpu.py): exact either way, never a missing instruction
inline double fused(double a, double b, double c) { return std::fma(a, b, c); }

}   // namespace

int powf_answer(uint32_t x, uint32_t y, const PowfTables& t, uint32_t* out, PowfWhy* why) {
    *why = PowfWhy::none;
    if (y == 0x3f800000u) return 2;
    if (y == 0xbf800000u) { *why = PowfWhy::y_minus_one; return 0; }
    // x in [0x00800000, 0x7effffff]: a normal positive float below 2^127
    if (x < 0x00800000u || x > 0x7effffffu) { *why = PowfWhy::x_domain; return 0; }
    // the guest's slow path takes a y whose exponent field is all ones or whose 2y + 2^24 does not exceed 2^24 (zero, infinities, NaNs); a subnormal y is
    // converted to binary64 under FZ as zero, so it is declined too
    if (((y >> 23) & 0xffu) == 0 || ((y >> 23) & 0xffu) == 0xffu) { *why = PowfWhy::y_domain; return 0; }

    // log2(x) * 32 (the table's scale), to binary64
    const uint32_t tmp = x - 0x3f330000u;
    const uint32_t idx = (tmp >> 19) & 15u;
    const uint32_t top = tmp & 0xff800000u;
    const uint32_t iz = x - top;
    const int32_t k = (int32_t)top >> 18;
    const uint8_t* e = t.log2 + idx * 16u;
    const double invc = rd(e, 0), logc = rd(e, 8);
    const double z = (double)f32(iz);
    const double r = fused(z, invc, -1.0);
    const double y0 = logc + (double)k;
    const double r2 = r * r;
    const double p = fused(rd(t.log2, 0x100), r, rd(t.log2, 0x108));
    const double q = fused(rd(t.log2, 0x110), r, rd(t.log2, 0x118));
    double lg = fused(rd(t.log2, 0x120), r, y0);
    const double r4 = r2 * r2;
    lg = fused(q, r2, lg);
    lg = fused(p, r4, lg);
    const double xd = lg * (double)f32(y);

    if ((bits(xd) & 0x7fff800000000000ull) >= 0x40af800000000000ull) { *why = PowfWhy::range; return 0; }

    // 2^(xd / 32): the integer part (round half away, FRINTA) and the table
    const double kd = std::round(xd);
    const int64_t ki = (int64_t)kd;   // exact: |kd| < 4032
    const double rr = xd - kd;
    uint64_t tv;
    std::memcpy(&tv, t.exp2 + (uint32_t)(ki & 0x1f) * 8u, 8);
    const uint64_t sbits = tv + ((uint64_t)(uint32_t)(int32_t)ki << 47);
    const double c0 = rd(t.exp2, 0x130), c1 = rd(t.exp2, 0x138), c2 = rd(t.exp2, 0x140);
    const double z2 = rr * rr;
    const double pp = fused(c0, rr, c1);
    const double qq = fused(c2, rr, 1.0);
    const double yy = fused(pp, z2, qq);
    const double res = yy * f64(sbits);
    const float rf = (float)res;
    if (!big(rf)) { *why = PowfWhy::result_tiny; return 0; }
    *out = bits(rf);
    return 1;
}

}   // namespace hl::math
