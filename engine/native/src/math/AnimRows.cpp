// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the row-basis kernels of hl/math/AnimRows.h. Lane by lane scalar binary32 under Guard (hl/math/Exact.h).
#include "hl/math/AnimRows.h"

#include <cmath>
#include <cstring>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

constexpr uint32_t kSignBit = 0x80000000u;
inline float neg(float x) { return f32(bits(x) ^ kSignBit); }

// A fused a * b + w rounded once; a sum that cancels exactly is a (positive) zero as Arm gives it, which Guard::fma alone would refuse.
inline float fused(Guard& g, float w, float a, float b) {
    const double p = (double)a * (double)b, s = p + (double)w;
    if (s == 0.0 && ordinary(a) && ordinary(b) && ordinary(w)) return (float)s;
    return g.fma(w, a, b);
}

struct Lanes {
    Guard& g;
    V4 mul(const V4& a, const V4& b) { V4 r; for (int i = 0; i < 4; i++) r.v[i] = g.mul(a.v[i], b.v[i]); return r; }
    V4 mul(const V4& a, float b) { V4 r; for (int i = 0; i < 4; i++) r.v[i] = g.mul(a.v[i], b); return r; }
    V4 add(const V4& a, const V4& b) { V4 r; for (int i = 0; i < 4; i++) r.v[i] = g.add(a.v[i], b.v[i]); return r; }
    V4 sub(const V4& a, const V4& b) { V4 r; for (int i = 0; i < 4; i++) r.v[i] = g.sub(a.v[i], b.v[i]); return r; }
    // acc + a * b (FMLA), acc - a * b (FMLS), each lane fused
    V4 fmla(const V4& acc, const V4& a, const V4& b) { V4 r; for (int i = 0; i < 4; i++) r.v[i] = fused(g, acc.v[i], a.v[i], b.v[i]); return r; }
    V4 fmla(const V4& acc, const V4& a, float b) { V4 r; for (int i = 0; i < 4; i++) r.v[i] = fused(g, acc.v[i], a.v[i], b); return r; }
    V4 fmls(const V4& acc, const V4& a, const V4& b) { V4 r; for (int i = 0; i < 4; i++) r.v[i] = fused(g, acc.v[i], neg(a.v[i]), b.v[i]); return r; }
    V4 fmls(const V4& acc, const V4& a, float b) { V4 r; for (int i = 0; i < 4; i++) r.v[i] = fused(g, acc.v[i], neg(a.v[i]), b); return r; }
};

inline V4 yzx(const V4& a) { return V4{{a.v[1], a.v[2], a.v[0], a.v[3]}}; }
inline V4 zxy(const V4& a) { return V4{{a.v[2], a.v[0], a.v[1], a.v[3]}}; }
inline V4 vneg(const V4& a) { V4 r; for (int i = 0; i < 4; i++) r.v[i] = neg(a.v[i]); return r; }
inline V4 splat(float x) { return V4{{x, x, x, x}}; }

// one lane of FRECPS: 2 - a * b fused
inline float recip_step(Guard& g, float a, float b) { return fused(g, 2.0f, neg(a), b); }

}   // namespace

bool recip_estimate(float x, float& out) {
    const uint32_t u = bits(x), e = (u >> 23) & 255u;
    if (e < 1 || e > 252) return false;
    const uint32_t scaled = 0x100u | ((u >> 15) & 0xffu);
    const uint32_t a = scaled * 2 + 1, b = (1u << 19) / a, r = (b + 1) / 2;
    out = f32((u & kSignBit) | ((253u - e) << 23) | ((r & 0xffu) << 15));
    return true;
}

