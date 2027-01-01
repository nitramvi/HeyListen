// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the P21 kernel (hl/math/MaskKernels.h). The decisions and their order are those of the guest; the bodies
// are written as the three tests they make (the object's two planes, the box of the bit-3 path, and the masks).
#include "hl/math/MaskKernels.h"

#include <cstring>

#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

bool rd(const HlB2P21Mem& m, uint64_t a, void* p, uint64_t n) { return m.read(m.ctx, a, p, n) != 0; }

float ldf(const uint8_t* b, uint32_t off) {
    float f;
    std::memcpy(&f, b + off, 4);
    return f;
}

bool overlaps(uint64_t a, uint64_t an, uint64_t b, uint64_t bn) { return a < b + bn && b < a + an; }

// the guest's masks of the record word for index idx: index 0 clears bits 0 and 1, any other index clears its own bit
uint32_t index_mask(uint32_t idx) { return idx == 0 ? 0xfffffffcu : ~(1u << (idx & 31u)); }

// the largest of the four lanes, as fmaxv (FMAX of ordinary values: +0 above -0)
float max4(const float* v) { return fmax(fmax(v[0], v[1]), fmax(v[2], v[3])); }


// FRECPE of a binary32 (Arm's table algorithm, round to nearest): ordinary non-zero inputs whose estimate is a normal number only
bool recip_estimate(uint32_t x, uint32_t& out) {
    const uint32_t e = (x >> 23) & 0xffu;
    if (e == 0 || e == 0xffu) return false;   // zero, subnormal, infinity, NaN
    const int ue = (int)e - 127;
    if (ue > 125) return false;               // the estimate would be subnormal
    const uint32_t index = ((x & 0x7fffffu) | 0x800000u) >> 15;   // the top eight bits with the hidden one: 128..255
    const uint32_t q = index * 2 + 1;
    const uint32_t est = (uint8_t)((((1u << 19) / q) + 1) / 2);
    const int re = -(ue + 1);
    out = (x & 0x80000000u) | ((uint32_t)(re + 127) << 23) | (est << 15);
    return true;
}

// FCVTZS Wd, Sn: toward zero, saturating (the caller has checked the value is ordinary)
int32_t cvtzs(float v) {
    if (v >= 2147483648.0f) return 0x7fffffff;
    if (v <= -2147483648.0f) return (int32_t)0x80000000u;
    return (int32_t)v;
}

struct Occlusion {   // what the guest's occlusion branch decides
    bool clear_idx = false;   // the mask word loses the index bit
    bool or_bits = false;     // rec + 0x30 gets `bits` ORed in
    uint32_t bits = 0;
};

