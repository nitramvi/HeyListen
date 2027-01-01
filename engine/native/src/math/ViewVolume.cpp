// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the view-volume summary of 0x8025bcc0 (hl/math/ViewVolume.h). Our own formulation of the game's arithmetic: every
// operation is the guest's, in the guest's order and with its fused forms, because the volume is built from sums whose bits depend on which
// product is fused into which sum. The sums are written over named minors (p<a>_<b> = m[a] m[b]; q<a>_<b>_<c>_<d> = p<a>_<b> - p<c>_<d> with the
// two products rounded; f<a>_<b>_<c>_<d> = m[a] m[b] - (m[c] m[d] rounded), the first product fused) combined three at a time in nested fused forms;
// the nesting was recovered with a local symbolic pass over the guest's dataflow and is checked against the game's own function by
// tests/test_viewvolume_oracle.py. Exact rules: hl/math/ArmOps.h.
#include "hl/math/ViewVolume.h"

#include <cmath>
#include <cstring>

#include "hl/math/ArmOps.h"

namespace hl::math {

uint32_t pack16(uint32_t w) {
    const uint32_t sign = (w >> 16) & 0x8000u, e = w & 0x7f800000u, m = w & 0x007fffffu;
    if (e == 0x7f800000u) {
        if (m == 0) return sign | 0x7c00u;
        return m < 0x00400000u ? (sign | 0x7dffu) : (sign | 0x7fffu);
    }
    if (e > 0x47000000u) return sign | 0x7c00u;      // 2^16 and above
    if (e <= 0x38000000u) return sign;               // below 2^-14 (and zero, subnormals)
    return ((((w >> 13) & 0x7fffu) | sign) ^ 0x4000u);   // exponent 113..142 rebiased by 112, mantissa truncated
}

namespace {

using namespace armops;

constexpr uint32_t kEpsBits = 0x34000000u;   // 2^-23: a projective w at or below it leaves the corner as it is

// the corner transform's two inverses (the 4x4 as four rows of {x, y, z, constant}; the 3x3's three rows and the translation)
struct Maps {
    float wx[4], wy[4], wz[4], ww[4];   // rows of the 4x4 inverse in the order the game uses them: X, Y, Z, W (each x, y, z, constant)
    float n[3][3], tr[3];               // the 3x3 inverse and the translation carried through it
};


// returns false when a value leaves the exact rules or a determinant is zero (the game would then run on stale registers)
template <class P>
bool make_maps(Ops<P>& o, const float* a, const float* b, Maps& r) {
    // ---- the 3x4 block's 3x3 inverse (rows b[0..2], b[4..6], b[8..10]; translation b[3], b[7], b[11]) ----
    auto minor = [&](float x, float y, float u, float v) { return o.fnmsub(x, y, o.mul(u, v)); };   // x y - (u v), the first product fused
    const float c00 = minor(b[10], b[5], b[6], b[9]), c01 = minor(b[8], b[6], b[4], b[10]), c02 = minor(b[4], b[9], b[8], b[5]);
    const float det3 = o.fmadd(c02, b[2], o.fmadd(c01, b[1], o.mul(c00, b[0])));
    if (!o.ok() || is_zero(det3)) return false;
    const float inv3 = o.div(1.0f, det3);
    r.n[0][0] = o.mul(inv3, c00);
    r.n[1][0] = o.mul(inv3, c01);
    r.n[2][0] = o.mul(inv3, c02);
    r.n[0][1] = o.mul(inv3, minor(b[2], b[9], b[1], b[10]));
    r.n[1][1] = o.mul(inv3, minor(b[10], b[0], b[2], b[8]));
    r.n[2][1] = o.mul(inv3, minor(b[8], b[1], b[9], b[0]));
    r.n[0][2] = o.mul(inv3, minor(b[1], b[6], b[2], b[5]));
    r.n[1][2] = o.mul(inv3, minor(b[2], b[4], b[6], b[0]));
    r.n[2][2] = o.mul(inv3, minor(b[5], b[0], b[4], b[1]));
    for (int i = 0; i < 3; i++)   // -(N t), the three terms fused from the translation's x
        r.tr[i] = o.fnmadd(b[11], r.n[i][2], o.fmadd(b[7], r.n[i][1], o.mul(b[3], r.n[i][0])));

    // ---- the 4x4 block: products of rows 1 and 2, fused minors of rows 2 and 3, the determinant and the adjugate scaled by 1 / det ----
    const float p10_7 = o.mul(a[10], a[7]), p8_6 = o.mul(a[8], a[6]), p10_5 = o.mul(a[10], a[5]), p8_7 = o.mul(a[8], a[7]);
    const float p9_6 = o.mul(a[9], a[6]), p9_7 = o.mul(a[9], a[7]), p8_5 = o.mul(a[8], a[5]), p9_4 = o.mul(a[9], a[4]);
    const float p11_4 = o.mul(a[11], a[4]), p11_6 = o.mul(a[11], a[6]), p11_5 = o.mul(a[11], a[5]), p10_4 = o.mul(a[10], a[4]);
    const float q11_5_9_7 = o.sub(p11_5, p9_7), q10_4_8_6 = o.sub(p10_4, p8_6), q10_7_11_6 = o.sub(p10_7, p11_6);
    const float q8_7_11_4 = o.sub(p8_7, p11_4), q9_6_10_5 = o.sub(p9_6, p10_5), q8_5_9_4 = o.sub(p8_5, p9_4);
    const float f15_10_14_11 = o.fnmsub(a[15], a[10], o.mul(a[14], a[11])), f15_4_12_7 = o.fnmsub(a[15], a[4], o.mul(a[12], a[7]));
    const float f12_10_14_8 = o.fnmsub(a[12], a[10], o.mul(a[14], a[8])), f13_7_15_5 = o.fnmsub(a[13], a[7], o.mul(a[15], a[5]));
    const float f13_4_12_5 = o.fnmsub(a[13], a[4], o.mul(a[12], a[5])), f15_9_13_11 = o.fnmsub(a[15], a[9], o.mul(a[13], a[11]));
    const float f15_8_12_11 = o.fnmsub(a[15], a[8], o.mul(a[12], a[11])), f13_10_14_9 = o.fnmsub(a[13], a[10], o.mul(a[14], a[9]));
    const float f12_9_13_8 = o.fnmsub(a[12], a[9], o.mul(a[13], a[8])), f15_6_14_7 = o.fnmsub(a[15], a[6], o.mul(a[14], a[7]));
    const float f14_5_13_6 = o.fnmsub(a[14], a[5], o.mul(a[13], a[6])), f12_6_14_4 = o.fnmsub(a[12], a[6], o.mul(a[14], a[4]));
    // the determinant: (four terms on a[2], a[0], a[1], a[3]) minus (four on a[3], a[2], a[0], a[1]), each term a row-3 element times a product pair
    const float plus = o.fmadd(o.fmadd(a[15], p9_4, o.fmadd(a[13], p8_7, o.mul(p11_5, a[12]))), a[2],
                       o.fmadd(o.fmadd(a[15], p10_5, o.fmadd(a[14], p9_7, o.mul(a[13], p11_6))), a[0],
                       o.fmadd(o.fmadd(a[15], p8_6, o.fmadd(a[14], p11_4, o.mul(a[12], p10_7))), a[1],
                               o.mul(o.fmadd(a[14], p8_5, o.fmadd(a[13], p10_4, o.mul(a[12], p9_6))), a[3]))));
    const float minus = o.fmadd(o.fmadd(a[14], p9_4, o.fmadd(a[13], p8_6, o.mul(a[12], p10_5))), a[3],
                        o.fmadd(o.fmadd(a[15], p8_5, o.fmadd(a[13], p11_4, o.mul(a[12], p9_7))), a[2],
                        o.fmadd(o.fmadd(a[15], p9_6, o.fmadd(a[14], p11_5, o.mul(a[13], p10_7))), a[0],
                                o.mul(o.fmadd(a[15], p10_4, o.fmadd(a[14], p8_7, o.mul(p11_6, a[12]))), a[1]))));
    const float det4 = o.sub(plus, minus);
    if (!o.ok() || is_zero(det4)) return false;
    const float inv4 = o.div(1.0f, det4);
    // the adjugate rows, each entry three terms fused (the last of each row's four entries is negated after the scaling)
    r.wx[0] = o.mul(inv4, o.fnmsub(f15_10_14_11, a[5], o.fmadd(f15_9_13_11, a[6], o.mul(f13_10_14_9, a[7]))));
    r.wx[1] = o.mul(inv4, o.fmsub(a[1], f15_10_14_11, o.fmadd(f15_9_13_11, a[2], o.mul(f13_10_14_9, a[3]))));
    r.wx[2] = o.mul(inv4, o.fmadd(f15_6_14_7, a[1], o.fmadd(f13_7_15_5, a[2], o.mul(f14_5_13_6, a[3]))));
    r.wx[3] = o.mul(inv4, o.fmadd(q10_7_11_6, a[1], o.fmadd(q11_5_9_7, a[2], o.mul(q9_6_10_5, a[3]))));
    r.wy[0] = o.mul(inv4, o.fmsub(a[4], f15_10_14_11, o.fmadd(f15_8_12_11, a[6], o.mul(f12_10_14_8, a[7]))));
    r.wy[1] = o.mul(inv4, o.fnmsub(f15_10_14_11, a[0], o.fmadd(f15_8_12_11, a[2], o.mul(f12_10_14_8, a[3]))));
    r.wy[2] = o.mul(inv4, o.fmsub(a[0], f15_6_14_7, o.fmadd(f15_4_12_7, a[2], o.mul(f12_6_14_4, a[3]))));
    r.wy[3] = o.mul(inv4, o.fmsub(a[0], q10_7_11_6, o.fmadd(q8_7_11_4, a[2], o.mul(q10_4_8_6, a[3]))));
    r.wz[0] = o.mul(inv4, o.fnmsub(f15_9_13_11, a[4], o.fmadd(f15_8_12_11, a[5], o.mul(f12_9_13_8, a[7]))));
    r.wz[1] = o.mul(inv4, o.fmsub(a[0], f15_9_13_11, o.fmadd(f15_8_12_11, a[1], o.mul(f12_9_13_8, a[3]))));
    r.wz[2] = o.mul(inv4, o.fnmsub(f13_4_12_5, a[3], o.fmadd(f13_7_15_5, a[0], o.mul(f15_4_12_7, a[1]))));
    r.wz[3] = o.mul(inv4, o.fnmsub(q8_5_9_4, a[3], o.fmadd(q11_5_9_7, a[0], o.mul(q8_7_11_4, a[1]))));
    r.ww[0] = o.mul(inv4, o.fmsub(a[5], f12_10_14_8, o.fmadd(f13_10_14_9, a[4], o.mul(f12_9_13_8, a[6]))));
    r.ww[1] = o.mul(inv4, o.fnmsub(f12_10_14_8, a[1], o.fmadd(f13_10_14_9, a[0], o.mul(f12_9_13_8, a[2]))));
    r.ww[2] = o.nmul(o.fmadd(f13_4_12_5, a[2], o.fmadd(f14_5_13_6, a[0], o.mul(f12_6_14_4, a[1]))), inv4);
    r.ww[3] = o.nmul(o.fmadd(q8_5_9_4, a[2], o.fmadd(q9_6_10_5, a[0], o.mul(q10_4_8_6, a[1]))), inv4);
    return o.ok();
}

template <class P>
bool build(Ops<P>& o, const ViewVolumeIn& in, ViewVolumeOut& out) {
    float a[16], b[12];
    for (int i = 0; i < 16; i++) a[i] = o.in(in.a[i]);
    for (int i = 0; i < 12; i++) b[i] = o.in(in.b[i]);
    if (!o.ok()) return false;
    Maps r;
    if (!make_maps(o, a, b, r)) return false;

    // the clip depths: a global mode and the block's own entries choose which of {-1, 0, 1}-valued depths the near and far corners take
    const float neg_or_zero = in.depth_mode == 0 ? -1.0f : 0.0f, one_or_zero = in.depth_mode < 2u ? 1.0f : 0.0f;
    const float pick = a[14] < -0.5f ? a[11] : a[10];
    const bool positive = pick > 0.0f;
    const float z_near = positive ? one_or_zero : neg_or_zero, z_far = positive ? neg_or_zero : one_or_zero;

    // the eight corners (x, y, z): the near face (corners 0..3) and the far face (4..7), mapped through the projective inverse and then the 3x3 inverse
    static const float cxy[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    float c[8][3];
    for (int k = 0; k < 8; k++) {
        float x = cxy[k & 3][0], y = cxy[k & 3][1], z = k < 4 ? z_near : z_far;
        const float w = o.fmadd(z, r.ww[2], o.fmadd(y, r.ww[1], o.fmadd(x, r.ww[0], r.ww[3])));
        if (!o.ok()) return false;
        if (!(std::fabs(w) <= f32(kEpsBits))) {   // (the game: |w| at or below 2^-23 leaves the corner as it is)
            const float inv = o.div(1.0f, w);
            const float px = o.mul(inv, o.fmadd(z, r.wx[2], o.fmadd(y, r.wx[1], o.fmadd(x, r.wx[0], r.wx[3]))));
            const float py = o.mul(inv, o.fmadd(z, r.wy[2], o.fmadd(y, r.wy[1], o.fmadd(x, r.wy[0], r.wy[3]))));
            const float pz = o.mul(inv, o.fmadd(z, r.wz[2], o.fmadd(y, r.wz[1], o.fmadd(x, r.wz[0], r.wz[3]))));
            x = px; y = py; z = pz;
        }
        c[k][0] = o.fmadd(x, r.n[0][0], o.fmadd(y, r.n[0][1], o.fmadd(z, r.n[0][2], r.tr[0])));
        c[k][1] = o.fmadd(x, r.n[1][0], o.fmadd(y, r.n[1][1], o.fmadd(z, r.n[1][2], r.tr[1])));
        c[k][2] = o.fmadd(x, r.n[2][0], o.fmadd(y, r.n[2][1], o.fmadd(z, r.n[2][2], r.tr[2])));
    }
    if (!o.ok()) return false;

    // face centres (quarter of two pairs summed), the midpoint of the two, and the two radii measured from corner 4
    float nc[3], fc[3], md[3];
    for (int i = 0; i < 3; i++) {
        nc[i] = o.mul(o.add(o.add(c[1][i], c[0][i]), o.add(c[2][i], c[3][i])), 0.25f);
        fc[i] = o.mul(o.add(o.add(c[5][i], c[4][i]), o.add(c[6][i], c[7][i])), 0.25f);
    }
    float d[3];
    for (int i = 0; i < 3; i++) d[i] = o.sub(c[4][i], fc[i]);
    const float far_r = o.sqrt(o.fmadd(d[2], d[2], o.fmadd(d[1], d[1], o.mul(d[0], d[0]))));
    for (int i = 0; i < 3; i++) md[i] = o.mul(o.add(fc[i], nc[i]), 0.5f);
    for (int i = 0; i < 3; i++) d[i] = o.sub(c[4][i], md[i]);
    const float mid_r = o.sqrt(o.fmadd(d[2], d[2], o.fmadd(d[1], d[1], o.mul(d[0], d[0]))));
    if (!o.ok()) return false;
    std::memcpy(out.mid, md, 12);
    out.mid_radius = mid_r;
    std::memcpy(out.near_c, nc, 12);
    out.far_radius = far_r;
    std::memcpy(out.far_c, fc, 12);

    // ---- the packed fields ----
    const float dd = o.div(in.f848, mid_r);
    bool convert_ok = true;
    auto cvt = [&](float v) -> int32_t {   // FCVTZS (a value outside int32 declines)
        if (!(std::fabs(v) < 2147483648.0f)) { convert_ok = false; return 0; }
        return (int32_t)v;
    };
    // a fraction clamped to [0, 1] and scaled: x < 0 -> 0.5; else min(x, 1) * k + 0.5 (the game computes the fused form on both)
    auto clamp = [&](float x, float k) {
        o.in(x);
        const float lim = x > 1.0f ? 1.0f : x;
        const float v = o.fmadd(lim, k, 0.5f);
        return x < 0.0f ? 0.5f : v;
    };
    int32_t b_hi = 0, b_lo = 1;   // the two byte fields (+0x7d0, +0x7cc) the game makes unless flag bit 7
    if (!(in.flags & 0x80u)) {
        b_hi = cvt(clamp(in.f7d0, 255.0f));
        b_lo = cvt(clamp(in.f7cc, 255.0f));
    }
    const uint32_t w10 = (uint32_t)b_hi << 8, w11 = (uint32_t)b_lo;
    o.in(in.f84c); o.in(in.f850); o.in(in.k);
    const float u4c = dd < in.f84c ? dd : in.f84c, u50 = dd < in.f850 ? dd : in.f850;
    const float v4c = o.mul(u4c, 4.0f);
    const float cA = clamp(v4c, in.k);                       // from +0x84c
    o.in(in.f85c);
    const uint32_t w13 = in.f85c < 0.0f ? 0u : (in.f85c > 0.0f ? 8u : 4u);   // the sign of +0x85c as a flag nibble
    const float v50 = o.mul(u50, 4.0f);
    const float cB = clamp(v50, in.k);                       // from +0x850
    o.in(in.f66c); o.in(in.f678);
    const float sum = o.add(in.f66c, in.f678);
    const float cC = clamp(in.f854, 255.0f), cD = clamp(in.f858, 255.0f);
    const uint32_t A = pack16(in.w80c);
    const float mid2 = o.mul(sum, 0.5f);
    o.in(in.f83c); o.in(in.f6a4); o.in(in.f838); o.in(in.f6a8); o.in(in.f6ac); o.in(in.f840);
    const uint32_t B = pack16(in.w810);
    const float cE = clamp(in.f6b4, 255.0f);
    const uint32_t C = pack16(bits(o.sub(mid2, in.f83c)));
    const float cF = clamp(in.f6b8, 255.0f);
    const uint32_t D = pack16(bits(o.sub(mid2, in.f66c)));
    const uint32_t E = pack16(bits(o.sub(in.f6a4, in.f838)));
    const uint32_t F = pack16(bits(o.sub(in.f6a8, in.f83c)));
    const uint32_t G = pack16(bits(o.sub(in.f6ac, in.f840)));
    const int32_t iA = cvt(cA), iB = cvt(cB), iC = cvt(cC), iD = cvt(cD), iE = cvt(cE), iF = cvt(cF);
    if (!o.ok() || !convert_ok) return false;
    const uint32_t lo_flags = w13 | in.b844;
    const uint32_t word0 = ((uint32_t)(iA & 0xfff) << 4) | lo_flags | ((uint32_t)iC << 16) | ((uint32_t)iD << 24);
    const uint32_t word2 = (w10 | w11) | ((uint32_t)iE << 16) | ((uint32_t)iF << 24);
    const uint32_t shifted = (uint32_t)iB << 4;
    const uint32_t low = ((shifted & 0xff00u) & ~0xffu) | ((in.w860 | shifted) & 0xffu);
    out.pack[0] = word0;
    out.pack[1] = A | (B << 16);
    out.pack[2] = word2;
    out.pack[3] = C | (D << 16);
    out.pack[4] = out.pack[5] = 0;
    out.pack[6] = low | (E << 16);
    out.pack[7] = F | (G << 16);
    return true;
}

}   // namespace

int view_volume(const ViewVolumeIn& in, ViewVolumeOut& out, bool* total) {
    if (total) *total = false;
    {
        Ops<Fast> o;
        if (build(o, in, out)) return 1;
    }
    Ops<Total> o;
    o.fz = in.fz;
    if (build(o, in, out)) {
        if (total) *total = true;
        return 1;
    }
    return 2;
}

}   // namespace hl::math