bool inverse_rows(Guard& g, const V4 r[3], V4 inv[3]) {
    Lanes L{g};
    for (int k = 0; k < 3; k++)
        for (int i = 0; i < 4; i++) g.in(r[k].v[i]);
    if (!g.ok) return false;
    // the triple product terms, lane by lane, and the determinant as the pairwise sum of the four lanes
    V4 t = L.mul(L.mul(r[0], yzx(r[1])), zxy(r[2]));
    const V4 u = L.mul(L.mul(r[0], zxy(r[1])), yzx(r[2]));
    t = L.sub(t, u);
    const float s01 = g.add(t.v[0], t.v[1]), s23 = g.add(t.v[2], t.v[3]);
    const float det = g.add(s01, s23);
    if (!g.ok || is_zero(det)) return false;
    // reciprocal: the estimate and two Newton steps
    float e0;
    if (!recip_estimate(det, e0)) return false;
    float e1 = g.mul(e0, recip_step(g, e0, det));
    const float rcp = g.mul(e1, recip_step(g, e1, det));
    // columns (the transpose; the fourth lane is zero), then the three cross products of them
    const V4 c0{{r[0].v[0], r[1].v[0], r[2].v[0], 0.0f}};
    const V4 c1{{r[0].v[1], r[1].v[1], r[2].v[1], 0.0f}};
    const V4 c2{{r[0].v[2], r[1].v[2], r[2].v[2], 0.0f}};
    const V4 x0 = L.fmls(L.mul(yzx(c1), zxy(c2)), zxy(c1), yzx(c2));
    const V4 x1 = L.fmls(L.mul(yzx(c2), zxy(c0)), zxy(c2), yzx(c0));
    const V4 x2 = L.fmls(L.mul(zxy(c1), yzx(c0)), zxy(c0), yzx(c1));
    inv[0] = L.mul(splat(rcp), x0);
    inv[1] = L.mul(splat(rcp), x1);
    inv[2] = L.mul(splat(rcp), x2);
    return g.ok;
}

bool zero_translation_row(Guard& g, const V4 inv[3], V4& t) {
    Lanes L{g};
    const V4 nz = splat(f32(kSignBit)), pz = splat(0.0f);
    t = L.mul(inv[0], nz);
    t = L.fmls(t, pz, inv[1]);
    t = L.fmls(t, pz, inv[2]);
    return g.ok;
}

bool shifted_translation_row(Guard& g, const V4 inv[3], const float k[3], V4& t) {
    Lanes L{g};
    t = L.mul(vneg(inv[0]), k[0]);
    t = L.fmls(t, inv[1], k[1]);
    t = L.fmls(t, inv[2], k[2]);
    return g.ok;
}

bool sincos3(Guard& g, const float a[3], const EvenPoly& sp, const EvenPoly& cp, float s[3], float c[3]) {
    const float inv_two_pi = f32(0x3e22f983u), neg_two_pi = f32(0xc0c90fdbu), half_pi = f32(0x3fc90fdbu), pi = f32(0x40490fdbu);
    const float neg_half_pi = f32(0xbfc90fdbu), neg_pi = f32(0xc0490fdbu);
    for (int k = 0; k < 3; k++) {
        // reduce to [-pi, pi], then fold into [-pi/2, pi/2]
        const float n = std::nearbyint(g.mul(a[k], inv_two_pi));
        float x = fused(g, a[k], neg_two_pi, n);
        const bool hi = x > half_pi;
        const float folded_hi = g.sub(pi, x);
        x = hi ? folded_hi : x;
        const bool lo = neg_half_pi > x;
        const float folded_lo = g.sub(neg_pi, x);
        x = lo ? folded_lo : x;
        const bool cos_positive = !hi && !lo;
        const float x2 = g.mul(x, x);
        auto poly = [&](const EvenPoly& p) {
            float q = fused(g, p.c[0], neg(x2), p.lead);   // c0 - x2 * lead
            q = fused(g, neg(p.c[1]), x2, q);
            q = fused(g, p.c[2], x2, q);
            q = fused(g, neg(p.c[3]), x2, q);
            return fused(g, 1.0f, x2, q);
        };
        s[k] = g.mul(x, poly(sp));
        const float cv = poly(cp);
        c[k] = cos_positive ? cv : neg(cv);
        if (!g.ok) return false;
    }
    return g.ok;
}