// The occlusion branch (flags bit 4, occlusion object `occ` non-null), mode 0: the guest's order of arithmetic differs from the plain path
// (the scalar row of each plane starts from the y product). Returns 0, or a HL_B2P21_* decline code.
int occlusion_branch(const HlB2P21Mem& m, Guard& g, uint64_t occ, uint64_t obj, float s, float r, const float p[3], float tObj,
                     Occlusion& res) {
    const float d_rs = g.sub(r, s);
    if (tObj > d_rs) { res.clear_idx = true; return 0; }
    uint8_t P[32], G[64];
    if (!rd(m, obj + 0xa8, P, 32) || !rd(m, obj + 8, G, 64)) return HL_B2P21_READ;
    float dist[2];
    for (uint32_t l = 0; l < 2; l++) {   // plane l: f0..f3 at +16 l (the y product first, then x, z, and the constant)
        const float f0 = g.in(ldf(P, 16 * l + 0)), f1 = g.in(ldf(P, 16 * l + 4)), f2 = g.in(ldf(P, 16 * l + 8)), f3 = g.in(ldf(P, 16 * l + 12));
        float t = g.mul(f1, p[1]);
        t = g.fma(t, f0, p[0]);
        t = g.fma(t, f2, p[2]);
        dist[l] = g.add(t, f3);
    }
    float v[4];
    for (uint32_t l = 0; l < 4; l++) {
        const float a0 = g.in(ldf(G, 16 * l + 0)), a1 = g.in(ldf(G, 16 * l + 4)), a2 = g.in(ldf(G, 16 * l + 8)), a3 = g.in(ldf(G, 16 * l + 12));
        float t = g.mul(a0, dist[0]);
        t = g.fma(t, a1, dist[1]);
        t = g.fma(t, a2, s);
        v[l] = g.sub(t, a3);
    }
    if (!g.ok) return HL_B2P21_VALUE;
    if (!(max4(v) < r)) { res.clear_idx = true; return 0; }
    // the occlusion test proper
    const float s8 = g.sub(-s, r);
    float f6a0;
    uint8_t mode;
    if (!rd(m, occ + 0x6a0, &f6a0, 4) || !rd(m, occ + 0x6de, &mode, 1)) return HL_B2P21_READ;
    g.in(f6a0);
    if (!g.ok) return HL_B2P21_VALUE;
    if (s8 < f6a0) return 0;               // nothing to decide
    if (mode != 0) return HL_B2P21_OCCLUSION;   // modes 1 and 2 call translated fillers (declined); other values skip them (declined too)
    float f5c8;
    float sc[4];   // +0x5d4: scale x, scale y, offset x, offset y
    uint16_t Wd = 0, Hd = 0;
    uint32_t w0 = 0;
    int8_t lev = 0;
    if (!rd(m, occ + 0x5c8, &f5c8, 4) || !rd(m, occ + 0x5d4, sc, 16) || !rd(m, occ + 0x5d0, &Wd, 2) || !rd(m, occ + 0x5d2, &Hd, 2) ||
        !rd(m, occ, &w0, 4) || !rd(m, occ + 0x6da, &lev, 1))
        return HL_B2P21_READ;
    g.in(f5c8);
    for (float f : sc) g.in(f);
    const float mx = f5c8 > s8 ? f5c8 : s8;
    uint32_t r0, r1;
    const float c0 = g.sub(dist[0], r), c1 = g.add(r, dist[0]), c2 = g.add(r, dist[1]), c3 = g.sub(dist[1], r);
    if (!g.ok || !recip_estimate(bits(d_rs), r0) || !recip_estimate(bits(mx), r1)) return HL_B2P21_VALUE;
    const float rc0 = f32(r0), rc1 = f32(r1);
    const float xmax = fmax(g.mul(rc0, c1), g.mul(rc1, c1)), ymax = fmax(g.mul(rc0, c2), g.mul(rc1, c2));
    const float xmin = fmin(g.mul(rc0, c0), g.mul(rc1, c0)), ymin = fmin(g.mul(rc0, c3), g.mul(rc1, c3));
    const float hx = g.fma(sc[2], xmax, sc[0]), hy = g.fma(sc[3], ymax, sc[1]);
    const float lx = g.fma(sc[2], xmin, sc[0]), ly = g.fma(sc[3], ymin, sc[1]);
    if (!g.ok) return HL_B2P21_VALUE;
    const int32_t hiX = cvtzs(hx), hiY = cvtzs(hy), loX = cvtzs(lx), loY = cvtzs(ly);
    const int32_t h = (int32_t)Hd;
    int32_t bx0 = loX < 0 ? 0 : loX;
    int32_t by0 = (int32_t)((uint32_t)h - (uint32_t)hiY);
    if (by0 < 0) by0 = 0;
    int32_t bx1 = hiX < (int32_t)Wd ? hiX : (int32_t)Wd;
    int32_t by1 = (int32_t)((uint32_t)h - (uint32_t)loY);
    if (!(by1 < h)) by1 = h;

    uint32_t w8 = ((w0 >> 1) & 1u) ? 0u : 1u;
    bool done = false;   // the walk ended in a "nothing" (go to the final test with w8 as it is)
    if (lev >= 0) {
        uint32_t cnt14 = 0, cnt16 = 0;
        uint64_t tab15 = 0, cells = 0;
        if (!rd(m, occ + 0x6c0, &cnt14, 4) || !rd(m, occ + 0x6c8, &tab15, 8) || !rd(m, occ + 0x6b0, &cnt16, 4) || !rd(m, occ + 0x6b8, &cells, 8))
            return HL_B2P21_READ;
        for (int32_t L = lev; L >= 0 && !done; L--) {
            const int sh = L + 1;
            const int32_t ya = by0 >> sh, yb = by1 >> sh;
            if (ya > yb) { done = true; break; }
            const int32_t xa = bx0 >> sh, xb = bx1 >> sh;
            const uint32_t slot = (uint32_t)L < cnt14 ? (uint32_t)L : 0u;
            if (xa > xb) { done = true; break; }
            uint16_t stride = 0, off = 0;
            if (!rd(m, tab15 + (uint64_t)slot * 6, &stride, 2) || !rd(m, tab15 + (uint64_t)slot * 6 + 4, &off, 2)) return HL_B2P21_READ;
            const uint32_t count = (uint32_t)(xb - xa) + 1u;
            uint32_t row_start = (uint32_t)ya * (uint32_t)stride + (uint32_t)xa + (uint32_t)off;
            bool found = false;
            for (int32_t y = ya;; y++) {
                uint32_t idx = row_start;
                for (uint32_t k = 0; k < count && !found; k++, idx++) {
                    const uint32_t w20 = idx < cnt16 ? idx : 0u;
                    const uint64_t cell = cells + (uint64_t)((int64_t)(int32_t)w20 * 12);
                    uint8_t cb[12];
                    if (!rd(m, cell, cb, 12)) return HL_B2P21_READ;
                    const float d0 = g.in(ldf(cb, 0));
                    if (!g.ok) return HL_B2P21_VALUE;
                    if (s8 < d0) return 0;            // occluded at this cell: the guest leaves with nothing
                    if (cb[8] & 3u) { found = true; break; }
                    const float f4 = g.in(ldf(cb, 4));
                    if (!g.ok) return HL_B2P21_VALUE;
                    if (!(f4 < s8)) { found = true; break; }
                }
                if (found) break;
                row_start += (uint32_t)stride;
                if (y == yb) break;
            }
            if (!found) done = true;
        }
    }
    if (!done) {
        // the base grid
        const int32_t y0 = by0, y1 = by1;
        uint32_t acc = 0;
        if (y0 > y1 || bx0 > bx1) {
            acc = 0;
        } else {
            int32_t stride5c0 = 0;
            uint64_t base668 = 0;
            if (!rd(m, occ + 0x5c0, &stride5c0, 4) || !rd(m, occ + 0x668, &base668, 8)) return HL_B2P21_READ;
            const uint32_t count = (uint32_t)(bx1 - bx0) + 1u;
            uint64_t row = base668 + (uint64_t)((int64_t)stride5c0 * (int64_t)y0) * 8u + (uint64_t)((int64_t)bx0) * 8u;
            for (int32_t y = y0;; y++) {
                uint64_t cell = row;
                for (uint32_t k = 0; k < count; k++, cell += 8) {
                    uint8_t cb[8];
                    if (!rd(m, cell, cb, 8)) return HL_B2P21_READ;
                    const float d0 = g.in(ldf(cb, 0));
                    if (!g.ok) return HL_B2P21_VALUE;
                    if (s8 < d0) return 0;
                    acc |= cb[7];
                }
                row += (uint64_t)((int64_t)stride5c0 * 8);
                if (y == y1) break;
            }
        }
        w8 |= (acc & 3u) << 1;
    }
    if (!(w8 & 1u)) return 0;
    if ((w8 & 6u) == 0) { res.clear_idx = true; return 0; }
    res.or_bits = true;
    res.bits = w8 & 6u;
    return 0;
}

}   // namespace

