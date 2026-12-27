// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the lazy pose accessor of hl/math/PoseSync.h. The guest's order of reads and of fused operations is kept
// (the sequences below name the guest's vector registers in their comments); every store is deferred to the caller as an edit, and
// reads that follow a store of this call see it (the edit lists are the overlay), so the answer is the translation's while a call
// that gives up has written nothing.
#include "hl/math/PoseSync.h"

#include <cstring>

#include "hl/math/Exact.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

struct Mem {
    const uint8_t* b;
    uint8_t u8(uint64_t a) const { return b[a]; }
    uint16_t u16(uint64_t a) const { uint16_t v; std::memcpy(&v, b + a, 2); return v; }
    uint32_t u32(uint64_t a) const { uint32_t v; std::memcpy(&v, b + a, 4); return v; }
    uint64_t u64(uint64_t a) const { uint64_t v; std::memcpy(&v, b + a, 8); return v; }
};

constexpr uint64_t kRow = 0x1c;
constexpr uint32_t kMaxChain = 4096;

inline float neg(float x) { return f32(bits(x) ^ 0x80000000u); }

struct Range {
    uint64_t lo, hi;
};
inline bool overlap(const Range& a, const Range& b) { return a.lo < b.hi && b.lo < a.hi; }

struct Work {
    Mem m;
    PoseSyncOut* o;
    Guard g;
    bool full = false;

    uint8_t flag_get(uint64_t addr) const {
        for (uint32_t i = 0; i < o->nflags; i++)
            if (o->flag[i].addr == addr) return o->flag[i].value;
        return m.u8(addr);
    }
    void flag_set(uint64_t addr, uint8_t v) {
        for (uint32_t i = 0; i < o->nflags; i++)
            if (o->flag[i].addr == addr) { o->flag[i].value = v; return; }
        if (o->nflags >= kPoseMaxEdits) { full = true; return; }
        o->flag[o->nflags].addr = addr;
        o->flag[o->nflags].value = v;
        o->nflags++;
    }
    PoseRowEdit* row_find(uint64_t addr) {
        for (uint32_t i = 0; i < o->nrows; i++)
            if (o->row[i].addr == addr) return &o->row[i];
        return nullptr;
    }
    // the float at +4k of the row, as the guest would read it now
    float rd(uint64_t row, uint32_t k) {
        const PoseRowEdit* e = row_find(row);
        if (e && (e->words >> k & 1)) return e->v[k];
        float f;
        std::memcpy(&f, m.b + row + 4 * k, 4);
        return f;
    }
    float rdc(uint64_t row, uint32_t k) { return g.in(rd(row, k)); }   // (a read the arithmetic uses: it must be an ordinary value)
    void wr(uint64_t row, uint32_t k, float v) {
        PoseRowEdit* e = row_find(row);
        if (!e) {
            if (o->nrows >= kPoseMaxEdits) { full = true; return; }
            e = &o->row[o->nrows++];
            e->addr = row;
            e->words = 0;
        }
        e->words |= 1u << k;
        e->v[k] = v;
    }
    // a raw copy of the 28 bytes at src to the row at dst (the guest's integer loads and stores: no value is looked at)
    void copy_row(uint64_t dst, uint64_t src) {
        float w[7];
        for (uint32_t k = 0; k < 7; k++) w[k] = rd(src, k);
        for (uint32_t k = 0; k < 7; k++) wr(dst, k, w[k]);
    }
};

}   // namespace

