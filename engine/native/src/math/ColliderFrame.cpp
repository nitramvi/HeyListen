// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the cloth collider frame setup (hl/math/ColliderFrame.h). The guest's order of operations and its fused
// forms are kept: a multiply-add is `fz(w, a, b)` = w + a * b rounded once, a multiply-subtract is `fz(w, -a, b)`, a negated product is
// `-g.mul(a, b)`; each vector length is y*y, then x*x fused, then z*z fused. The reading of the guest is in docs/native-engine/b2-g3c.md.
#include "hl/math/ColliderFrame.h"

#include <cstring>

#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

constexpr uint32_t kTinyBits = 0x29cccccdu;   // 9.09e-14: a vector whose length is not above it is "zero" to the guest

// w + a * b with one rounding (the guest's FMADD / FMLA), exact zeros allowed: a sum that cancels exactly is a zero on Arm
// and x86 alike (Guard::fma declines every zero it cannot tie to a zero operand, which a cancelling cross product is not).
inline float fz(Guard& g, float w, float a, float b) {
    const double p = (double)a * (double)b, s = p + (double)w;
    if (s == 0.0) return (float)s;
    return g.fma(w, a, b);
}

struct Vec3 {
    float x, y, z;
};

// The guest's normalisation of a vector: length from y*y, x*x, z*z; not above the tiny bound -> false (the guest zeroes the vector and
// fails, or skips); otherwise the vector times 1 / length. A guard failure leaves g.ok false.
bool normalise(Guard& g, Vec3 v, Vec3& o) {
    float n = g.mul(v.y, v.y);
    n = fz(g, n, v.x, v.x);
    n = fz(g, n, v.z, v.z);
    const float len = g.sqrt(n);
    if (!g.ok) return false;
    if (!(len > f32(kTinyBits))) return false;
    const float inv = g.div(1.0f, len);
    o = {g.mul(v.x, inv), g.mul(v.y, inv), g.mul(v.z, inv)};
    return g.ok;
}

inline float neg(float a) { return f32(bits(a) ^ 0x80000000u); }

}   // namespace