int mask_update(const HlB2P21Mem& mem, uint64_t rec, uint64_t in, float sIn, uint32_t flags, HlB2P21Out& out) {
    out.store = 0;
    out.word = 0;
    out.addr = rec + 0x10;
    out.store30 = 0;
    out.word30 = 0;
    out.addr30 = rec + 0x30;

    // the record: the table pointer (+0), the index's pointer (+8, its byte at +0x22); the occlusion test first
    uint64_t a = 0, b = 0, obj = 0;
    uint8_t idx = 0;
    if (!rd(mem, rec, &a, 8) || !rd(mem, rec + 8, &b, 8) || !rd(mem, b + 0x22, &idx, 1)) return HL_B2P21_READ;
    uint64_t occ = 0;
    if (flags & 0x10u) {
        if (!rd(mem, a + 0x818, &occ, 8)) return HL_B2P21_READ;
    }
    if (!rd(mem, a + 8 * (uint64_t)idx + 0x18, &obj, 8)) return HL_B2P21_READ;
    uint8_t xin[16], f24 = 0;
    uint32_t word = 0;
    if (!rd(mem, in, xin, 16) || !rd(mem, rec + 0x10, &word, 4) || !rd(mem, rec + 0x24, &f24, 1)) return HL_B2P21_READ;
    const float r = ldf(xin, 0xc), p0 = ldf(xin, 0), p1 = ldf(xin, 4), p2 = ldf(xin, 8);

    Guard g;
    const float s = g.in(sIn);
    const float rr = g.in(r);
    const float q0 = g.in(p0), q1 = g.in(p1), q2 = g.in(p2);
    uint8_t t8[4];
    if (!rd(mem, obj + 0x1c8, t8, 4)) return HL_B2P21_READ;
    const float tObj = g.in(ldf(t8, 0));

    // step 1: the first test (the object's bound against the radius and the scalar), then the projection of the query vector onto
    // two planes at obj+0xa8, combined with four rows at obj+8 and the scalar; the mask word loses the index bit unless the largest of
    // the four results is below the radius
    bool clearIdx = false;
    Occlusion oc;
    if (occ) {
        const float pv[3] = {q0, q1, q2};
        const int rc = occlusion_branch(mem, g, occ, obj, s, rr, pv, tObj, oc);
        if (rc) return rc;
        clearIdx = oc.clear_idx;
    } else if (g.sub(tObj, rr) > -s) {
        clearIdx = true;
    } else {
        uint8_t P[32], G[64];
        if (!rd(mem, obj + 0xa8, P, 32) || !rd(mem, obj + 8, G, 64)) return HL_B2P21_READ;
        float dist[2];
        for (uint32_t l = 0; l < 2; l++) {
            // ld4 of .2s: plane l reads floats 4l..4l+3 of the 8 (element k of lane l at byte 16l + 4k)
            const float f0 = g.in(ldf(P, 16 * l + 0)), f1 = g.in(ldf(P, 16 * l + 4)), f2 = g.in(ldf(P, 16 * l + 8));
            const float f3 = g.in(ldf(P, 16 * l + 12));
            float t = g.mul(f0, q0);
            t = g.fma(t, f1, q1);
            t = g.fma(t, f2, q2);
            dist[l] = g.add(f3, t);
        }
        float v[4];
        for (uint32_t l = 0; l < 4; l++) {
            // ld4 of .4s: row l of the 16 floats of G (element k of lane l at byte 16l + 4k)
            const float a0 = g.in(ldf(G, 16 * l + 0)), a1 = g.in(ldf(G, 16 * l + 4));
            const float a2 = g.in(ldf(G, 16 * l + 8)), a3 = g.in(ldf(G, 16 * l + 12));
            float t = g.mul(a0, dist[0]);
            t = g.fma(t, a1, dist[1]);
            t = g.fma(t, a2, s);
            v[l] = g.sub(t, a3);
        }
        clearIdx = !(max4(v) < rr);
    }

    // step 2: bit 3 of the record's flag byte: the second object's (+0x30 of the table) four rows at +0x108 transform the query vector,
    // then its test and its rows at +8 decide the bit
    bool clear3 = false;
    if (f24 & 8u) {
        uint64_t o0 = 0;
        if (!rd(mem, a + 0x30, &o0, 8)) return HL_B2P21_READ;
        // the spans read after the store of step 1: a store onto them would change what the guest reads
        const uint64_t w = rec + 0x10, w30 = rec + 0x30;
        if (overlaps(w, 4, in, 16) || overlaps(w, 4, a + 0x30, 8) || overlaps(w, 4, o0 + 8, 64) ||
            overlaps(w, 4, o0 + 0x108, 64) || overlaps(w, 4, o0 + 0x1c8, 4))
            return HL_B2P21_OVERLAP;
        if (oc.or_bits && (overlaps(w30, 4, in, 16) || overlaps(w30, 4, a + 0x30, 8) || overlaps(w30, 4, o0 + 8, 64) ||
                           overlaps(w30, 4, o0 + 0x108, 64) || overlaps(w30, 4, o0 + 0x1c8, 4)))
            return HL_B2P21_OVERLAP;
        uint8_t R[64], F[64], T0b[4];
        if (!rd(mem, o0 + 0x108, R, 64) || !rd(mem, o0 + 8, F, 64) || !rd(mem, o0 + 0x1c8, T0b, 4)) return HL_B2P21_READ;
        float W[4];
        for (uint32_t l = 0; l < 4; l++) {
            // ld1 of four .4s rows: row k lane l at byte 16k + 4l
            const float r0 = g.in(ldf(R, 4 * l)), r1 = g.in(ldf(R, 16 + 4 * l));
            const float r2 = g.in(ldf(R, 32 + 4 * l)), r3 = g.in(ldf(R, 48 + 4 * l));
            float t = g.mul(r0, q0);
            t = g.fma(t, r1, q1);
            t = g.fma(t, r2, q2);
            W[l] = g.add(r3, t);
        }
        const float tBox = g.in(ldf(T0b, 0));
        const float d3 = g.sub(tBox, rr);
        if (d3 > -W[2]) {
            clear3 = true;
        } else {
            float v[4];
            for (uint32_t l = 0; l < 4; l++) {
                const float a0 = g.in(ldf(F, 16 * l + 0)), a1 = g.in(ldf(F, 16 * l + 4));
                const float a2 = g.in(ldf(F, 16 * l + 8)), a3 = g.in(ldf(F, 16 * l + 12));
                float t = g.mul(a0, W[0]);
                t = g.fma(t, a1, W[1]);
                t = g.fma(t, a2, W[2]);
                v[l] = g.sub(t, a3);
            }
            clear3 = !(max4(v) < rr);
        }
    }

    if (!g.ok) return HL_B2P21_VALUE;
    if (oc.or_bits) {   // the occlusion walk's store, made before the bit-3 test (rec + 0x30 |= bits)
        uint32_t w30 = 0;
        if (!rd(mem, rec + 0x30, &w30, 4)) return HL_B2P21_READ;
        out.store30 = 1;
        out.word30 = w30 | oc.bits;
    }
    if (!clearIdx && !clear3) return HL_B2P21_ANSWERED;
    uint32_t nw = word;
    if (clearIdx) nw &= index_mask(idx);
    if (clear3) nw &= ~8u;
    out.store = 1;
    out.word = nw;
    return HL_B2P21_ANSWERED;
}

}   // namespace hl::math