int pose_model_space(const PoseSyncArgs& a, PoseSyncOut& o) {
    Work w{{a.mem}, &o, {}, false};
    const Mem& m = w.m;
    const uint64_t P = a.pose;
    const uint32_t i = a.index;
    o.nflags = o.nrows = o.combined = 0;
    o.ret = 0;

    const uint32_t nfl = m.u32(P + 0x60);
    const uint64_t F = m.u64(P + 0x68);
    const uint32_t cntA = m.u32(P + 0x10);
    const uint64_t Ap = m.u64(P + 0x18);
    if (!F) return 3;
    const uint32_t t0 = i < nfl ? i : 0;
    if (!(m.u8(F + (uint64_t)(int64_t)(int32_t)t0) & 2)) {   // the bone's model transform is current: its address, nothing written
        o.ret = i >= cntA ? Ap : Ap + (uint64_t)((int64_t)(int32_t)i * (int64_t)kRow);
        return 0;
    }

    const uint32_t cntB = m.u32(P + 0x20);
    const uint64_t Bp = m.u64(P + 0x28);
    const uint64_t S = m.u64(P + 8);
    if (!Ap || !Bp || !S || (int32_t)i < 0) return 3;
    const uint32_t npar = m.u32(S + 0x18);
    const uint64_t PA = m.u64(S + 0x20);
    if (!PA) return 3;

    // the two written arrays against everything the call reads or writes (extents as the guest's clamped indices reach them)
    const Range rA{Ap, Ap + kRow * (cntA ? cntA : 1)}, rF{F, F + (nfl ? nfl : 1)}, rB{Bp, Bp + kRow * (cntB ? cntB : 1)};
    const Range rP{P, P + 0x70}, rS{S, S + 0x28}, rPA{PA, PA + 4ull * (npar ? npar : 1)};
    const Range* reads[] = {&rB, &rP, &rS, &rPA};
    if (overlap(rA, rF)) return 1;
    for (const Range* r : reads)
        if (overlap(rA, *r) || overlap(rF, *r)) return 1;

    // 1. the chain of stale bones up to the first current one (or a root), marked as it is walked
    int32_t cur = (int32_t)i, r;
    for (uint32_t it = 0;; it++) {
        if (it > kMaxChain) return 3;
        if (!(cur >= 0 && cur < (int32_t)npar)) goto root;
        {
            const int32_t pidx = (int32_t)(int16_t)m.u16(PA + ((uint64_t)(uint32_t)cur << 2));
            if (pidx == -1) goto root;
            if (pidx < -1) return 3;
            const uint32_t fi = (uint32_t)cur < nfl ? (uint32_t)cur : 0;
            w.flag_set(F + fi, (uint8_t)(w.flag_get(F + fi) | 8));
            const uint32_t t = nfl > (uint32_t)pidx ? (uint32_t)pidx : 0;
            const uint8_t fb = w.flag_get(F + (uint64_t)(int64_t)(int32_t)t);
            cur = pidx;
            if (fb & 2) continue;
            r = pidx;
            break;
        }
    root:
        {   // a root (or a bone outside the skeleton): its model transform is its local one, and it is current
            const uint32_t eb = (uint32_t)cur < cntB ? (uint32_t)cur : 0, ea = (uint32_t)cur < cntA ? (uint32_t)cur : 0;
            w.copy_row(Ap + (uint64_t)((int64_t)(int32_t)ea * (int64_t)kRow), Bp + (uint64_t)((int64_t)(int32_t)eb * (int64_t)kRow));
            const uint32_t fi = (uint32_t)cur < nfl ? (uint32_t)cur : 0;
            w.flag_set(F + fi, (uint8_t)(w.flag_get(F + fi) & ~2u));
            r = cur;
            break;
        }
    }
    if (w.full) return 3;

    // 2. from the bone after it to bone i: the marked ones are combined with their parent's model transform
    if (r < (int32_t)i) {
        if ((uint32_t)((int32_t)i - r) > kMaxChain) return 3;
        int64_t x13 = r;
        const int64_t x8 = (int32_t)i;
        uint32_t w9 = (uint32_t)r + 1;
        for (;;) {
            const int64_t k = x13 + 1;
            const uint64_t fidx = nfl > w9 ? (uint64_t)k : 0;
            const uint8_t fb = w.flag_get(F + fidx);
            if (fb & 8) {
                const int32_t pk = (int32_t)npar > (int32_t)w9 ? (int32_t)(int16_t)m.u16(PA + ((uint64_t)(uint32_t)k << 2)) : -1;
                const uint64_t dsti = cntA > w9 ? (uint64_t)k : 0;
                const uint32_t pe = (uint32_t)pk < cntA ? (uint32_t)pk : 0;
                const uint64_t loci = cntB > w9 ? (uint64_t)k : 0;
                const uint64_t dst = Ap + dsti * kRow, par = Ap + (uint64_t)((int64_t)(int32_t)pe * (int64_t)kRow), loc = Bp + loci * kRow;

                // the translation: the parent's rotation (p0 p1 p2 p3 = x y z w) applied to the local translation, plus the parent's
                const float p0 = w.rdc(par, 0), p1 = w.rdc(par, 1), p2 = w.rdc(par, 2), p3 = w.rdc(par, 3);
                const float l4 = w.rdc(loc, 4), l5 = w.rdc(loc, 5), l6 = w.rdc(loc, 6);
                Guard& g = w.g;
                auto fmadd = [&](float a, float n, float mm) { return g.fma(a, n, mm); };   // a + n m
                auto fmsub = [&](float a, float n, float mm) { return g.fma(a, neg(n), mm); };   // a - n m
                auto fnmul = [&](float n, float mm) { return neg(g.mul(n, mm)); };
                float s16 = g.mul(p2, l4);          // fmul   s16, s0, s4
                float s5 = fnmul(l5, p2);           // fnmul  s5, s3, s0
                float s17 = fnmul(l4, p1);          // fnmul  s17, s4, s6
                s5 = fmadd(s5, p1, l6);             // fmadd  s5, s6, s1, s5
                s17 = fmadd(s17, p0, l5);           // fmadd  s17, s7, s3, s17
                s16 = fmsub(s16, p0, l6);           // fmsub  s16, s7, s1, s16
                s5 = fmadd(s5, p3, l4);             // fmadd  s5, s2, s4, s5
                s17 = fmadd(s17, p3, l6);           // fmadd  s17, s2, s1, s17
                s16 = fmadd(s16, p3, l5);           // fmadd  s16, s2, s3, s16
                float s3 = fnmul(l5, p1);           // fnmul  s3, s3, s6
                s3 = fmsub(s3, p0, l4);             // fmsub  s3, s7, s4, s3
                float s1 = fmsub(s3, p2, l6);       // fmsub  s1, s0, s1, s3
                s3 = fnmul(p2, s16);                // fnmul  s3, s0, s16
                float s4 = g.mul(p3, s16);          // fmul   s4, s2, s16
                s16 = g.mul(p0, s16);               // fmul   s16, s7, s16
                s3 = fmadd(s3, s5, p3);             // fmadd  s3, s5, s2, s3
                s4 = fmadd(s4, s5, p2);             // fmadd  s4, s5, s0, s4
                s5 = fmsub(s16, s5, p1);            // fmsub  s5, s5, s6, s16
                s3 = fmadd(s3, s17, p1);            // fmadd  s3, s17, s6, s3
                s4 = fmsub(s4, s17, p0);            // fmsub  s4, s17, s7, s4
                s5 = fmadd(s5, s17, p3);            // fmadd  s5, s17, s2, s5
                s3 = fmsub(s3, s1, p0);             // fmsub  s3, s1, s7, s3
                s4 = fmsub(s4, s1, p1);             // fmsub  s4, s1, s6, s4
                s1 = fmsub(s5, s1, p2);             // fmsub  s1, s1, s0, s5
                const float p4 = w.rdc(par, 4), p5 = w.rdc(par, 5);
                const float d4 = g.add(p4, s3), d5 = g.add(p5, s4);   // fadd s3, s5, s3 / fadd s4, s16, s4
                w.wr(dst, 4, d4);
                w.wr(dst, 5, d5);
                const float p6 = w.rdc(par, 6);   // (read after the two stores above: the overlay answers as memory would)
                w.wr(dst, 6, g.add(p6, s1));      // fadd s1, s3, s1

                // the rotation: the parent's quaternion times the local one
                const float l2 = w.rdc(loc, 2), l3 = w.rdc(loc, 3), l0 = w.rdc(loc, 0), l1 = w.rdc(loc, 1);
                s17 = g.mul(p0, l3);                // fmul   s17, s7, s5
                s4 = fnmul(l0, p0);                 // fnmul  s4, s1, s7
                float s18 = fnmul(l2, p0);          // fnmul  s18, s16, s7
                s4 = fmadd(s4, p3, l3);             // fmadd  s4, s2, s5, s4
                s18 = fmadd(s18, p3, l1);           // fmadd  s18, s2, s3, s18
                s17 = fmadd(s17, p3, l0);           // fmadd  s17, s2, s1, s17
                s4 = fmsub(s4, p1, l1);             // fmsub  s4, s6, s3, s4
                s18 = fmadd(s18, p1, l3);           // fmadd  s18, s6, s5, s18
                s17 = fmadd(s17, p1, l2);           // fmadd  s17, s6, s16, s17
                s18 = fmadd(s18, p2, l0);           // fmadd  s18, s0, s1, s18
                s4 = fmsub(s4, p2, l2);             // fmsub  s4, s0, s16, s4
                s17 = fmsub(s17, p2, l1);           // fmsub  s17, s0, s3, s17
                const float t3 = g.mul(p0, l1);     // fmul   s3, s7, s3
                const float t2 = fmadd(t3, p3, l2); // fmadd  s2, s2, s16, s3
                w.wr(dst, 0, s17);
                w.wr(dst, 1, s18);
                const float t1 = fmsub(t2, p1, l0); // fmsub  s1, s6, s1, s2
                const float t0q = fmadd(t1, p2, l3);   // fmadd  s0, s0, s5, s1
                w.wr(dst, 2, t0q);
                w.wr(dst, 3, s4);
                o.combined++;

                const uint8_t cur_fb = w.flag_get(F + fidx);
                w.flag_set(F + fidx, (uint8_t)(cur_fb & ~8u & ~2u));
                if (w.full || !g.ok) return w.full ? 3 : 2;
            }
            w9++;
            x13 = k;
            if (x8 == k) break;
        }
    }

    // 3. bone i's quaternion normalised when it is long enough; the answer is its address
    const uint32_t e = i < cntA ? i : 0;
    const uint64_t row = Ap + (uint64_t)((int64_t)(int32_t)e * (int64_t)kRow);
    {
        Guard& g = w.g;
        const float q0 = w.rdc(row, 0), q1 = w.rdc(row, 1), q2 = w.rdc(row, 2), q3 = w.rdc(row, 3);
        float n = g.mul(q0, q0);        // fmul   s4, s0, s0
        n = g.fma(n, q3, q3);           // fmadd  s4, s3, s3, s4
        n = g.fma(n, q1, q1);           // fmadd  s4, s1, s1, s4
        n = g.fma(n, q2, q2);           // fmadd  s4, s2, s2, s4
        n = g.sqrt(n);                  // fsqrt  s4, s4
        if (n > f32(0x29cccccdu)) {
            const float inv = g.div(1.0f, n);
            const float r0 = g.mul(inv, q0), r1 = g.mul(inv, q1), r3 = g.mul(q3, inv), r2 = g.mul(inv, q2);
            w.wr(row, 0, r0);
            w.wr(row, 1, r1);
            w.wr(row, 2, r2);
            w.wr(row, 3, r3);
        }
    }
    if (w.full) return 3;
    if (!w.g.ok) return 2;
    o.ret = row;
    return 0;
}

}   // namespace hl::math