bool rotation_rows(Guard& g, const float s[3], const float c[3], const float scale[3], V4 rows[3]) {
    Lanes L{g};
    const float sx = s[0], sy = s[1], sz = s[2], cx = c[0], cy = c[1], cz = c[2];
    // row 0: (cy cz, cy sz, -sy)
    rows[0] = L.mul(L.mul(V4{{cy, cy, sy, 0.0f}}, V4{{cz, sz, -1.0f, 0.0f}}), scale[0]);
    const V4 a = L.mul(V4{{sy, sy, cy, 0.0f}}, V4{{cz, sz, 1.0f, 0.0f}});
    const V4 sc{{sz, cz, 0.0f, 0.0f}};
    // row 1: a * sx + (sc * cx) * (-1, 1, 0, 0)
    const V4 w1 = L.mul(L.mul(sc, cx), V4{{-1.0f, 1.0f, 0.0f, 0.0f}});
    rows[1] = L.mul(L.add(L.mul(a, sx), w1), scale[1]);
    // row 2: a * cx + (sc * sx) * (1, -1, 0, 0)
    const V4 w2 = L.mul(L.mul(sc, sx), V4{{1.0f, -1.0f, 0.0f, 0.0f}});
    rows[2] = L.mul(L.add(L.mul(a, cx), w2), scale[2]);
    return g.ok;
}

int anchor_offset(const AnchorArgs& a, float out[3]) {
    Guard g;
    const float unit = f32(0x3c23d70au);
    float m = g.mul(g.in(a.base_scale), unit);
    m = g.mul(g.in(a.dt), m);
    if (!a.rotate) {
        float r[3];
        for (int i = 0; i < 3; i++) r[i] = g.mul(m, g.in(a.v[i]));
        if (!g.ok) return 2;
        std::memcpy(out, r, 12);
        return 0;
    }
    Lanes L{g};
    V4 q[3], qt;
    if (!inverse_rows(g, a.basis, q) || !zero_translation_row(g, q, qt)) return 2;
    float deg[3], s[3], c[3];
    const float to_rad = f32(0x3c8efa35u);
    for (int i = 0; i < 3; i++)
        deg[i] = g.mul(fused(g, g.in(a.ang_base[i]), g.in(a.ang_mul0[i]), g.in(a.ang_mul1[i])), to_rad);
    float scale[3];
    for (int i = 0; i < 3; i++) scale[i] = g.in(a.scale[i]);
    if (!g.ok || !sincos3(g, deg, a.sin_poly, a.cos_poly, s, c)) return 2;
    V4 rows[3], n[3], nt;
    if (!rotation_rows(g, s, c, scale, rows) || !inverse_rows(g, rows, n)) return 2;
    for (int i = 0; i < 3; i++) g.in(a.shift[i]);
    if (!g.ok || !shifted_translation_row(g, n, a.shift, nt)) return 2;
    // the vector through the first inverse (as a point), then through the second
    V4 w = L.mul(q[0], g.in(a.v[0]));
    w = L.fmla(w, q[1], g.in(a.v[1]));
    w = L.fmla(w, q[2], g.in(a.v[2]));
    w = L.add(w, qt);
    V4 o = L.mul(n[0], w.v[0]);
    o = L.fmla(o, n[1], w.v[1]);
    o = L.fmla(o, n[2], w.v[2]);
    o = L.add(o, nt);
    float r[3];
    for (int i = 0; i < 3; i++) r[i] = g.mul(m, o.v[i]);
    if (!g.ok) return 2;
    std::memcpy(out, r, 12);
    return 0;
}


namespace {
// the product of three scalar lanes with the three basis rows: c0 * r0, then fused c1 * r1 and c2 * r2
V4 combine(Lanes& L, const V4 c[3], const float r[3]) {
    V4 t = L.mul(c[0], r[0]);
    t = L.fmla(t, c[1], r[1]);
    return L.fmla(t, c[2], r[2]);
}
inline void put(uint8_t* out, size_t off, const void* p, size_t n) { std::memcpy(out + off, p, n); }
inline void putf(uint8_t* out, size_t off, float f) { std::memcpy(out + off, &f, 4); }
}   // namespace

