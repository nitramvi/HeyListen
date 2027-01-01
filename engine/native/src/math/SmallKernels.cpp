// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the kernels of hl/math/SmallKernels.h, each operation guarded by hl/math/Exact.h.
#include "hl/math/SmallKernels.h"

#include <cstring>

#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {
float ldf(const uint8_t* p, int off) {
    float f;
    std::memcpy(&f, p + off, 4);
    return f;
}
}   // namespace

int box_within(const uint8_t* a, const uint8_t* b, float eps, int* within) {
    Guard g;
    g.in(eps);
    float m[3] = {0, 0, 0};
    for (int lane = 0; lane < 4; lane++) {   // (lane 3 is computed by the vector code too: a bad value there raises flags)
        float best = 0;
        for (int row = 0; row < 3; row++) {
            const float x = g.in(ldf(a, row * 16 + lane * 4)), y = g.in(ldf(b, row * 16 + lane * 4));
            const float d = fabs_bits(g.sub(y, x));
            if (row == 0 || d > best) best = d;
        }
        if (lane < 3) m[lane] = best;
    }
    if (!g.ok) return 2;
    *within = (eps >= m[0] && eps >= m[1] && eps >= m[2]) ? 1 : 0;
    return 0;
}

int transpose_rows(const uint8_t* m, const uint8_t* translation, float out[12]) {
    float r[4][4];
    std::memcpy(r, m, 64);
    float tail[3] = {r[3][0], r[3][1], r[3][2]};
    if (translation) {
        Guard g;
        for (int i = 0; i < 3; i++) tail[i] = g.add(g.in(r[3][i]), g.in(ldf(translation, i * 4)));
        if (!g.ok) return 2;
    }
    for (int col = 0; col < 3; col++) {
        for (int row = 0; row < 3; row++) out[col * 4 + row] = r[row][col];
        out[col * 4 + 3] = tail[col];
    }
    return 0;
}

namespace {
struct Vec3 {
    Guard& g;
    const uint8_t* p;
    float x() { return g.in(ldf(p, 0)); }
    float y() { return g.in(ldf(p, 4)); }
    float z() { return g.in(ldf(p, 8)); }
    // the largest of the three in the guest's pairwise order (a compare that fails picks the second operand)
    float extent() {
        const float a = x(), b = y(), c = z();
        const float xz = a > c ? a : c, yz = b > c ? b : c;
        return a > b ? xz : yz;
    }
    float length() {
        const float a = x(), b = y(), c = z();
        return g.sqrt(g.fma(g.fma(g.mul(a, a), b, b), c, c));
    }
};
}   // namespace

int size_by_mode(const SizeSel& s, const uint8_t* v, float scale, uint32_t* result_bits) {
    Guard g;
    Vec3 w{g, v};
    float r = 0;
    enum { Default, Clamp, Length, ExtentPlus, LengthPlus, SumXY, Raw } how = Default;
    float cap = 0;
    const int32_t m = s.mode;
    if (s.has_flag && s.sel == 1) how = LengthPlus;
    else if (s.has_flag && s.sel == 0) how = ExtentPlus;
    else if (!s.has_cfg) how = Default;
    else if (m == 1) how = Clamp, cap = 10.0f;
    else if (m == 0) how = Clamp, cap = 100.0f;
    else if (m == 2) how = Clamp, cap = 2.0f;
    else if (m == 4) how = Length;
    else if (m == 5) how = ExtentPlus;
    else if (m == 6) how = LengthPlus;
    else if (m == 7) how = SumXY;
    else if (m == 8) how = Raw;
    else how = Default;
    switch (how) {
        case Default: r = g.mul(w.extent(), g.in(scale)); break;
        case Clamp: {
            const float e = w.extent();
            r = g.mul(e > cap ? cap : e, g.in(scale));
            break;
        }
        case Length: r = g.mul(w.length(), g.in(scale)); break;
        case ExtentPlus: r = g.add(w.extent(), g.in(scale)); break;
        case LengthPlus: r = g.add(w.length(), g.in(scale)); break;
        case SumXY: r = g.add(g.add(w.x(), g.in(scale)), w.y()); break;
        case Raw: r = scale; break;
    }
    if (!g.ok) return 2;
    std::memcpy(result_bits, &r, 4);
    return how == Raw ? 1 : 0;
}

int64_t table_index(uint32_t count, uint32_t stride, uint32_t row, uint64_t sel6) {
    const uint32_t col = sel6 < 13 ? (uint32_t)sel6 : 0u;
    const bool valid = count > row && col < stride;
    const int32_t idx = (int32_t)(stride * row + col);
    return valid ? (int64_t)idx : 0;
}

uint32_t table_post(uint32_t bits, uint32_t row, bool replace, uint32_t fallback_bits) {
    const uint32_t mag = bits & 0x7fffffffu;
    const bool neg = (int32_t)bits < 0;
    const bool normal = mag - 0x800000u < 0x7f000000u;
    const bool subnormal = mag - 1u < 0x7fffffu;
    const bool keep = (neg && (normal || subnormal)) || mag == 0x7f800000u;
    if (!keep && row - 6u <= 2u && replace) return fallback_bits;
    return bits;
}

}   // namespace hl::math
