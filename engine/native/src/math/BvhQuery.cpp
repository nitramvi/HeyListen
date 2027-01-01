// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// The box query of guest 0x81e69500 (hl/math/BvhQuery.h; notes docs/native-engine/b2-g3d.md). Written from the guest's Arm text: every
// float operation is one of its instructions in its order, through arm::Fpu (exact for any operand, flags raised as the guest's).
#include "hl/math/BvhQuery.h"

#include <cstring>

namespace hl::math {

using arm::Fpu;
using arm::bf;
using arm::fb;

namespace {

V4 vadd(Fpu& f, const V4& a, const V4& b) { return {f.add(a[0], b[0]), f.add(a[1], b[1]), f.add(a[2], b[2]), f.add(a[3], b[3])}; }
V4 vsub(Fpu& f, const V4& a, const V4& b) { return {f.sub(a[0], b[0]), f.sub(a[1], b[1]), f.sub(a[2], b[2]), f.sub(a[3], b[3])}; }
V4 vmul(Fpu& f, const V4& a, const V4& b) { return {f.mul(a[0], b[0]), f.mul(a[1], b[1]), f.mul(a[2], b[2]), f.mul(a[3], b[3])}; }
V4 vscale(Fpu& f, const V4& a, float s) { return {f.mul(a[0], s), f.mul(a[1], s), f.mul(a[2], s), f.mul(a[3], s)}; }
V4 vmin(Fpu& f, const V4& a, const V4& b) { return {f.min(a[0], b[0]), f.min(a[1], b[1]), f.min(a[2], b[2]), f.min(a[3], b[3])}; }
V4 vmax(Fpu& f, const V4& a, const V4& b) { return {f.max(a[0], b[0]), f.max(a[1], b[1]), f.max(a[2], b[2]), f.max(a[3], b[3])}; }

// FCMGE of four lanes: the mask of lanes a >= b
std::array<bool, 4> vge(Fpu& f, const V4& a, const V4& b) { return {f.ge(a[0], b[0]), f.ge(a[1], b[1]), f.ge(a[2], b[2]), f.ge(a[3], b[3])}; }

struct Mem {
    const BvhEnv& e;
    const uint8_t* p(uint64_t a) const { return e.at(e.user, a); }
    uint32_t r16(uint64_t a) const { uint16_t v; std::memcpy(&v, p(a), 2); return v; }
    uint32_t r32(uint64_t a) const { uint32_t v; std::memcpy(&v, p(a), 4); return v; }
    uint64_t r64(uint64_t a) const { uint64_t v; std::memcpy(&v, p(a), 8); return v; }
    V4 v4(uint64_t a) const { V4 v; std::memcpy(v.data(), p(a), 16); return v; }
    void st(uint64_t a, const void* q, uint32_t n) const { e.store(e.user, a, q, n); }
};

// the dead-ends of a slab test of the segment (base + dir t): the shared tail of the clip of either end.
// inv = G60 / dir' (a zero or subnormal-exponent lane takes G250), lane 3 = sqrt(den) G60[0]; the hit test and the entry parameters.
bool slab(Fpu& f, const V4& lo, const V4& hi, const V4& base, const V4& dir, const float den[2], const BvhConsts& k, bool b_order,
          float tE[2]) {
    // dir' = dir with a zero lane (either sign) made +0; its exponent mask
    V4 dp;
    std::array<bool, 4> m4;
    for (int i = 0; i < 4; i++) {
        const uint32_t b = fb(dir[i]);
        dp[i] = (b & 0x7fffffffu) == 0 ? 0.0f : dir[i];
        m4[i] = (fb(dp[i]) & 0x7f800000u) == 0;
    }
    const float sq0 = f.sqrt(den[0]), sq1 = f.sqrt(den[1]);
    const V4 dlo = vsub(f, lo, base), dhi = vsub(f, hi, base);   // (the guest subtracts before it divides)
    float s0, s1;
    if (b_order) { s0 = f.mul(sq0, k.g60[0]); s1 = f.mul(sq1, k.g60[1]); }
    else { s0 = f.mul(k.g60[0], sq0); s1 = f.mul(k.g60[1], sq1); }
    (void)s1;
    V4 inv;
    for (int i = 0; i < 4; i++) {
        const float q = f.div(k.g60[i], dp[i]);
        inv[i] = m4[i] ? k.g250[i] : q;
    }
    inv[3] = s0;
    const V4 t0 = vmul(f, dlo, inv), t1 = vmul(f, dhi, inv);
    const V4 mn = vmin(f, t0, t1), mx = vmax(f, t0, t1);
    const float enter = f.max(mn[2], f.max(mn[0], mn[1]));
    const float leave = f.min(mx[2], f.min(mx[0], mx[1]));
    // (both lanes of the guest's 2-lane operations: lane i against G50[i] and G60[i])
    const float e0 = f.max(enter, k.g50[0]), e1 = f.max(enter, k.g50[1]);
    const float x0 = f.min(leave, k.g60[0]), x1 = f.min(leave, k.g60[1]);
    const bool hit0 = f.ge(x0, e0);
    (void)f.ge(x1, e1);
    tE[0] = e0;
    tE[1] = e1;
    return hit0;
}

}   // namespace

uint64_t bvh_hash(uint64_t key) {
    const uint32_t k = 0x9e3779b1u;
    const uint32_t lo = (uint32_t)key, hi = (uint32_t)(key >> 32);
    const uint32_t a = __builtin_bswap32(lo * k), b = __builtin_bswap32(hi * k);
    uint32_t w = k + a;
    w = w + (a >> 2);
    w += b << 6;
    w += 8;
    w ^= b;
    return w;
}

BvhFront bvh_front(Fpu& f, const V4& lo, const V4& hi, const float g150[2]) {
    BvhFront q;
    q.lo = lo;
    q.hi = hi;
    const V4 sp = {g150[0], g150[1], g150[0], g150[1]};
    const V4 half = vmul(f, vsub(f, hi, lo), sp);
    const V4 h2 = vmul(f, half, half);
    const float u = f.add(h2[0], h2[1]);
    q.r2[0] = f.add(u, h2[2]);
    q.r2[1] = f.add(u, h2[3]);
    q.c = vmul(f, vadd(f, hi, lo), sp);
    return q;
}

V4 bvh_xform(Fpu& f, const BvhXform& m, const V4& p) {
    const V4 t0 = vscale(f, m.m0, p[0]), t1 = vscale(f, m.m1, p[1]), t2 = vscale(f, m.m2, p[2]);
    const V4 s = vadd(f, t0, t1);
    return vadd(f, m.m3, vadd(f, t2, s));
}

bool bvh_leaf_front(Fpu& f, const BvhFront& q, const V4& v7, BvhLeaf& L) {
    const V4 a = vsub(f, L.A, q.c);
    L.d = vsub(f, L.B, L.A);
    const V4& d = L.d;
    // the cross product in the guest's lane order: X = (a0 d1 - d0 a1, a1 d2 - d1 a2, a2 d0 - d2 a0, a3 d1 - d3 a1)
    const V4 l1 = {a[1], a[2], a[0], a[1]}, l2 = {d[1], d[2], d[0], d[1]};
    const V4 p1 = vmul(f, d, l1), p2 = vmul(f, a, l2);
    const V4 X = vsub(f, p2, p1);
    const V4 C = {X[1], X[2], X[0], 0.0f};
    const V4 W = vmul(f, v7, C);
    const float s01 = f.add(W[0], W[1]);
    const float s = f.add(s01, W[2]);
    (void)f.add(s01, W[3]);
    if (f.lt_zero(s)) return false;
    L.e = vsub(f, L.A, L.B);
    const V4 t = vmul(f, a, L.e);
    const float num = f.add(t[2], f.add(t[0], t[1]));
    const V4 sq = vmul(f, L.e, L.e);
    const float den = f.add(sq[2], f.add(sq[0], sq[1]));
    L.den[0] = L.den[1] = den;
    const float quo = f.div(num, den);
    const float tq = f.max(f.minnm(quo, 1.0f), 0.0f);
    const V4 off = vmul(f, L.e, V4{tq, tq, tq, tq});
    const V4 g = vsub(f, a, off);
    const V4 g2 = vmul(f, g, g);
    const float u = f.add(g2[0], g2[1]);
    const float d0 = f.add(u, g2[2]), d1 = f.add(u, g2[3]);
    const bool far0 = f.ge(d0, q.r2[0]);
    (void)f.ge(d1, q.r2[1]);
    return !far0;
}

int bvh_leaf_clip(Fpu& f, const BvhFront& q, const BvhConsts& k, BvhLeaf& L) {
    const auto aa = vge(f, q.hi, L.A);
    auto ab = vge(f, L.A, q.lo);
    const auto ba = vge(f, L.B, q.lo);
    const auto bb = vge(f, q.hi, L.B);
    const bool Ain = aa[0] && ab[0] && aa[1] && ab[1] && aa[2] && ab[2];
    const bool Bin = ba[0] && bb[0] && ba[1] && bb[1] && ba[2] && bb[2];
    if (Ain && Bin) return 1;
    float tE[2];
    if (!Ain) {
        if (!slab(f, q.lo, q.hi, L.A, L.d, L.den, k, false, tE)) return 0;
        const V4 tv = {tE[0], tE[1], tE[0], tE[1]};
        L.A = vadd(f, L.A, vmul(f, L.d, tv));
        if (Bin) return 1;
    }
    if (!slab(f, q.lo, q.hi, L.B, L.e, L.den, k, true, tE)) return 0;
    const V4 tv = {tE[0], tE[1], tE[0], tE[1]};
    L.B = vadd(f, L.B, vmul(f, L.e, tv));
    return 1;
}

void bvh_query(const BvhEnv& env, const BvhArgs& A, BvhStats& st) {
    const Mem m{env};
    Fpu f;
    f.fz = A.fz;
    const uint64_t P = A.sys, G = A.consts;
    const auto setptr = [&](uint64_t id) -> uint64_t {
        const int32_t k = (int32_t)(uint32_t)(id >> 31);
        return m.r64(m.r64(P + 0x40) + (uint64_t)((int64_t)k * 0x120));
    };
    const V4 v7 = m.v4(setptr(A.handle) + 0xc0);
    float g150[2];
    std::memcpy(g150, m.p(G + 0x150), 8);
    BvhConsts K;
    K.g60 = m.v4(G + 0x60);
    K.g250 = m.v4(G + 0x250);
    std::memcpy(K.g50, m.p(G + 0x50), 8);
    const V4 lo = m.v4(A.box), hi = m.v4(A.box + 16);
    const BvhFront Q = bvh_front(f, lo, hi, g150);

    // the table (128 slots of -1) and the stack's first entry
    {
        uint8_t ones[0x400];
        std::memset(ones, 0xff, sizeof ones);
        m.st(A.table, ones, sizeof ones);
        const uint64_t e[2] = {A.handle, ~0ull};
        m.st(A.stack, e, 16);
    }
    uint32_t cap = 0x80, used = 0, cnt = 1;
    const auto slot = [&](uint32_t i) { return A.table + (uint64_t)(int64_t)(int32_t)i * 8; };

    const auto append = [&](const V4& a, const V4& b) -> bool {   // the output list; true when it is full
        const uint64_t L = A.out;
        const uint64_t base = m.r64(L);
        const int32_t n = (int32_t)m.r32(L + 8);
        m.st(base + (uint64_t)((int64_t)n * 16), a.data(), 16);
        const uint64_t base2 = m.r64(L);
        m.st(base2 + (uint64_t)((int64_t)(int32_t)(uint32_t)(n + 1) * 16), b.data(), 16);
        const uint32_t n2 = (uint32_t)n + 2;
        const uint32_t capw = m.r32(L + 12) & 0x7fffffffu;
        m.st(L + 8, &n2, 4);
        st.appended++;
        return n2 == capw;
    };
    // the segment of a leaf, whole (the "came from" leaf of a rejected link): ends transformed by its set's matrix
    const auto load_xf = [&](uint64_t S) { return BvhXform{m.v4(S + 0x60), m.v4(S + 0x70), m.v4(S + 0x80), m.v4(S + 0x90)}; };
    const auto leaf_ptrs = [&](uint64_t T, int32_t i0, int32_t i1, V4& p0, V4& p1) {
        const int32_t n40 = (int32_t)m.r32(T + 0x40);
        const uint64_t Aa = m.r64(T + 0x38), Bb = m.r64(T + 0xf0);
        const auto pt = [&](int32_t i) { return (i < n40) ? Aa + (uint64_t)((int64_t)i * 16) : Bb + (uint64_t)((int64_t)(int32_t)((uint32_t)i - (uint32_t)n40) * 16); };
        p0 = m.v4(pt(i0));
        p1 = m.v4(pt(i1));
    };

    bool full = false;
    while (!full) {
        if (cnt == 0) break;
        // ---- pop ----
        cnt--;
        const uint64_t id = m.r64(A.stack + (uint64_t)cnt * 16), aux = m.r64(A.stack + (uint64_t)cnt * 16 + 8);
        st.popped++;
        if ((int32_t)cap >= 2) {
            const uint32_t mask = cap - 1;
            uint32_t ix = (uint32_t)bvh_hash(id) & mask;
            bool found = false;
            for (;;) {
                const uint64_t v = m.r64(slot(ix));
                if (v == ~0ull) break;
                if (v == id) { found = true; break; }
                ix = (ix + 1) & mask;
            }
            if (found && (int32_t)cap > (int32_t)ix) continue;
        }
        if ((int32_t)(used << 1) >= (int32_t)cap) break;   // the set is full: the guest stops here

        // ---- the node: its set, tree and record ----
        const uint64_t S = setptr(id);
        const uint64_t T = m.r64(S + 0x20);
        const uint32_t n20 = m.r32(T + 0x20);
        uint32_t idx = (uint32_t)id & 0x7fffffffu;   // w21
        uint64_t nodeBase;
        if ((int32_t)idx < (int32_t)n20) {
            uint32_t w13 = 0;
            bool direct = false;
            if (m.r32(T + 0x98) == 0) w13 = idx;
            else {
                const uint32_t r = m.r32(m.r64(T + 0x90) + (uint64_t)(id & 0x7fffffffu) * 4);
                if (r == 0xffffffffu) direct = true;
                else w13 = r;
            }
            if (direct) nodeBase = m.r64(T + 0x18);
            else { nodeBase = m.r64(T + 0xb0); idx = w13; }
        } else {
            nodeBase = m.r64(T + 0xd0);
            idx = idx - n20;
        }
        const uint64_t rec = nodeBase + (uint64_t)((int64_t)(int32_t)idx * 12);   // x28
        if (A.has_filter) {
            if (!(env.node_filter(env.user, id, rec) & 1)) {
                // a rejected node: its "came from" leaf is appended whole
                st.rejected++;
                if (aux == ~0ull) continue;
                const uint64_t S2 = setptr(aux);
                const uint64_t T2 = m.r64(S2 + 0x20);
                const uint32_t w10 = (uint32_t)aux & 0x7fffffffu;
                const uint32_t n30 = m.r32(T2 + 0x30);
                uint32_t li;
                uint64_t arr;
                if ((int32_t)w10 < (int32_t)n30) {
                    uint32_t w11;
                    if (m.r32(T2 + 0x78) == 0) w11 = w10;
                    else w11 = m.r32(m.r64(T2 + 0x70) + (uint64_t)(aux & 0x7fffffffu) * 4);
                    arr = (w11 == 0xffffffffu) ? m.r64(T2 + 0x28) : m.r64(T2 + 0xc0);
                    li = (w11 == 0xffffffffu) ? w10 : w11;
                } else {
                    arr = m.r64(T2 + 0xe0);
                    li = w10 - n30;
                }
                const uint64_t R = arr + (uint64_t)((int64_t)(int32_t)li * 24);
                const int32_t i0 = (int32_t)m.r32(R), i1 = (int32_t)m.r32(R + 4);
                V4 p0, p1;
                leaf_ptrs(T2, i0, i1, p0, p1);
                const BvhXform xf = load_xf(S2);
                const V4 a = bvh_xform(f, xf, p0), b = bvh_xform(f, xf, p1);
                if (append(a, b)) full = true;
                continue;
            }
        }
        // ---- accepted: insert the id ----
        {
            const uint64_t mask = (uint64_t)(int64_t)(int32_t)cap - 1;
            uint32_t w11 = (uint32_t)bvh_hash(id) & (uint32_t)mask;
            uint64_t x9 = (uint64_t)(int64_t)(int32_t)w11;
            uint32_t added;
            uint64_t v = m.r64(slot((uint32_t)x9));
            if (v == ~0ull) added = 1;
            else if (v == id) added = 0;
            else {
                uint32_t w9 = (uint32_t)x9;
                for (;;) {
                    w9++;
                    x9 = (uint64_t)(int64_t)(int32_t)w9 & mask;
                    v = m.r64(A.table + x9 * 8);
                    if (v == ~0ull) { added = 1; break; }
                    if (v == id) { added = 0; break; }
                    w9 = (uint32_t)x9;
                }
            }
            used += added;
            m.st(A.table + x9 * 8, &id, 8);
            st.visited++;
        }
        const int32_t nchild = (int16_t)m.r16(rec + 8);
        if (nchild < 1) continue;
        const int64_t first = (int32_t)m.r32(rec);   // x10
        const int64_t setbits = (int64_t)(int32_t)(uint32_t)(id >> 31);
        const uint64_t x17 = (uint64_t)setbits << 31;
        for (int64_t j = 0;;) {
            // ---- one child leaf ----
            const uint32_t w12 = (uint32_t)((uint64_t)j + (uint32_t)first);
            const uint32_t n30 = m.r32(T + 0x30);
            const uint64_t x8 = (uint64_t)(first + j);
            uint64_t arr;
            uint32_t w10;
            if ((int32_t)w12 < (int32_t)n30) {
                bool raw = false;
                if (m.r32(T + 0x78) == 0) { w10 = w12; raw = (w12 == 0xffffffffu); }
                else {
                    w10 = m.r32(m.r64(T + 0x70) + x8 * 4);
                    raw = (w10 == 0xffffffffu);
                }
                if (raw) { arr = m.r64(T + 0x28); w10 = w12; }
                else arr = m.r64(T + 0xc0);
            } else {
                arr = m.r64(T + 0xe0);
                w10 = (uint32_t)first + (uint32_t)j - n30;
            }
            const uint64_t R = arr + (uint64_t)((int64_t)(int32_t)w10 * 24);
            bool skip = false;
            if (aux != ~0ull) {
                const int64_t rc = (int32_t)m.r32(R + 0xc);
                if (rc != -1) {
                    const uint32_t t180 = m.r32(T + 0x180), w13 = m.r32(R + 8);
                    const uint32_t ws = w13 == 0xffffffffu ? t180 : w13;
                    const uint64_t cand = (uint64_t)rc | ((uint64_t)(int64_t)(int32_t)ws << 31);
                    skip = cand == aux;
                }
            }
            if (!skip) {
                st.leaves++;
                const int32_t i0 = (int32_t)m.r32(R), i1 = (int32_t)m.r32(R + 4);
                V4 p0, p1;
                leaf_ptrs(T, i0, i1, p0, p1);
                const BvhXform xf = load_xf(S);
                BvhLeaf L;
                L.A = bvh_xform(f, xf, p0);
                L.B = bvh_xform(f, xf, p1);
                if (bvh_leaf_front(f, Q, v7, L)) {
                    const uint32_t link = m.r32(R + 0xc);
                    const uint8_t flag = *m.p(R + 0x14);
                    const bool has_link = !(flag & 0x20) && link != 0xffffffffu;
                    const uint64_t lid = x17 | x8;
                    bool follow;
                    if (has_link && A.has_filter) follow = (env.leaf_filter(env.user, lid) & 1) != 0;
                    else follow = has_link;
                    if (follow) {
                        if ((int32_t)cnt <= 0x3f) {
                            uint64_t next;
                            if (link == 0xffffffffu) next = ~0ull;
                            else {
                                const uint32_t t180 = m.r32(T + 0x180), w10b = m.r32(R + 8);
                                const uint32_t ws = w10b == 0xffffffffu ? t180 : w10b;
                                next = (uint64_t)(int64_t)(int32_t)m.r32(R + 0x10) | ((uint64_t)(int64_t)(int32_t)ws << 31);
                            }
                            const uint64_t e[2] = {next, lid};
                            m.st(A.stack + (uint64_t)cnt * 16, e, 16);
                            cnt++;
                            st.links++;
                        }
                    } else if (bvh_leaf_clip(f, Q, K, L)) {
                        if (append(L.A, L.B)) { full = true; break; }
                    }
                }
            }
            // next child: the guest re-reads the count
            const int32_t nc = (int16_t)m.r16(rec + 8);
            j++;
            if ((int32_t)j >= nc) break;
        }
    }
    st.flags = f.flags;
}

}   // namespace hl::math
