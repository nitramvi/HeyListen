// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the pair updater's arithmetic stretches (hl/physics/PairKernels.h).
#include "hl/physics/PairKernels.h"

#include <cstring>

#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::physics {
using namespace hl::math;

namespace {

// FCVTZS of an ordinary float, with Arm's saturation; `ioc` set when the value was out of range (Arm's invalid-operation flag)
int32_t cvt(float f, bool& ioc) {
    if (f >= 2147483648.0f || f < -2147483648.0f) ioc = true;
    return cvtzs(f);
}
uint16_t sat_u16(int32_t v) { return v < 0 ? 0 : v > 65535 ? 65535 : uint16_t(v); }
float hi_half(uint16_t h) { return f32(uint32_t(h) << 16); }

}   // namespace

bool rel_frame(const float* a, const float* b, float out[4][4]) {
    Guard g;
    // the first frame's columns (lane 3 of each is the stand-in the guest's lane shuffles leave there)
    float col[3][4];
    for (int i = 0; i < 3; i++) {
        col[i][0] = a[0 * 4 + i];
        col[i][1] = a[1 * 4 + i];
        col[i][2] = a[2 * 4 + i];
    }
    col[0][3] = a[2 * 4 + 1];
    col[1][3] = a[2 * 4 + 3];
    col[2][3] = a[2 * 4 + 3];
    for (int r = 0; r < 3; r++)
        for (int l = 0; l < 4; l++) g.in(col[r][l]);
    float s[4][4];   // the four vectors the columns are applied to
    std::memcpy(s[0], b + 0, 16);
    std::memcpy(s[1], b + 4, 16);
    std::memcpy(s[2], b + 8, 16);
    for (int l = 0; l < 4; l++) {
        g.in(b[12 + l]);
        g.in(a[12 + l]);
    }
    const float dx = g.sub(g.in(b[16]), g.in(a[16])), dy = g.sub(g.in(b[17]), g.in(a[17])), dz = g.sub(g.in(b[18]), g.in(a[18]));
    g.in(b[19]);
    g.in(a[19]);
    for (int l = 0; l < 4; l++) {
        const float shift[4] = {dx, dy, dz, dz};
        s[3][l] = g.add(g.sub(b[12 + l], a[12 + l]), shift[l]);
    }
    for (int v = 0; v < 4; v++) {
        for (int l = 0; l < 4; l++) g.in(s[v][l]);
        for (int l = 0; l < 4; l++) {
            const float t0 = g.mul(col[0][l], s[v][0]);
            const float t1 = g.mul(col[1][l], s[v][1]);
            const float t2 = g.mul(col[2][l], s[v][2]);
            out[v][l] = g.add(t2, g.add(t0, t1));
        }
    }
    return g.ok;
}

bool box_reach(const uint8_t q[4], const float pair[2], const float abs_tab[4], const float u[4], const float v[4], int32_t base0,
               int32_t base1, int32_t& lo, int32_t& hi, bool& ioc) {
    Guard g;
    float scaled[4];
    for (int i = 0; i < 4; i++) scaled[i] = g.mul(g.in(pair[i & 1]), float(int32_t(q[i]) - 127));
    float uu[4], vv[4];
    for (int i = 0; i < 4; i++) {
        g.in(abs_tab[i]);
        vv[i] = g.mul(g.in(v[i]), scaled[i]);
        const float us = g.mul(g.in(u[i]), scaled[i]);
        uu[i] = g.add(g.mul(fabs_bits(u[i]), abs_tab[i]), us);
    }
    const float sum_lo = g.add(g.add(uu[0], uu[1]), uu[2]);
    const float sum_hi = g.add(g.add(vv[0], vv[1]), vv[2]);
    if (!g.ok) return false;
    bool sat = false;
    lo = int32_t(uint32_t(cvt(sum_lo, sat)) + uint32_t(base0));
    hi = int32_t(uint32_t(cvt(sum_hi, sat)) + uint32_t(base1));
    ioc = sat;
    return true;
}

bool timer_clamp(uint16_t t_old, int32_t lo, int32_t hi, uint16_t& out) {
    const int32_t t = int32_t(uint32_t(t_old) - uint32_t(lo));
    const bool keep = t > hi && t > 0;
    out = keep ? uint16_t(t) : uint16_t(0);
    return keep;
}

bool life_min(uint16_t ha, uint16_t hb, float ea, float eb, float k0, float k1, uint16_t& out, bool& ioc) {
    Guard g;
    const float x = g.mul(g.in(ea), g.in(hi_half(ha)));
    const float y = g.mul(g.in(eb), g.in(hi_half(hb)));
    const float m = fmin(x, y);
    const float r0 = g.mul(m, g.in(k0)), r1 = g.mul(m, g.in(k1));
    if (!g.ok) return false;
    bool sat = false;
    out = sat_u16(cvt(r0, sat));
    cvt(r1, sat);
    ioc = sat;
    return true;
}

bool life_max(uint16_t ha, uint16_t hb, float k0, float k1, int32_t isum, uint16_t& out, bool& ioc) {
    Guard g;
    const float m = fmax(g.in(hi_half(ha)), g.in(hi_half(hb)));
    const float fs = float(isum);
    const float r0 = g.add(g.mul(m, g.in(k0)), fs), r1 = g.add(g.mul(m, g.in(k1)), fs);
    if (!g.ok) return false;
    bool sat = false;
    out = sat_u16(cvt(r0, sat));
    cvt(r1, sat);
    ioc = sat;
    return true;
}

}   // namespace hl::physics