int collider_item_frame(const FrameIn& in, float out[16]) {
    Guard g;
    for (int k = 0; k < 3; k++)
        for (int j = 0; j < 3; j++) g.in(in.row[k][j]);
    for (int j = 0; j < 3; j++) g.in(in.t[j]);
    if (!g.ok) return CF_VALUE;

    // the three axes, normalised (a zero-length axis is the guest's failure exit)
    Vec3 A[3];
    for (int k = 0; k < 3; k++) {
        if (!normalise(g, {in.row[k][0], in.row[k][1], in.row[k][2]}, A[k])) return g.ok ? CF_FAIL : CF_VALUE;
    }
    float T[3] = {in.t[0], in.t[1], in.t[2]};

    // the aim: the unit direction to the shape's other item, when it is far enough away
    if (in.has_tgt) {
        for (int j = 0; j < 3; j++) g.in(in.tgt[j]);
        if (!g.ok) return CF_VALUE;
        const Vec3 d = {g.sub(in.tgt[0], in.t[0]), g.sub(in.tgt[1], in.t[1]), g.sub(in.tgt[2], in.t[2])};
        float n = g.mul(d.y, d.y);
        n = fz(g, n, d.x, d.x);
        n = fz(g, n, d.z, d.z);
        const float len = g.sqrt(n);
        if (!g.ok) return CF_VALUE;
        if (len > f32(kTinyBits)) {
            const float inv = g.div(1.0f, len);
            const Vec3 D = {g.mul(d.x, inv), g.mul(d.y, inv), g.mul(d.z, inv)};
            if (!g.ok) return CF_VALUE;
            int32_t m = in.raw;
            m = (int32_t)((uint32_t)m + ((uint32_t)m >> 31)) >> 1;   // the guest's signed halving
            const bool odd = (in.raw & 1) != 0;
            Vec3 E = {0, 0, 0};
            if (in.b1) {
                if (m == 0) E = in.f4 ? Vec3{neg(D.x), neg(D.y), neg(D.z)} : D;
            } else {
                // the direction in the frame's own coordinates (a 3x3 inverse by cofactors), then a quaternion-style product with the
                // element's four floats, then back into the frame: the aim rotated by the element's offset
                for (int j = 0; j < 4; j++) g.in(in.e[j]);
                if (!g.ok) return CF_VALUE;
                const Vec3 &a0 = A[0], &a1 = A[1], &a2 = A[2];
                float s20 = -g.mul(a2.y, a1.z);
                const float c0 = fz(g, s20, a1.y, a2.z);                       // s21
                s20 = -g.mul(a2.z, a0.y);
                s20 = fz(g, s20, a2.y, a0.z);
                s20 = g.mul(a1.x, s20);
                float det = fz(g, s20, a0.x, c0);
                s20 = -g.mul(a1.y, a0.z);
                s20 = fz(g, s20, a0.y, a1.z);
                const float c1 = s20;                                          // (kept: s20 before it is reused)
                det = fz(g, det, a2.x, c1);
                if (!g.ok) return CF_VALUE;
                if (det == 0.0f) return CF_FAIL;
                const float rdet = g.div(1.0f, det);
                float s23 = neg(a2.y);
                float s24 = -g.mul(a2.x, a1.z), s25 = -g.mul(a2.x, a1.y), s26 = -g.mul(a2.x, a0.z), s27 = -g.mul(a2.x, a0.y);
                s24 = fz(g, s24, a1.x, a2.z);
                s25 = fz(g, s25, a1.x, a2.y);
                s26 = fz(g, s26, a0.x, a2.z);
                s27 = fz(g, s27, a0.x, a2.y);
                s23 = g.mul(a0.z, s23);
                s23 = fz(g, s23, a0.y, a2.z);
                const float s28 = g.mul(c1, rdet);
                float s20b = -g.mul(a1.x, a0.z);
                s24 = -g.mul(s24, rdet);
                const float s21 = g.mul(c0, rdet);
                s25 = g.mul(s25, rdet);
                s26 = g.mul(s26, rdet);
                s27 = -g.mul(s27, rdet);
                s20b = fz(g, s20b, a0.x, a1.z);
                s23 = -g.mul(s23, rdet);
                const float s29 = -g.mul(s20b, rdet);
                float s20c = -g.mul(a1.x, a0.y);
                s20c = fz(g, s20c, a0.x, a1.y);
                const float s22 = g.mul(s20c, rdet);
                // Dp = (X, Y, Z)
                float X = g.mul(s24, D.y);
                X = fz(g, X, s21, D.x);
                float Y = g.mul(s26, D.y);
                X = fz(g, X, s25, D.z);
                Y = fz(g, Y, s23, D.x);
                const float t23 = g.mul(s29, D.y);
                Y = fz(g, Y, s27, D.z);
                float Z = fz(g, t23, s28, D.x);
                Z = fz(g, Z, s22, D.z);
                if (!g.ok) return CF_VALUE;
                const float e0 = in.e[0], e1 = in.e[1], e2 = in.e[2], e3 = in.e[3];
                float q0, q1, q2, q3, t;
                if (!in.f4) {
                    t = -g.mul(Y, e2);  t = fz(g, t, e1, Z);  q0 = fz(g, t, e3, X);
                    t = g.mul(X, e2);   t = fz(g, t, -e0, Z); q1 = fz(g, t, e3, Y);
                    t = -g.mul(X, e1);  t = fz(g, t, e0, Y);  q2 = fz(g, t, e3, Z);
                    t = -g.mul(Y, e1);  t = fz(g, t, -e0, X); q3 = fz(g, t, -e2, Z);
                } else {
                    t = g.mul(Y, e2);   t = fz(g, t, -e1, Z); q0 = fz(g, t, -e3, X);
                    t = -g.mul(X, e2);  t = fz(g, t, e0, Z);  q1 = fz(g, t, -e3, Y);
                    t = g.mul(X, e1);   t = fz(g, t, -e0, Y); q2 = fz(g, t, -e3, Z);
                    t = g.mul(Y, e1);   t = fz(g, t, e0, X);  q3 = fz(g, t, e2, Z);
                }
                // the product of the element's four with (q0 q1 q2 q3): three coefficients of the frame's axes
                float s19 = g.mul(e3, q1), s21b = g.mul(e0, q1);
                float s18 = -g.mul(e2, q1);
                s18 = fz(g, s18, q0, e3);
                s19 = fz(g, s19, q0, e2);
                s21b = fz(g, s21b, -q0, e1);
                s18 = fz(g, s18, q2, e1);
                s19 = fz(g, s19, -q2, e0);
                s21b = fz(g, s21b, q2, e3);
                s18 = fz(g, s18, -q3, e0);
                s19 = fz(g, s19, -q3, e1);
                const float cc = fz(g, s21b, -q3, e2);
                const float ca = s18, cb = s19;
                if (!g.ok) return CF_VALUE;
                if (m == 0) {
                    E.x = fz(g, g.mul(a1.x, cb), a0.x, ca);
                    E.y = fz(g, g.mul(a1.y, cb), a0.y, ca);
                    E.z = fz(g, g.mul(a1.z, cb), a0.z, ca);
                    E.x = fz(g, E.x, a2.x, cc);
                    E.y = fz(g, E.y, a2.y, cc);
                    E.z = fz(g, E.z, a2.z, cc);
                    if (!g.ok) return CF_VALUE;
                }
            }
            if (m == 0) {
                if (odd) return CF_CALL;   // the guest normalises in place through 0x8002b0a0
                A[0] = E;
                // the cross product of the old third axis with the aim, normalised, then the third axis from the aim and that
                Vec3 C;
                float s2 = -g.mul(E.z, A[2].x), s1 = -g.mul(E.y, A[2].z), s3 = -g.mul(E.x, A[2].y);
                s2 = fz(g, s2, A[2].z, E.x);
                s1 = fz(g, s1, A[2].y, E.z);
                s3 = fz(g, s3, A[2].x, E.y);
                float n2 = g.mul(s2, s2);
                n2 = fz(g, n2, s1, s1);
                n2 = fz(g, n2, s3, s3);
                const float len2 = g.sqrt(n2);
                if (!g.ok) return CF_VALUE;
                if (len2 > f32(kTinyBits)) {
                    const float inv2 = g.div(1.0f, len2);
                    C = {g.mul(s1, inv2), g.mul(s2, inv2), g.mul(s3, inv2)};
                } else {
                    C = {0.0f, 0.0f, 0.0f};
                }
                float p5 = -g.mul(C.y, E.z), p6 = -g.mul(C.z, E.x);
                p5 = fz(g, p5, E.y, C.z);
                const float p7 = -g.mul(C.x, E.y);
                p6 = fz(g, p6, E.z, C.x);
                const float p16 = fz(g, p7, E.x, C.y);
                A[1] = C;
                A[2] = {p5, p6, p16};
                if (!g.ok) return CF_VALUE;
            } else if (m == 1 || m == 2) {
                return CF_CALL;   // the guest's modes 1 and 2 normalise in place through 0x8002b0a0
            }
            // any other mode word: the guest changes nothing
        }
    }

    // the post transform: the three rows of four applied to the frame's rows (x, y, z of the axes and the translation as lanes 0..3)
    if (in.has_post) {
        for (int r = 0; r < 3; r++)
            for (int j = 0; j < 4; j++) g.in(in.post[r][j]);
        if (!g.ok) return CF_VALUE;
        const float Rx[4] = {A[0].x, A[1].x, A[2].x, T[0]}, Ry[4] = {A[0].y, A[1].y, A[2].y, T[1]}, Rz[4] = {A[0].z, A[1].z, A[2].z, T[2]};
        float V[3][4];
        for (int r = 0; r < 3; r++) {
            for (int l = 0; l < 4; l++) {
                float v5 = g.mul(Rx[l], in.post[r][0]);
                v5 = fz(g, v5, Ry[l], in.post[r][1]);
                v5 = fz(g, v5, Rz[l], in.post[r][2]);
                V[r][l] = g.add(l == 3 ? in.post[r][3] : 0.0f, v5);
            }
        }
        if (!g.ok) return CF_VALUE;
        for (int k = 0; k < 3; k++) {
            A[k].x = V[0][k];
            A[k].y = V[1][k];
            A[k].z = V[2][k];
        }
        for (int j = 0; j < 3; j++) T[j] = V[j][3];
    }

    // the per-axis scale and the origin
    for (int j = 0; j < 3; j++) g.in(in.sc[j]);
    for (int j = 0; j < 3; j++) g.in(in.off[j]);
    if (in.has_objoff)
        for (int j = 0; j < 3; j++) g.in(in.objoff[j]);
    if (!g.ok) return CF_VALUE;
    for (int k = 0; k < 3; k++) {
        A[k].x = g.mul(A[k].x, in.sc[k]);
        A[k].y = g.mul(A[k].y, in.sc[k]);
        A[k].z = g.mul(A[k].z, in.sc[k]);
    }
    for (int j = 0; j < 3; j++) T[j] = g.add(T[j], in.off[j]);
    if (in.has_objoff)
        for (int j = 0; j < 3; j++) T[j] = g.sub(T[j], in.objoff[j]);
    if (!g.ok) return CF_VALUE;
    const float rows[4][4] = {{A[0].x, A[0].y, A[0].z, 0.0f}, {A[1].x, A[1].y, A[1].z, 0.0f}, {A[2].x, A[2].y, A[2].z, 0.0f}, {T[0], T[1], T[2], 0.0f}};
    std::memcpy(out, rows, sizeof rows);
    return CF_OK;
}

