// Copyright (C) 2026 Sacrappy

// HeyListen native engine: the volume-plane builder of 0x80731c40 (hl/math/PlaneSet.h). Our own formulation of the game's arithmetic: every
// operation is the guest's, in the guest's order and with its fused forms, because the planes are compared with tolerances and merged by
// exact match of directions; the sums are written as 2x2 minors (d<a>_<b>_<c>_<d> = m[a] m[b] - m[c] m[d]; m<a>m<b> a plain product) combined three at a time in nested fused forms, as the game's code
// expands them (the nesting was recovered with a local symbolic pass over the guest's dataflow, and is checked against the game's own function by the oracle test).
// Exact rules: hl/math/Exact.h (the fast path) and hl/math/ArmFma.h (the total path, for the cases the fast path declines).
#include "hl/math/PlaneSet.h"

#include <cmath>
#include <cstring>

#include "hl/math/ArmFma.h"
#include "hl/math/Exact.h"

namespace hl::math {

namespace {

// ---- the two arithmetic policies: Fast (Exact.h's Guard: declines on anything but ordinary values and results) and Total (ArmFma.h: also
// answers the exact-zero fused sums and the binary32 midpoints Guard gives up on, still declines any flag but inexact) ----
struct Fast {
    Guard g;
    bool ok() const { return g.ok; }
    float in(float a) { return g.in(a); }
    float mul(float a, float b) { return g.mul(a, b); }
    float add(float a, float b) { return g.add(a, b); }
    float sub(float a, float b) { return g.sub(a, b); }
    float div(float a, float b) { return g.div(a, b); }
    float sqrt(float a) { return g.sqrt(a); }
    float fma(float w, float a, float b) { return g.fma(w, a, b); }   // w + a * b
};

struct Total {
    bool fz;
    bool good = true;
    bool ok() const { return good; }
    float in(float a) {
        if (!ordinary(a)) good = false;
        return a;
    }
    float fma(float w, float a, float b) {
        uint32_t fl = 0;
        const float r = f32(arm_fmadd32(bits(w), bits(a), bits(b), fz, false, &fl));
        if ((fl & ~(uint32_t)kFmaIXC) || !ordinary(r)) good = false;
        return r;
    }
    float mul(float a, float b) { return fma(-0.0f, a, b); }           // -0 + a * b: the product, with FMUL's zero sign
    float add(float a, float b) { return fma(a, b, 1.0f); }
    float sub(float a, float b) { return fma(a, -b, 1.0f); }
    float div(float a, float b) {
        if (!ordinary(a) || !ordinary(b)) good = false;
        const float t = a / b;
        if (!(big(t) || (is_zero(t) && is_zero(a) && !is_zero(b)))) good = false;
        return t;
    }
    float sqrt(float a) {
        if (!(is_zero(a) || (big(a) && !(bits(a) & 0x80000000u)))) good = false;
        return std::sqrt(a);
    }
};

template <class O>
struct Ops : O {
    float neg(float a) { return f32(bits(a) ^ 0x80000000u); }
    float nmul(float a, float b) { return neg(this->mul(a, b)); }                  // FNMUL: -(a * b)
    float fmadd(float a, float b, float c) { return this->fma(c, a, b); }          // FMADD: a * b + c, one rounding
    float fmsub(float a, float b, float c) { return this->fma(c, neg(a), b); }     // FMSUB: c - a * b
    float fnmsub(float a, float b, float c) { return this->fma(neg(c), a, b); }    // FNMSUB: a * b - c
    float len2(float x, float y, float z) { return fmadd(z, z, fmadd(x, x, this->mul(y, y))); }   // the game's order: y, then x, then z
    float dyxz(const float* n, float px, float py, float pz) { return fmadd(n[2], pz, fmadd(n[0], px, this->mul(py, n[1]))); }
};

constexpr uint32_t kTinyBits = 0x29cccccdu;    // a length at or below this is zero
constexpr uint32_t kTolBits = 0x35a00000u;     // 2^-20: a unit vector's squared length, a repeated direction's dot product
constexpr uint32_t kBehindBits = 0xba83126fu;  // -0.001

// the corner transform's two inverses
struct Maps {
    float a[16];                    // the 4x4 inverse
    float bx[3], by[3], bz[3];      // the 3x3 inverse's rows used for the three outputs (applied to X, Y, Z)
    float tx, ty, tz;               // the affine part
};

// returns false when a value leaves the exact rules or a determinant is zero (the game would then run on stale values)
template <class O>
bool make_maps(Ops<O>& o, const float* m, const float* b, Maps& r) {
    // 2x2 minors of rows 1..3 of the 4x4 matrix (products first, then fused differences)
    const float m6m8 = o.mul(m[6], m[8]), m6m11 = o.mul(m[6], m[11]), m4m11 = o.mul(m[4], m[11]), m7m10 = o.mul(m[7], m[10]);
    const float m5m10 = o.mul(m[5], m[10]), m7m9 = o.mul(m[7], m[9]), m4m9 = o.mul(m[4], m[9]), m7m8 = o.mul(m[7], m[8]);
    const float m5m8 = o.mul(m[5], m[8]), m6m9 = o.mul(m[6], m[9]), m5m11 = o.mul(m[5], m[11]), m4m10 = o.mul(m[4], m[10]);
    // the determinant: row 0 against its four three-term sums, then the four of the second half
    const float det =
        o.fmsub(m[3], o.fmadd(m6m8, m[13], o.fmadd(m4m9, m[14], o.mul(m5m10, m[12]))),
        o.fmsub(m[2], o.fmadd(m7m9, m[12], o.fmadd(m4m11, m[13], o.mul(m5m8, m[15]))),
        o.fmsub(m[1], o.fmadd(m7m8, m[14], o.fmadd(m4m10, m[15], o.mul(m6m11, m[12]))),
        o.fmsub(m[0], o.fmadd(m7m10, m[13], o.fmadd(m5m11, m[14], o.mul(m6m9, m[15]))),
        o.fmadd(m[3], o.fmadd(m6m9, m[12], o.fmadd(m4m10, m[13], o.mul(m5m8, m[14]))),
        o.fmadd(m[2], o.fmadd(m7m8, m[13], o.fmadd(m4m9, m[15], o.mul(m5m11, m[12]))),
        o.fmadd(m[0], o.fmadd(m7m9, m[14], o.fmadd(m5m10, m[15], o.mul(m6m11, m[13]))),
                o.mul(m[1], o.fmadd(m7m10, m[12], o.fmadd(m4m11, m[14], o.mul(m6m8, m[15])))))))))));
    if (!o.ok() || det == 0.0f) return false;
    // the minors the cofactors share
    const float d5_11_7_9 = o.fnmsub(m[5], m[11], m7m9), d7_10_6_11 = o.fnmsub(m[7], m[10], m6m11);
    const float d8_15_12_11 = o.fmadd(m[8], m[15], o.nmul(m[12], m[11])), d9_15_13_11 = o.fmadd(m[9], m[15], o.nmul(m[13], m[11]));
    const float d6_15_14_7 = o.fmadd(m[6], m[15], o.nmul(m[14], m[7])), d7_13_15_5 = o.fmadd(m[7], m[13], o.nmul(m[15], m[5]));
    const float d6_9_5_10 = o.fnmsub(m[6], m[9], m5m10), d10_15_14_11 = o.fmadd(m[10], m[15], o.nmul(m[14], m[11]));
    const float d10_12_14_8 = o.fmadd(m[10], m[12], o.nmul(m[14], m[8])), d9_12_13_8 = o.fmadd(m[9], m[12], o.nmul(m[13], m[8]));
    const float d10_13_14_9 = o.fmadd(m[10], m[13], o.nmul(m[14], m[9])), d4_10_6_8 = o.fnmsub(m[4], m[10], m6m8);
    const float d4_15_12_7 = o.fmadd(m[4], m[15], o.nmul(m[12], m[7])), d5_14_13_6 = o.fmadd(m[5], m[14], o.nmul(m[13], m[6]));
    const float d7_8_4_11 = o.fnmsub(m[7], m[8], m4m11), d6_12_14_4 = o.fmadd(m[6], m[12], o.nmul(m[14], m[4]));
    const float d4_13_12_5 = o.fmadd(m[4], m[13], o.nmul(m[12], m[5])), d5_8_4_9 = o.fnmsub(m[5], m[8], m4m9);
    const float neg_m0 = o.neg(m[0]), neg_m1 = o.neg(m[1]), neg_m2 = o.neg(m[2]), neg_m3 = o.neg(m[3]);
    float adj[16];
    adj[0] = o.fmsub(m[7], d10_13_14_9, o.fmadd(m[5], d10_15_14_11, o.nmul(d9_15_13_11, m[6])));
    adj[1] = o.fmadd(neg_m1, d10_15_14_11, o.fmadd(m[2], d9_15_13_11, o.mul(m[3], d10_13_14_9)));
    adj[2] = o.fmadd(m[3], d5_14_13_6, o.fmadd(m[1], d6_15_14_7, o.mul(m[2], d7_13_15_5)));
    adj[3] = o.fmadd(m[3], d6_9_5_10, o.fmadd(m[1], d7_10_6_11, o.mul(m[2], d5_11_7_9)));
    adj[4] = o.fmsub(m[4], d10_15_14_11, o.fmadd(m[6], d8_15_12_11, o.mul(m[7], d10_12_14_8)));
    adj[5] = o.fmadd(neg_m3, d10_12_14_8, o.fmadd(m[0], d10_15_14_11, o.nmul(d8_15_12_11, m[2])));
    adj[6] = o.fmadd(neg_m0, d6_15_14_7, o.fmadd(m[2], d4_15_12_7, o.mul(m[3], d6_12_14_4)));
    adj[7] = o.fmadd(neg_m0, d7_10_6_11, o.fmadd(m[2], d7_8_4_11, o.mul(m[3], d4_10_6_8)));
    adj[8] = o.fmsub(m[7], d9_12_13_8, o.fmadd(m[4], d9_15_13_11, o.nmul(d8_15_12_11, m[5])));
    adj[9] = o.fmadd(neg_m0, d9_15_13_11, o.fmadd(m[1], d8_15_12_11, o.mul(m[3], d9_12_13_8)));
    adj[10] = o.fmadd(neg_m1, d4_15_12_7, o.fmadd(m[3], d4_13_12_5, o.nmul(d7_13_15_5, m[0])));
    adj[11] = o.fmadd(neg_m1, d7_8_4_11, o.fmadd(m[3], d5_8_4_9, o.nmul(d5_11_7_9, m[0])));
    adj[12] = o.fmadd(m[6], d9_12_13_8, o.fmadd(m[4], d10_13_14_9, o.nmul(d10_12_14_8, m[5])));
    adj[13] = o.fmadd(neg_m0, d10_13_14_9, o.fmadd(m[1], d10_12_14_8, o.nmul(d9_12_13_8, m[2])));
    adj[14] = o.fmadd(neg_m1, d6_12_14_4, o.fmadd(neg_m2, d4_13_12_5, o.nmul(d5_14_13_6, m[0])));
    adj[15] = o.fmadd(neg_m1, d4_10_6_8, o.fmadd(neg_m2, d5_8_4_9, o.nmul(d6_9_5_10, m[0])));
    const float inv = o.div(1.0f, det);
    for (int i = 0; i < 16; i++) r.a[i] = o.mul(adj[i], inv);
    // the 3x4 matrix: its 3x3 inverse and the translation carried through it
    const float e5_10_6_9 = o.fmadd(b[5], b[10], o.nmul(b[6], b[9])), e4_9_5_8 = o.fmadd(b[4], b[9], o.nmul(b[5], b[8]));
    const float det3 = o.fmadd(b[2], e4_9_5_8, o.fmadd(b[0], e5_10_6_9, o.mul(b[1], o.fmadd(b[6], b[8], o.nmul(b[10], b[4])))));
    if (!o.ok() || det3 == 0.0f) return false;
    const float inv_det3 = o.div(1.0f, det3);
    // the three output rows (each applied to X, Y, Z as row[0] X + row[1] Y + row[2] Z) and the translation carried through them
    r.bx[0] = o.mul(e5_10_6_9, inv_det3);
    r.bx[1] = o.nmul(o.fmadd(b[1], b[10], o.nmul(b[2], b[9])), inv_det3);
    r.bx[2] = o.mul(o.fmadd(b[1], b[6], o.nmul(b[2], b[5])), inv_det3);
    r.bz[0] = o.mul(e4_9_5_8, inv_det3);
    r.by[0] = o.nmul(o.fmadd(b[4], b[10], o.mul(b[8], o.neg(b[6]))), inv_det3);
    r.by[1] = o.mul(o.fmadd(b[0], b[10], o.nmul(b[2], b[8])), inv_det3);
    r.by[2] = o.nmul(o.fmadd(b[0], b[6], o.nmul(b[2], b[4])), inv_det3);
    r.bz[1] = o.nmul(o.fmadd(b[0], b[9], o.nmul(b[1], b[8])), inv_det3);
    r.bz[2] = o.mul(o.fmadd(b[0], b[5], o.nmul(b[1], b[4])), inv_det3);
    r.tx = o.fmsub(r.bx[2], b[11], o.fmsub(r.bx[0], b[3], o.nmul(b[7], r.bx[1])));
    r.ty = o.fmsub(r.by[2], b[11], o.fmsub(r.by[0], b[3], o.nmul(b[7], r.by[1])));
    r.tz = o.fmsub(r.bz[2], b[11], o.fmsub(r.bz[0], b[3], o.nmul(b[7], r.bz[1])));
    return o.ok();
}

template <class O>
void map_corner(Ops<O>& o, const Maps& r, float px, float py, float pz, float out[3]) {
    const float* a = r.a;
    const float w = o.add(a[15], o.fmadd(a[14], pz, o.fmadd(a[12], px, o.mul(a[13], py))));
    const float X = o.add(o.div(a[3], w), o.fmadd(o.div(a[2], w), pz, o.fmadd(o.div(a[0], w), px, o.mul(py, o.div(a[1], w)))));
    const float Y = o.add(o.div(a[7], w), o.fmadd(o.div(a[6], w), pz, o.fmadd(o.div(a[4], w), px, o.mul(py, o.div(a[5], w)))));
    const float Z = o.add(o.div(a[11], w), o.fmadd(o.div(a[10], w), pz, o.fmadd(o.div(a[8], w), px, o.mul(py, o.div(a[9], w)))));
    out[0] = o.add(r.tx, o.fmadd(r.bx[2], Z, o.fmadd(r.bx[0], X, o.mul(r.bx[1], Y))));
    out[1] = o.add(r.ty, o.fmadd(r.by[2], Z, o.fmadd(r.by[0], X, o.mul(r.by[1], Y))));
    out[2] = o.add(r.tz, o.fmadd(r.bz[2], Z, o.fmadd(r.bz[0], X, o.mul(r.bz[1], Y))));
}

// a unit vector (x, y, z) / length when the length is above the "zero" limit, else the zero vector; len gets the length (0 when below)
template <class O>
void unit_of(Ops<O>& o, float x, float y, float z, float v[3], float& len) {
    const float l = o.sqrt(o.len2(x, y, z));
    if (l > f32(kTinyBits)) {
        const float inv = o.div(1.0f, l);
        v[0] = o.mul(x, inv);
        v[1] = o.mul(y, inv);
        v[2] = o.mul(z, inv);
        len = l;
    } else {
        v[0] = v[1] = v[2] = 0.0f;
        len = 0.0f;
    }
}

struct Writer {   // the list as the game leaves it: a copy, and what was written
    PlaneList& L;
    static int slot(uint32_t k) { return k < (uint32_t)kPlaneCap ? (int)k : 0; }   // the game's clamp of an index past the cap
    void put(int s, const float v[4]) {   // a whole entry
        std::memcpy(L.e[s], v, 16);
        L.dirty[s] |= 1;
    }
    void lane(int s, float d) {           // the offset lane alone
        L.e[s][3] = d;
        L.dirty[s] |= 2;
    }
};

// merge the plane (n, d) into the list, as the game does: the first entry whose direction repeats it takes the larger offset; otherwise
// the plane (already staged in `staged`, the entry the game wrote before deciding) is appended.
template <class O>
bool merge_plane(Ops<O>& o, Writer& w, const float n[3], float d, int staged) {
    const int cnt = (int32_t)w.L.count;
    if (cnt >= 1) {
        for (int k = 0; k < cnt; k++) {
            const int s = Writer::slot((uint32_t)k);
            const float* e = w.L.e[s];
            const float dd = o.dyxz(n, o.in(e[0]), o.in(e[1]), o.in(e[2]));
            const float dev = o.add(dd, -1.0f);
            if (!(std::fabs(dev) > f32(kTolBits))) {   // (the game: |dd - 1| <= tolerance)
                const float cur = o.in(e[3]);
                w.lane(s, d > cur ? d : cur);
                return o.ok();
            }
        }
    }
    // append: the staged entry is copied into the slot the count selects (the same entry unless the list is full)
    float copy[4];
    std::memcpy(copy, w.L.e[staged], 16);
    w.put(Writer::slot((uint32_t)cnt), copy);
    w.L.count = (uint32_t)cnt + 1;
    w.L.count_dirty = true;
    return o.ok();
}

template <class P>
int build(Ops<P>& o, const PlaneSetIn& in, PlaneList& list) {
    float m[16], b[12];
    for (int i = 0; i < 16; i++) m[i] = o.in(in.m4[i]);
    for (int i = 0; i < 12; i++) b[i] = o.in(in.m3[i]);
    const float za = o.in(in.z_a), zb = o.in(in.z_b);
    float ref[3] = {0, 0, 0};
    if (in.has_ref)
        for (int i = 0; i < 3; i++) ref[i] = o.in(in.ref[i]);
    if (!o.ok()) return 2;
    Maps maps;
    if (!make_maps(o, m, b, maps)) return 2;

    // the eight corners of the clip box through both inverses
    static const float cxy[8][2] = {{-1, -1}, {1, -1}, {1, -1}, {-1, -1}, {-1, 1}, {1, 1}, {1, 1}, {-1, 1}};
    float c[8][3];
    for (int i = 0; i < 8; i++) {
        const bool depth_b = i == 2 || i == 3 || i == 6 || i == 7;
        map_corner(o, maps, cxy[i][0], cxy[i][1], depth_b ? zb : za, c[i]);
    }
    if (!o.ok()) return 2;
    // the centre of the volume: half the sum of corners 0 and 6
    const float half = 0.5f;
    const float cx = o.mul(o.add(c[0][0], c[6][0]), half), cy = o.mul(o.add(c[0][1], c[6][1]), half), cz = o.mul(o.add(c[0][2], c[6][2]), half);
    if (!o.ok()) return 2;

    Writer w{list};
    const bool want_edges = in.has_ref && in.edges;
    for (int f = 0; f < 6; f++) {
        const int32_t* fi = in.face + f * 4;
        const float* P0 = c[fi[0]];
        const float* P1 = c[fi[1]];
        const float* P2 = c[fi[2]];
        const float* P3 = c[fi[3]];
        float A[3], Bv[3], la, lb;
        unit_of(o, o.sub(P2[0], P0[0]), o.sub(P2[1], P0[1]), o.sub(P2[2], P0[2]), A, la);
        unit_of(o, o.sub(P1[0], P0[0]), o.sub(P1[1], P0[1]), o.sub(P1[2], P0[2]), Bv, lb);
        // the face normal: A x B, normalised
        float N[3] = {o.fmadd(A[1], Bv[2], o.nmul(Bv[1], A[2])), o.fmadd(A[2], Bv[0], o.nmul(Bv[2], A[0])),
                      o.fmadd(A[0], Bv[1], o.nmul(Bv[0], A[1]))};
        float nl;
        {
            float u[3];
            unit_of(o, N[0], N[1], N[2], u, nl);
            N[0] = u[0]; N[1] = u[1]; N[2] = u[2];
        }
        if (!o.ok()) return 2;
        if (!(nl > 0.0f)) continue;
        if (std::fabs(o.add(o.len2(N[0], N[1], N[2]), -1.0f)) > f32(kTolBits)) continue;
        // stage the entry at the slot the count selects; the centre is kept on the inner side
        const int staged = Writer::slot(list.count);
        float D = o.dyxz(N, P0[0], P0[1], P0[2]);
        const float cD = o.dyxz(N, cx, cy, cz);
        float ent[4] = {N[0], N[1], N[2], D};
        w.put(staged, ent);
        if (cD > D) {
            N[0] = o.neg(N[0]); N[1] = o.neg(N[1]); N[2] = o.neg(N[2]); D = o.neg(D);
            ent[0] = N[0]; ent[1] = N[1]; ent[2] = N[2]; ent[3] = D;
            w.put(staged, ent);
        }
        bool skip_merge = false;
        if (in.has_ref) {
            const float rd = o.fmadd(ref[2], N[2], o.fmadd(ref[0], N[0], o.mul(N[1], ref[1])));
            skip_merge = rd <= f32(kBehindBits);
        }
        if (!skip_merge && !merge_plane(o, w, N, D, staged)) return 2;
        if (!want_edges) continue;

        // the edge plane: the face normal (as staged) crossed with the reference, then crossed again
        const float* S = list.e[staged];
        const float sx = S[0], sy = S[1], sz = S[2];
        float C[3], cl;
        unit_of(o, o.fmadd(ref[1], sz, o.nmul(sy, ref[2])), o.fmadd(ref[2], sx, o.nmul(sz, ref[0])), o.fmadd(ref[0], sy, o.nmul(sx, ref[1])), C, cl);
        float E[3], el;
        unit_of(o, o.fmadd(C[1], ref[2], o.nmul(ref[1], C[2])), o.fmadd(C[2], ref[0], o.nmul(ref[2], C[0])), o.fmadd(C[0], ref[1], o.nmul(ref[0], C[1])), E, el);
        if (!o.ok()) return 2;
        if (!(el > 0.0f)) continue;
        if (std::fabs(o.add(o.len2(E[0], E[1], E[2]), -1.0f)) > f32(kTolBits)) continue;
        const int staged2 = Writer::slot(list.count);
        float D2 = o.dyxz(E, P0[0], P0[1], P0[2]);
        float ent2[4] = {E[0], E[1], E[2], D2};
        w.put(staged2, ent2);   // (the guest stores the first two lanes now and the rest with the offset after the next test)
        float t = o.dyxz(E, P1[0], P1[1], P1[2]);
        if (t > D2) D2 = t;
        ent2[3] = D2;
        w.put(staged2, ent2);
        t = o.dyxz(E, P2[0], P2[1], P2[2]);
        if (t > D2) {
            D2 = t;
            ent2[3] = D2;
            w.put(staged2, ent2);
        }
        t = o.dyxz(E, P3[0], P3[1], P3[2]);
        if (t > D2) {
            D2 = t;
            ent2[3] = D2;
            w.put(staged2, ent2);
        }
        // every corner must lie on the inner side
        bool outside = false;
        for (int k = 0; k < 8 && !outside; k++) outside = o.dyxz(E, c[k][0], c[k][1], c[k][2]) > D2;
        if (!o.ok()) return 2;
        if (outside) continue;
        if (!merge_plane(o, w, E, D2, staged2)) return 2;
    }
    return o.ok() ? 1 : 2;
}

}   // namespace

int plane_set(const PlaneSetIn& in, PlaneList& list, bool* total) {
    if (total) *total = false;
    PlaneList work = list;
    {
        Ops<Fast> o;
        if (build(o, in, work) == 1) {
            list = work;
            return 1;
        }
    }
    work = list;
    Ops<Total> o;
    o.fz = in.fz;
    if (build(o, in, work) == 1) {
        list = work;
        if (total) *total = true;
        return 1;
    }
    return 2;
}

}   // namespace hl::math