int build_record(const RecordArgs& a, uint8_t out[0x1d0]) {
    Guard g;
    Lanes L{g};
    V4 cr[4];
    for (int k = 0; k < 4; k++) {
        std::memcpy(cr[k].v, a.c70 + 16 * k, 16);
        for (int i = 0; i < 4; i++) g.in(cr[k].v[i]);
    }
    float sc[3], deg[3], raw2[3];
    const float to_rad = f32(0x3c8efa35u);
    for (int i = 0; i < 3; i++) {
        sc[i] = g.in(a.scale[i]);
        deg[i] = g.mul(fused(g, g.in(a.a_base[i]), g.in(a.a_mul0[i]), g.in(a.a_mul1[i])), to_rad);
        raw2[i] = fused(g, g.in(a.b_base[i]), g.in(a.b_mul0[i]), g.in(a.b_mul1[i]));
    }
    float s[3], c[3];
    if (!g.ok || !sincos3(g, deg, a.sin_poly, a.cos_poly, s, c)) return 2;
    const float one[3] = {1.0f, 1.0f, 1.0f};
    V4 rs[3], ru[3];
    if (!rotation_rows(g, s, c, sc, rs) || !rotation_rows(g, s, c, one, ru)) return 2;
    // the scaled rows and the angle set 2 carried through the three basis rows
    const V4 p0 = combine(L, cr, rs[0].v), p1 = combine(L, cr, rs[1].v), p2 = combine(L, cr, rs[2].v);
    const V4 sh = combine(L, cr, raw2);
    V4 t = L.add(cr[3], sh);
    t.v[3] = 1.0f;
    if (!g.ok) return 2;
    uint8_t rec[0x1d0] = {};
    put(rec, 0x00, p0.v, 16); put(rec, 0x10, p1.v, 16); put(rec, 0x20, p2.v, 16); put(rec, 0x30, t.v, 16);
    put(rec, 0x40, a.c70, 0x30);
    V4 v = cr[3]; v.v[3] = 1.0f; put(rec, 0x70, v.v, 16);
    put(rec, 0x80, a.c270, 0x30);
    std::memcpy(v.v, a.c270 + 0x30, 16); v.v[3] = 1.0f; put(rec, 0xb0, v.v, 16);
    put(rec, 0xc0, rs[0].v, 16); put(rec, 0xd0, rs[1].v, 16); put(rec, 0xe0, rs[2].v, 16);
    const V4 r2{{raw2[0], raw2[1], raw2[2], 1.0f}};
    put(rec, 0xf0, r2.v, 16);
    put(rec, 0x100, ru[0].v, 16); put(rec, 0x110, ru[1].v, 16); put(rec, 0x120, ru[2].v, 16);
    put(rec, 0x130, r2.v, 16);
    put(rec, 0x140, a.c2b0, 12); putf(rec, 0x14c, a.pe4);
    putf(rec, 0x150, a.scale[0]); putf(rec, 0x154, a.scale[1]); putf(rec, 0x158, a.scale[2]); putf(rec, 0x15c, a.pdc);
    put(rec, 0x160, a.c300, 12); putf(rec, 0x16c, a.pe0);
    put(rec, 0x170, a.c320, 16);
    for (int i = 0; i < 8; i++) putf(rec, 0x180 + 4 * i, 1.0f);
    putf(rec, 0x1a0, a.pd4); putf(rec, 0x1a4, a.pd8);   // 0x1a8..0x1af stay zero
    put(rec, 0x1b0, a.c330, 12);                        // 0x1bc..0x1bf stay zero
    put(rec, 0x1c0, a.o_ea0, 12);                       // 0x1cc..0x1cf stay zero
    std::memcpy(out, rec, 0x1d0);
    return 0;
}

}   // namespace hl::math