namespace {

struct Reader {
    const ColliderEnv& e;
    template <class T>
    T rd(uint64_t a) const {
        T v;
        std::memcpy(&v, e.at(e.user, a), sizeof v);
        return v;
    }
    uint32_t u32(uint64_t a) const { return rd<uint32_t>(a); }
    uint64_t u64(uint64_t a) const { return rd<uint64_t>(a); }
    uint16_t u16(uint64_t a) const { return rd<uint16_t>(a); }
    uint8_t u8(uint64_t a) const { return rd<uint8_t>(a); }
    float f(uint64_t a) const { return rd<float>(a); }
};

constexpr size_t kMaxStores = 4096;

bool overlaps(const std::vector<ColliderStore>& st, uint64_t a, uint32_t n, bool matrices_only) {
    for (const ColliderStore& s : st) {
        if (matrices_only && s.n != 64) continue;
        if (a < s.addr + s.n && s.addr < a + n) return true;
    }
    return false;
}

}   // namespace

int collider_frames(const ColliderEnv& env, uint64_t S, uint64_t post, std::vector<ColliderStore>& out, ColliderStats& stats) {
    const Reader R{env};
    out.clear();
    const int32_t count = (int32_t)R.u32(S + 0x10);
    if (count < 1) return CF_OK;   // the guest returns 1 before its prologue

    // (re-read per collider by the guest; nothing here writes before the end, so they cannot change)
    const uint64_t recs = R.u64(S + 0x18), sflags = R.u64(S + 0x48);
    const uint64_t owner = R.u64(S + 0x58);
    if (sflags & (1ull << 21)) return CF_MODE;   // another accessor path (virtual calls)
    if (sflags & (1ull << 15)) return CF_MODE;   // the guest's lookup path through 0x8016ae60
    const bool has_post = (sflags & (1ull << 10)) != 0;
    const uint64_t origin = (sflags & (1ull << 20)) ? env.zero_vec : S + 0x128;
    float postm[3][4] = {};
    if (has_post) std::memcpy(postm, env.at(env.user, post), sizeof postm);

    for (uint32_t i = 0; i < (uint32_t)count; i++) {
        const uint64_t rec = recs + (uint64_t)i * 0x78;
        const uint64_t rf = R.u64(rec + 0x18);
        if ((rf & 0xa) != 2) continue;
        if (R.u32(rec + 0x24) == 0) continue;
        do {   // (a break leaves for the guest's per-collider tail, 0x80163798)
            if (rf & 0x10) break;
            if (!owner) return CF_FAIL;
            const uint64_t o28 = R.u64(owner + 0x28);
            if (!o28) return CF_FAIL;
            const uint64_t shape = R.u64(rec);
            if (!shape) return CF_FAIL;
            const float s10 = R.f(rec + 0x20);
            if (!ordinary(s10)) return CF_VALUE;
            if (s10 == 0.0f) break;
            stats.colliders++;
            const int32_t n1 = (int32_t)R.u32(shape + 0x38);
            if (n1 < 1) break;
            if (rf & (1ull << 17)) return CF_MODE;   // the frame is taken from the owner's matrix (a different path)
            if (rf & (1ull << 13)) return CF_MODE;   // a blend through the owner's transform (virtual accessor)
            const uint64_t groups = R.u64(shape + 0x30);
            const int32_t raw = (int32_t)R.u32(rec + 0x34);
            const bool r6 = (rf & (1ull << 6)) != 0;
            if (rf & (1ull << 15)) return CF_MODE;   // the lookup path through 0x8016ae60
            const uint32_t cnt1 = R.u32(owner + 8);
            const uint64_t arr1 = R.u64(owner + 0x10);
            for (int32_t x22 = 0; x22 < n1; x22++) {
                const uint64_t grp = R.u64(groups + (uint64_t)x22 * 8);
                if (!grp) continue;
                const int32_t n2 = (int32_t)R.u32(grp + 0x20);
                if (n2 < 1) continue;
                const uint64_t items = R.u64(grp + 0x18);
                const uint64_t e1 = arr1 + (uint64_t)(i < cnt1 ? i : 0) * 16;
                const uint32_t c2 = R.u32(e1);
                const uint64_t arr2 = R.u64(e1 + 8);
                const uint64_t e2 = arr2 + (uint64_t)((uint32_t)x22 < c2 ? (uint32_t)x22 : 0) * 16;
                const uint32_t c3 = R.u32(e2);
                const uint64_t arr3 = R.u64(e2 + 8);
                for (int32_t x23 = 0; x23 < n2; x23++) {
                    const uint64_t el = arr3 + (uint64_t)((uint32_t)x23 < c3 ? (uint32_t)x23 : 0) * 0xa8;
                    if (overlaps(out, el, 0xa8, false)) return CF_ALIAS;
                    const int64_t a = (int16_t)R.u16(el + 0x68), b = (int16_t)R.u16(el + 0x6a);
                    const uint32_t ef = R.u32(el + 0x7c);
                    if (!(ef & 1) || a == -1 || b == -1) continue;
                    // the owner's object for this bone (the guest checks its getter, then calls its setter's body inline)
                    const uint64_t x10 = R.u64(R.u64(owner + 0x28) + 0x28);
                    if (!x10) return CF_FAIL;
                    const uint64_t obj = R.u64(R.u64(x10 + (uint64_t)a * 8));
                    if (R.u64(R.u64(obj) + 0x78) != R.u64(env.getter_slot)) return CF_VIRTUAL;
                    if (R.u64(R.u64(obj) + 0x70) != R.u64(env.setter_slot)) return CF_VIRTUAL;
                    stats.items++;

                    FrameIn in{};
                    const uint64_t rows = items + (uint64_t)x23 * 0x40;
                    if (overlaps(out, rows, 0x40, false)) return CF_ALIAS;
                    float q[16];
                    std::memcpy(q, env.at(env.user, rows), sizeof q);
                    for (int k = 0; k < 3; k++)
                        for (int j = 0; j < 3; j++) in.row[k][j] = q[4 * k + j];
                    for (int j = 0; j < 3; j++) in.t[j] = q[12 + j];
                    // the blend weight: the guest's direct path needs exactly 1.0
                    {
                        Guard g;
                        const float w = g.mul(s10, R.f(el + 0xa4));
                        if (!g.ok) return CF_VALUE;
                        if (w != 1.0f) return CF_BLEND;
                    }
                    in.has_tgt = false;
                    if (r6) {
                        const int32_t w12 = (int32_t)R.u32(el + 0x70);
                        if (w12 >= 0) {
                            const uint64_t tr = items + (uint64_t)(uint32_t)w12 * 64 + 0x30;
                            if (overlaps(out, tr, 16, false)) return CF_ALIAS;
                            in.has_tgt = true;
                            for (int j = 0; j < 3; j++) in.tgt[j] = R.f(tr + 4 * j);
                        }
                    }
                    in.f4 = (ef & 4) != 0;
                    in.b1 = (ef & 2) != 0;
                    in.raw = raw;
                    if (!in.b1)
                        for (int j = 0; j < 4; j++) in.e[j] = R.f(el + 0x80 + 4 * j);
                    for (int j = 0; j < 3; j++) in.sc[j] = R.f(el + 0x30 + 4 * j);
                    in.has_post = has_post;
                    std::memcpy(in.post, postm, sizeof postm);
                    for (int j = 0; j < 3; j++) in.off[j] = R.f(origin + 4 * j);
                    if (overlaps(out, obj, 0x300, true)) return CF_ALIAS;
                    in.has_objoff = (R.u16(obj + 0x2fc) & 0x100) != 0;
                    if (in.has_objoff)
                        for (int j = 0; j < 3; j++) in.objoff[j] = R.f(obj + 0x2d0 + 4 * j);

                    float res[16];
                    const int why = collider_item_frame(in, res);
                    if (why) return why;

                    const uint64_t mat = R.u64(R.u64(obj + 0xf8) + 0x20) + (uint64_t)(b * 64);
                    if (out.size() + 2 > kMaxStores) return CF_ALIAS;
                    ColliderStore fl{};
                    fl.addr = obj + 0x12;
                    fl.n = 2;
                    uint16_t h = R.u16(obj + 0x12);
                    for (const ColliderStore& s : out)
                        if (s.n == 2 && s.addr == fl.addr) std::memcpy(&h, s.data, 2);
                    h = (uint16_t)(h | 0x280);
                    std::memcpy(fl.data, &h, 2);
                    out.push_back(fl);
                    ColliderStore ms{};
                    ms.addr = mat;
                    ms.n = 64;
                    std::memcpy(ms.data, res, 64);
                    out.push_back(ms);
                }
            }
        } while (false);
        if (R.u8(rec + 0x18) & 0x80) return CF_CALL;   // the guest calls 0x839f93e0 for this collider
    }
    stats.stores = out.size();
    return CF_OK;
}

}   // namespace hl::math
