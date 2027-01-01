// Copyright (C) 2026 Sacrappy
// Additional terms under GNU GPL v3 section 7(b): see ADDITIONAL-TERMS.md

// HeyListen native engine: the lazy world-transform lookup of hl/math/PoseWorld.h, the guest's sequence of operations in its
// order. The fused multiply-adds are Guard::fma (one rounding, the translation's rules); FNMUL is the product negated; every
// store is held back in the overlay (what the guest would have stored by now, which its later loads see) until the end.
#include "hl/math/PoseWorld.h"

#include <cstring>

#include "hl/math/Exact.h"
#include "hl/math/FmaZero.h"

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace hl::math {

namespace {

struct Mem {
    const uint8_t* m;
    uint32_t u32(uint64_t a) const { uint32_t v; std::memcpy(&v, m + a, 4); return v; }
    uint64_t u64(uint64_t a) const { uint64_t v; std::memcpy(&v, m + a, 8); return v; }
    int32_t s16(uint64_t a) const { int16_t v; std::memcpy(&v, m + a, 2); return v; }
    float f(uint64_t a) const { float v; std::memcpy(&v, m + a, 4); return v; }
};

// the floats of one transform: x y z w (the quaternion), then a position
struct Xf {
    float q[4], p[3];
};

struct State {
    Mem g;
    PoseWorldOut& o;
    uint64_t wb, fl;   // the world array and the flag array
    uint32_t A, F;
    State(const uint8_t* mem, PoseWorldOut& out) : g{mem}, o(out) {}

    uint8_t flag_at(uint64_t i) const {
        const uint64_t a = fl + i;
        for (int k = o.n_flags - 1; k >= 0; k--)
            if (o.flag[k].addr == a) return o.flag[k].val;
        return g.m[a];
    }
    bool set_flag(uint64_t i, uint8_t v) {
        const uint64_t a = fl + i;
        for (int k = o.n_flags - 1; k >= 0; k--)
            if (o.flag[k].addr == a) { o.flag[k].val = v; return true; }
        if (o.n_flags == PoseWorldOut::kMaxFlags) return false;
        o.flag[o.n_flags].addr = a;
        o.flag[o.n_flags++].val = v;
        return true;
    }
    // the 28 bytes of the world slot at guest address a (what the guest would read now)
    void slot_bytes(uint64_t a, uint8_t b[28]) const {
        for (int k = o.n_slots - 1; k >= 0; k--)
            if (o.slot[k].addr == a) { std::memcpy(b, o.slot[k].b, 28); return; }
        std::memcpy(b, g.m + a, 28);
    }
    bool put_slot(uint64_t a, const uint8_t b[28]) {
        for (int k = o.n_slots - 1; k >= 0; k--)
            if (o.slot[k].addr == a) { std::memcpy(o.slot[k].b, b, 28); return true; }
        if (o.n_slots == PoseWorldOut::kMaxSlots) return false;
        o.slot[o.n_slots].addr = a;
        std::memcpy(o.slot[o.n_slots++].b, b, 28);
        return true;
    }
};

inline float fl4(const uint8_t* p) { float v; std::memcpy(&v, p, 4); return v; }
inline void put4(uint8_t* p, float v) { std::memcpy(p, &v, 4); }

inline bool overlaps(uint64_t a0, uint64_t a1, uint64_t b0, uint64_t b1) { return a0 < b1 && b0 < a1; }

}   // namespace

int pose_world(const uint8_t* mem, uint64_t pose, uint32_t index, PoseWorldOut& out) {
    out.n_slots = out.n_flags = 0;
    State s(mem, out);
    const Mem& g = s.g;
    s.F = g.u32(pose + 0x60);
    s.fl = g.u64(pose + 0x68);
    const uint32_t F = s.F;
    s.A = g.u32(pose + 0x10);
    s.wb = g.u64(pose + 0x18);
    const uint32_t A = s.A;
    const uint64_t wb = s.wb, fl = s.fl;
    auto wslot = [&](uint32_t i) { return wb + (uint64_t)((int64_t)(int32_t)(i < A ? i : 0) * 0x1c); };

    // a clean bone: the answer is its world slot, nothing stored
    if (!(g.m[fl + (int64_t)(int32_t)(index < F ? index : 0)] & 2)) {
        out.result = wslot(index);
        return 0;
    }

    const uint64_t H = g.u64(pose + 8), lb = g.u64(pose + 0x28);
    const uint32_t B = g.u32(pose + 0x20);
    const int32_t n = (int32_t)g.u32(H + 0x18);
    const uint64_t pt = g.u64(H + 0x20);
    // the arrays the guest stores into (the world array, the flag bytes) must not overlap anything it reads or each other
    const uint64_t w0 = wb, w1 = wb + (uint64_t)(A ? A : 1) * 0x1c, f0 = fl, f1 = fl + (F ? F : 1);
    const uint64_t l0 = lb, l1 = lb + (uint64_t)(B ? B : 1) * 0x1c, t0 = pt, t1 = pt + (uint64_t)(n > 0 ? n : 1) * 4;
    if (overlaps(w0, w1, f0, f1)) return 3;
    for (int i = 0; i < 2; i++) {
        const uint64_t a0 = i ? f0 : w0, a1 = i ? f1 : w1;
        if (overlaps(a0, a1, pose, pose + 0x70) || overlaps(a0, a1, H, H + 0x28) || overlaps(a0, a1, l0, l1) || overlaps(a0, a1, t0, t1)) return 3;
    }

    Guard gd;
    // ---- up the chain: mark (bit 3) every dirty bone with a parent, stop at a clean parent or a root
    int32_t cur = (int32_t)index, par = 0;
    for (int steps = 0;; steps++) {
        if (steps > PoseWorldOut::kMaxSteps) return 3;
        bool root;
        if (!(cur < n && cur >= 0)) {
            root = true;
        } else {
            par = g.s16(pt + (uint64_t)(uint32_t)cur * 4);
            root = par == -1;
        }
        if (root) {
            // the root of the chain: its world transform is its local one; bit 1 cleared
            const uint32_t sb = (uint32_t)cur < B ? (uint32_t)cur : 0;
            uint8_t b[28];
            std::memcpy(b, g.m + lb + (uint64_t)((int64_t)(int32_t)sb * 0x1c), 28);
            if (!s.put_slot(wslot((uint32_t)cur), b)) return 3;
            const uint64_t fi = (uint64_t)(int64_t)(int32_t)((uint32_t)cur < F ? (uint32_t)cur : 0);
            if (!s.set_flag(fi, (uint8_t)(s.flag_at(fi) & 0xfd))) return 3;
            par = cur;
            break;
        }
        const uint64_t fi = (uint32_t)cur < F ? (uint32_t)cur : 0;
        if (!s.set_flag(fi, (uint8_t)(s.flag_at(fi) | 8))) return 3;
        const uint32_t pi = F > (uint32_t)par ? (uint32_t)par : 0;
        const uint8_t pf = s.flag_at((uint64_t)(int64_t)(int32_t)pi);
        cur = par;
        if (!(pf & 2)) break;
    }

    // ---- down the chain, bone by bone in index order, from the one after `par` up to the answer bone
    const int32_t sidx = (int32_t)index;
    if (!(par >= sidx)) {
        int64_t x13 = par;           // the previous bone, 64-bit
        uint32_t w9 = (uint32_t)par + 1;
        const int64_t x8 = sidx;
        for (int steps = 0;; steps++) {
            if (steps > PoseWorldOut::kMaxSteps) return 3;
            const int64_t k = x13 + 1;
            const uint64_t fi = F <= w9 ? 0 : (uint64_t)k;
            if (s.flag_at(fi) & 8) {
                int32_t p;
                if (x13 <= -2 || !(n > (int32_t)w9)) p = -1;
                else p = g.s16(pt + (uint64_t)(uint32_t)k * 4);
                const uint64_t dst = wb + (A <= w9 ? 0 : (uint64_t)k * 0x1c);
                const uint32_t pw = (uint32_t)p < A ? (uint32_t)p : 0;
                const uint64_t parent = wb + (uint64_t)((int64_t)(int32_t)pw * 0x1c);
                const uint64_t loc = lb + (B <= w9 ? 0 : (uint64_t)k * 0x1c);
                uint8_t pb[28];
                s.slot_bytes(parent, pb);
                const uint8_t* lc = g.m + loc;
                // parent quaternion (qx qy qz qw), parent position, local position (px py pz), local quaternion
                const float qx = gd.in(fl4(pb)), qy = gd.in(fl4(pb + 4)), qz = gd.in(fl4(pb + 8)), qw = gd.in(fl4(pb + 12));
                const float ppx = gd.in(fl4(pb + 16)), ppy = gd.in(fl4(pb + 20)), ppz = gd.in(fl4(pb + 24));
                const float px = gd.in(fl4(lc + 16)), py = gd.in(fl4(lc + 20)), pz = gd.in(fl4(lc + 24));
                const float lx = gd.in(fl4(lc)), ly = gd.in(fl4(lc + 4)), lz = gd.in(fl4(lc + 8)), lw = gd.in(fl4(lc + 12));
                if (!gd.ok) return 2;
                auto neg = [](float v) { return f32(bits(v) ^ 0x80000000u); };
                // fmadd d = a + n m; fmsub d = a - n m; fnmul d = -(n m)
                float s16 = gd.mul(qz, px);
                float s5 = neg(gd.mul(py, qz));
                float s17 = neg(gd.mul(px, qy));
                s5 = fmz(gd, s5, qy, pz);
                s17 = fmz(gd, s17, qx, py);
                s16 = fmz(gd, s16, neg(qx), pz);
                s5 = fmz(gd, s5, qw, px);
                s17 = fmz(gd, s17, qw, pz);
                s16 = fmz(gd, s16, qw, py);
                float s3 = neg(gd.mul(py, qy));
                s3 = fmz(gd, s3, neg(qx), px);
                float s1 = fmz(gd, s3, neg(qz), pz);
                s3 = neg(gd.mul(qz, s16));
                float s4 = gd.mul(qw, s16);
                s16 = gd.mul(qx, s16);
                s3 = fmz(gd, s3, s5, qw);
                s4 = fmz(gd, s4, s5, qz);
                s5 = fmz(gd, s16, neg(s5), qy);
                s3 = fmz(gd, s3, s17, qy);
                s4 = fmz(gd, s4, neg(s17), qx);
                s5 = fmz(gd, s5, s17, qw);
                s3 = fmz(gd, s3, neg(s1), qx);
                s4 = fmz(gd, s4, neg(s1), qy);
                s1 = fmz(gd, s5, neg(s1), qz);
                const float rx = gd.add(ppx, s3), ry = gd.add(ppy, s4), rz = gd.add(ppz, s1);
                // the quaternion product
                float t17 = gd.mul(qx, lw);
                float t4 = neg(gd.mul(lx, qx));
                float t18 = neg(gd.mul(lz, qx));
                t4 = fmz(gd, t4, qw, lw);
                t18 = fmz(gd, t18, qw, ly);
                t17 = fmz(gd, t17, qw, lx);
                t4 = fmz(gd, t4, neg(qy), ly);
                t18 = fmz(gd, t18, qy, lw);
                t17 = fmz(gd, t17, qy, lz);
                t18 = fmz(gd, t18, qz, lx);
                t4 = fmz(gd, t4, neg(qz), lz);
                t17 = fmz(gd, t17, neg(qz), ly);
                float t3 = gd.mul(qx, ly);
                const float t2 = fmz(gd, t3, qw, lz);
                const float t1 = fmz(gd, t2, neg(qy), lx);
                const float t0 = fmz(gd, t1, qz, lw);
                if (!gd.ok) return 2;
                uint8_t nb[28];
                put4(nb, t17), put4(nb + 4, t18), put4(nb + 8, t0), put4(nb + 12, t4);
                put4(nb + 16, rx), put4(nb + 20, ry), put4(nb + 24, rz);
                if (!s.put_slot(dst, nb)) return 3;
                const uint64_t fj = F <= w9 ? 0 : (uint64_t)k;
                uint8_t v = (uint8_t)(s.flag_at(fj) & 0xf7);
                if (!s.set_flag(fj, v)) return 3;
                v = (uint8_t)(s.flag_at(fj) & 0xfd);
                if (!s.set_flag(fj, v)) return 3;
            }
            w9++;
            x13 = k;
            if (x8 == k) break;
        }
    }

    // ---- the answer bone's quaternion, normalised
    const uint64_t ans = wslot(index);
    uint8_t ab[28];
    s.slot_bytes(ans, ab);
    float x = gd.in(fl4(ab)), y = gd.in(fl4(ab + 4)), z = gd.in(fl4(ab + 8)), w = gd.in(fl4(ab + 12));
    if (!gd.ok) return 2;
    float n4 = gd.mul(x, x);
    n4 = fmz(gd, n4, w, w);
    n4 = fmz(gd, n4, y, y);
    n4 = fmz(gd, n4, z, z);
    n4 = gd.sqrt(n4);
    if (!gd.ok) return 2;
    if (n4 > f32(0x29cccccdu)) {
        if (n4 == f32(0x7f800000u)) return 2;
        const float r = gd.div(1.0f, n4);
        const float nx = gd.mul(r, x), ny = gd.mul(r, y), nw = gd.mul(w, r), nz = gd.mul(r, z);
        if (!gd.ok) return 2;
        put4(ab, nx), put4(ab + 4, ny), put4(ab + 8, nz), put4(ab + 12, nw);
        if (!s.put_slot(ans, ab)) return 3;
    }
    out.result = ans;
    return 0;
}

}   // namespace hl::math
