// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the projected-box fit of 0x80733be0 (hl/math/FrustumFit.h). Our own formulation of the game's arithmetic: every operation is
// the guest's, in the guest's order and with its fused forms, because the range is built from sums whose bits depend on which product is fused into
// which sum. The nesting was recovered by reading the guest's dataflow (a local symbolic pass) and is checked against the game's own function by
// tests/test_fit_oracle.py. Exact rules: hl/math/ArmOps.h.
#include "hl/math/FrustumFit.h"

#include <cmath>
#include <cstring>
#include <vector>

#include "hl/math/ArmOps.h"

namespace hl::math {

namespace {

using namespace armops;

constexpr uint64_t kModeTable = 0x84ca2d48ULL;   // pointer to the mode words
constexpr uint64_t kDepthPtr = 0x84ca5858ULL;    // pointer to the int that picks the constant row
constexpr uint64_t kRowA = 0x83e40490ULL, kRowB = 0x83e40ba0ULL;   // the constant row (four floats) for that int == 1, and for any other
constexpr size_t kMaxPoints = 1u << 16;

struct Inputs {
    float m[12];        // the affine block: three rows of {x, y, z, constant} as the game stores them (rows of 4 floats)
    float p[16];        // the projective block: rows P0, P1, P2 (x, y, z) and P3 (w), each {x, y, z, constant}
    float c12c;         // the half-size of the pixel margin (flag mode)
    uint32_t mode;      // 1 or 2 (0 is declined)
    bool flag;          // mode 2 and byte +0x614 bit 0
    int32_t gridW, gridH;   // the two ints at pair (read only in the flag mode)
    float row[4];       // the constant row
    bool fz;
    std::vector<float>* pts;    // x, y, z per point
};

// floor of a float as the game does it: FCVTZS, then one less when the value is negative and not whole
float floor_via_cvt(float v) {
    const int32_t t = cvtzs(v);
    const float tf = (float)t;
    const uint32_t w = (uint32_t)t - ((v != tf && v < 0.0f) ? 1u : 0u);
    return (float)(int32_t)w;
}

template <class P>
bool fit_run(Ops<P>& o, const Inputs& in, FitOut& out) {
    float m[12], q[16];
    for (int i = 0; i < 12; i++) m[i] = o.in(in.m[i]);
    for (int i = 0; i < 16; i++) q[i] = o.in(in.p[i]);
    const float* P0 = q;
    const float* P1 = q + 4;
    const float* P2 = q + 8;
    const float* P3 = q + 12;

    // the range of the projected points (the guest starts the minima at the largest float and the maxima at its negative)
    float mn[3] = {f32(0x7f7fffffu), f32(0x7f7fffffu), f32(0x7f7fffffu)};
    float mx[3] = {f32(0xff7fffffu), f32(0xff7fffffu), f32(0xff7fffffu)};
    const float* v = in.pts->data();
    const size_t n = in.pts->size() / 3;
    for (size_t i = 0; i < n; i++, v += 3) {
        const float x = o.in(v[0]), y = o.in(v[1]), z = o.in(v[2]);
        // the affine block (a 3x4 whose rows are m[0..3], m[4..7], m[8..11]): y's term first, x fused in, z fused in, the constant added
        const float X = o.add(m[3], o.fmadd(m[2], z, o.fmadd(m[0], x, o.mul(y, m[1]))));
        const float Y = o.add(m[7], o.fmadd(m[6], z, o.fmadd(m[4], x, o.mul(y, m[5]))));
        const float Z = o.add(m[11], o.fmadd(m[10], z, o.fmadd(m[8], x, o.mul(y, m[9]))));
        // the projective block: the w row first, then each coefficient is divided by w on its own
        const float W = o.add(P3[3], o.fmadd(P3[2], Z, o.fmadd(P3[0], X, o.mul(P3[1], Y))));
        float r[3];
        const float* rows[3] = {P0, P1, P2};
        for (int k = 0; k < 3; k++) {
            const float* c = rows[k];
            const float c0 = o.div(c[0], W), c1 = o.div(c[1], W), c2 = o.div(c[2], W), c3 = o.div(c[3], W);
            r[k] = o.add(c3, o.fmadd(c2, Z, o.fmadd(c0, X, o.mul(Y, c1))));
        }
        if (!o.ok()) return false;
        for (int k = 0; k < 3; k++) {
            if (mn[k] > r[k]) mn[k] = r[k];
            if (mx[k] < r[k]) mx[k] = r[k];
        }
    }
    if (!o.ok()) return false;
    out.store = 0;
    if (mn[0] > mx[0] || mn[1] > mx[1] || mn[2] > mx[2]) return true;   // no points: the function returns having stored nothing

    const float dx = o.sub(mx[0], mn[0]), dy = o.sub(mx[1], mn[1]), dz = o.sub(mx[2], mn[2]);
    float minx = mn[0], maxx = mx[0], miny = mn[1], maxy = mx[1];
    const float one = 1.0f;
    const float dxp = dx > 0.0f ? dx : one, dyp = dy > 0.0f ? dy : one, dzp = dz > 0.0f ? dz : one;
    float rect[4] = {0.0f, 0.0f, one, one};
    if (in.flag) {
        // the range widened to a square margin around its centre, and the unit coordinates of the old range inside the new
        const float half = 0.5f;
        const float cx = o.mul(o.add(mx[0], mn[0]), half), cy = o.mul(o.add(mx[1], mn[1]), half);
        const float hh = o.mul(o.in(in.c12c), half);
        const float nminx = o.sub(cx, hh), nminy = o.sub(cy, hh), nmaxx = o.add(cx, hh), nmaxy = o.add(cy, hh);
        rect[0] = o.div(o.sub(minx, nminx), dxp);
        rect[1] = o.div(o.sub(miny, nminy), dyp);
        rect[2] = o.div(dx, dxp);
        rect[3] = o.div(dy, dyp);
        minx = nminx; maxx = nmaxx; miny = nminy; maxy = nmaxy;
    }
    const float two = 2.0f;
    const float sx = o.div(minx, dxp), sy = o.div(miny, dyp), sz = o.div(mn[2], dzp);
    const float ex = o.div(f32(bits(maxx) ^ 0x80000000u), dxp), ey = o.div(f32(bits(maxy) ^ 0x80000000u), dyp), ez = o.div(f32(bits(mx[2]) ^ 0x80000000u), dzp);
    float ty = o.sub(ey, sy);
    const float two_x = o.div(two, dxp);
    float tx = o.sub(ex, sx);
    const float two_y = o.div(two, dyp);
    const float tz = o.sub(ez, sz);
    const float two_z = o.div(two, dzp);
    if (in.flag) {
        // the translation snapped to the pixel grid of the two ints
        const float hW = o.mul((float)in.gridW, 0.5f), hH = o.mul((float)in.gridH, 0.5f);
        const float px = o.mul(hW, tx), py = o.mul(hH, ty);
        if (!o.ok()) return false;
        tx = o.div(floor_via_cvt(px), hW);
        ty = o.div(floor_via_cvt(py), hH);
    }
    if (!o.ok()) return false;

    // the fit matrix: rows of the projective block combined with the scale-and-bias columns; every product the guest forms with a zero lane is formed here too
    const float zero = 0.0f;
    const float c5[4] = {two_x, zero, zero, tx};   // the x column
    const float c2[4] = {zero, two_y, zero, ty};   // the y column
    float V6[4], V3[4], V5[4], V2[4], V0[4];
    for (int i = 0; i < 4; i++) {
        V6[i] = o.fma(o.fma(o.fma(o.mul(P0[i], c5[0]), P1[i], c5[1]), P2[i], c5[2]), P3[i], c5[3]);
        V3[i] = o.fma(o.fma(o.fma(o.mul(P0[i], c2[0]), P1[i], c2[1]), P2[i], c2[2]), P3[i], c2[3]);
        V5[i] = o.fma(o.mul(P0[i], zero), zero, P1[i]);   // 0 * P0 + 0 * P1
        V2[i] = V5[i];
        V5[i] = o.fma(V5[i], zero, P2[i]);                // + 0 * P2
        V2[i] = o.fma(V2[i], P2[i], two_z);               // + P2 * (2 / dz)
        V2[i] = o.fma(V2[i], P3[i], tz);                  // + P3 * tz
        V0[i] = o.add(P3[i], V5[i]);
    }
    const float* K = in.row;
    float R5[4], R16[4], R6[4], R7[4], R0[4];
    for (int i = 0; i < 4; i++) {
        R5[i] = V6[i];
        R7[i] = o.mul(V6[i], zero);
        R6[i] = o.mul(V6[i], K[0]);
        R6[i] = o.fma(R6[i], V3[i], K[1]);
        R16[i] = o.add(V3[i], R7[i]);
        R7[i] = o.fma(R7[i], zero, V3[i]);
        R5[i] = o.fma(R5[i], zero, V3[i]);
        R6[i] = o.fma(R6[i], V2[i], K[2]);
        R16[i] = o.fma(R16[i], zero, V2[i]);
        R7[i] = o.fma(R7[i], zero, V2[i]);
        R5[i] = o.fma(R5[i], zero, V2[i]);
        R6[i] = o.fma(R6[i], V0[i], K[3]);
        R16[i] = o.fma(R16[i], zero, V0[i]);
        R5[i] = o.fma(R5[i], zero, V0[i]);
        R0[i] = o.add(V0[i], R7[i]);
    }
    if (!o.ok()) return false;
    out.store = 1;
    std::memcpy(out.rect, rect, sizeof rect);
    std::memcpy(out.block, in.m, 12 * sizeof(float));
    std::memcpy(out.block + 12, R5, 16);
    std::memcpy(out.block + 16, R16, 16);
    std::memcpy(out.block + 20, R6, 16);
    std::memcpy(out.block + 24, R0, 16);
    return true;
}

bool overlaps(uint64_t a, uint64_t an, uint64_t b, uint64_t bn) { return a < b + bn && b < a + an; }

}   // namespace

int frustum_fit(const FitMem& mem, uint64_t rec, uint32_t idx, uint64_t pair, bool fz, FitOut& out) {
    auto rd = [&](uint64_t a, void* p, uint64_t n) { return mem.read(mem.ctx, a, p, n) != 0; };
    uint64_t table = 0;
    if (!rd(kModeTable, &table, 8)) return FIT_READ;
    uint32_t mode = 0;
    if (!rd(idx < 3 ? table + 4ull * idx : table, &mode, 4)) return FIT_READ;
    if (mode == 0) return FIT_MODE0;
    static thread_local std::vector<float> pts;
    pts.clear();
    Inputs in{};
    in.fz = fz;
    in.pts = &pts;
    in.mode = mode;
    uint8_t b614 = 0;
    uint32_t sel = 0;
    uint8_t blk[0x70];
    if (!rd(rec + 0x158, blk, 0x70) || !rd(rec + 0xc8, &sel, 4)) return FIT_READ;
    std::memcpy(in.m, blk, 48);
    std::memcpy(in.p, blk + 0x30, 64);
    // the vertex source: a record of {limit, pointer array, count}; count below one (signed) means nothing to do
    const uint64_t S = rec + 0x98 + (sel < 2 ? (uint64_t)sel * 0x18 : 0);
    uint32_t count = 0, limit = 0;
    uint64_t arr = 0;
    if (!rd(S + 0x10, &count, 4)) return FIT_READ;
    out.store = 0;
    out.total = false;
    if ((int32_t)count < 1) return FIT_ANSWERED;
    if (!rd(S, &limit, 4) || !rd(S + 8, &arr, 8)) return FIT_READ;
    for (uint64_t i = 0; i < count; i++) {
        uint64_t sub = 0;
        if (!rd(arr + 8ull * (i < limit ? i : 0), &sub, 8)) return FIT_READ;
        uint32_t cnt2 = 0, lim2 = 0;
        uint64_t vp = 0;
        if (!rd(sub + 0x10, &cnt2, 4)) return FIT_READ;
        if ((int32_t)cnt2 < 1) continue;
        if (!rd(sub, &lim2, 4) || !rd(sub + 8, &vp, 8)) return FIT_READ;
        if (pts.size() / 3 + cnt2 > kMaxPoints) return FIT_BIG;
        for (uint64_t k = 0; k < cnt2; k++) {
            float v3[3];
            if (!rd(vp + 12ull * (k < lim2 ? k : 0), v3, 12)) return FIT_READ;
            pts.insert(pts.end(), v3, v3 + 3);
        }
    }
    if (mode == 2) {
        if (!rd(rec + 0x614, &b614, 1)) return FIT_READ;
        in.flag = (b614 & 1u) != 0;
    }
    if (in.flag) {
        if (!rd(rec + 0x12c, &in.c12c, 4) || !rd(pair, &in.gridW, 4) || !rd(pair + 4, &in.gridH, 4)) return FIT_READ;
    }
    // the constant row, picked by the int the pointer designates
    uint64_t dp = 0;
    int32_t dv = 0;
    if (!rd(kDepthPtr, &dp, 8) || !rd(dp, &dv, 4) || !rd(dv == 1 ? kRowA : kRowB, in.row, 16)) return FIT_READ;
    // the stores (the rectangle, then the block) against bytes the guest reads after them
    const uint64_t w1 = rec + 0x618, w2 = rec + 0x238;
    if (overlaps(w1, 16, kDepthPtr, 8) || overlaps(w2, 0x70, kDepthPtr, 8) || overlaps(w1, 16, dp, 4) || overlaps(w2, 0x70, dp, 4) ||
        overlaps(w1, 16, dv == 1 ? kRowA : kRowB, 16) || overlaps(w2, 0x70, dv == 1 ? kRowA : kRowB, 16))
        return FIT_OVERLAP;
    {
        Ops<Fast> o;
        if (fit_run(o, in, out)) return FIT_ANSWERED;
    }
    Ops<Total> o;
    o.fz = fz;
    if (fit_run(o, in, out)) {
        out.total = true;
        return FIT_ANSWERED;
    }
    return FIT_VALUE;
}

}   // namespace hl::math
