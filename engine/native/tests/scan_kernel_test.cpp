// Copyright (C) 2026 Sacrappy

/* Differential test of the NATIVE batch 2 packet P10 scan kernel (engine/native/src/math/ScanKernel.cpp, guest 0x8027ce80).
   Game-free: a model guest memory (a 256 KB window), mock getter / emit / callback that log their arguments, and a reference
   written from the description in the kernel's header comment (not from the kernel's code): the same effects in the same order,
   the same declines. Every random case must give the same return code, the same stored bytes and the same callee logs; a decline
   must store nothing and call nothing but the getter.

   Build (clang, game-free; the link needs -Wl,/NODEFAULTLIB:oldnames.lib on Windows):
     clang++ -std=c++20 -O2 -Wall -Wextra -ffp-contract=off -I engine/native/include engine/native/tests/scan_kernel_test.cpp
       engine/native/src/math/ScanKernel.cpp -o scan_kernel_test
   Exit 0: every case agrees. Prints the counts of answered, declined and lost cases and of the arithmetic paths exercised. */
#include "hl/c/hl_b2p10.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

constexpr uint64_t kBase = 0x100000;
constexpr uint64_t kSize = 1u << 18;

struct EmitRec {
    uint64_t list, sp;
    HlB2P10Regs r;
};
struct VirtRec {
    uint64_t fn, obj, sp, rec0, rec1, rec2;
    HlB2P10Regs r;
};

struct Model {
    std::vector<uint8_t> mem = std::vector<uint8_t>(kSize, 0);
    uint64_t bump = kBase + 0x1000;
    uint64_t bad_fn = 0;
    int corrupt_on_emit = 0;   /* 1: the emit makes the list's end pointer unreadable (exercises the LOST path) */
    int getter_calls = 0;
    std::vector<EmitRec> emits;
    std::vector<VirtRec> virts;
    std::vector<uint64_t> stores;   /* (addresses of the kernel's stores, for the test's own statistic) */

    uint64_t alloc(uint64_t n) {
        bump = (bump + 15) & ~uint64_t(15);
        const uint64_t a = bump;
        bump += n;
        return a;
    }
    bool ok(uint64_t a, uint64_t n) const { return a >= kBase && n <= kSize && a - kBase <= kSize - n; }
    uint64_t r64(uint64_t a) const { uint64_t v = 0; if (ok(a, 8)) std::memcpy(&v, &mem[a - kBase], 8); return v; }
    uint32_t r32(uint64_t a) const { uint32_t v = 0; if (ok(a, 4)) std::memcpy(&v, &mem[a - kBase], 4); return v; }
    void w(uint64_t a, const void *p, uint64_t n) { if (ok(a, n)) std::memcpy(&mem[a - kBase], p, n); }
    void w64(uint64_t a, uint64_t v) { w(a, &v, 8); }
    void w32(uint64_t a, uint32_t v) { w(a, &v, 4); }
};

/* the mock callees (the same behaviour for the reference and the kernel) */
int64_t mock_getter(Model &m, uint64_t obj) {
    m.getter_calls++;
    return (int64_t)m.r64(obj + 0x40);
}
void mock_emit(Model &m, uint64_t list, uint64_t sp, const HlB2P10Regs &r) {
    m.emits.push_back({list, sp, r});
    const uint64_t end = m.r64(list + 8);
    static const uint8_t z[16] = {0};
    m.w(end, z, 16);
    m.w64(list + 8, end + 16);
    if (m.corrupt_on_emit) m.w64(list + 8, 0xfffffff00ull);
}
uint32_t mock_virt(Model &m, uint64_t fn, uint64_t obj, uint64_t sp, const HlB2P10Regs &r) {
    VirtRec v{fn, obj, sp, m.r64(sp + 0x48), m.r64(sp + 0x50), m.r64(sp + 0x58), r};
    m.virts.push_back(v);
    /* a value of both signs, zero and positive ones included: the score is stored raw */
    const int32_t k = (int32_t)((obj >> 4) % 2001) - 1000;
    const float f = (float)k * 0.25f;
    uint32_t bits;
    std::memcpy(&bits, &f, 4);
    return bits;
}

int io_read(void *ctx, uint64_t a, void *p, uint64_t n) {
    Model &m = *(Model *)ctx;
    if (!m.ok(a, n)) return 0;
    std::memcpy(p, &m.mem[a - kBase], n);
    return 1;
}
int io_store(void *ctx, uint64_t a, const void *p, uint32_t n) {
    Model &m = *(Model *)ctx;
    m.stores.push_back(a);
    if (!m.ok(a, n)) return 0;
    m.w(a, p, n);
    return 1;
}
int64_t io_getter(void *ctx, uint64_t obj) { return mock_getter(*(Model *)ctx, obj); }
int io_callable(void *ctx, uint64_t fn) { return fn != 0 && fn != ((Model *)ctx)->bad_fn; }
void io_emit(void *ctx, uint64_t list, uint64_t sp, const HlB2P10Regs *r) { mock_emit(*(Model *)ctx, list, sp, *r); }
uint32_t io_virt(void *ctx, uint64_t fn, uint64_t obj, uint64_t sp, const HlB2P10Regs *r) {
    return mock_virt(*(Model *)ctx, fn, obj, sp, *r);
}

/* ---- the reference: written from the description, with its own decision rules ---- */
bool finite_f(float x) { return std::isfinite(x); }
bool normal_f(float x) { return finite_f(x) && std::fabs(x) >= 1.17549435e-38f; }
bool ordinary_f(float x) { return finite_f(x) && (x == 0.0f || std::fabs(x) >= 1.17549435e-38f); }   /* zero or normal */
float fbits(uint32_t b) { float f; std::memcpy(&f, &b, 4); return f; }
uint32_t bitsf(float f) { uint32_t b; std::memcpy(&b, &f, 4); return b; }

struct RefResult {
    int answered;     /* 1 answered, 0 declined */
    int lost;
};

RefResult reference(Model &m, const HlB2P10In &in) {
    RefResult res{0, 0};
    const uint64_t ctx = in.self, sp = in.sp;
    const uint64_t rec = m.r64(ctx + 0x38) + (uint64_t)((int64_t)in.item * 12);
    const int32_t first = (int32_t)m.r32(rec), end = (int32_t)m.r32(rec + 4);
    if (first >= end) { res.answered = 1; return res; }
    const uint64_t tbl_entry = m.r64(ctx + 0x20) + (uint64_t)((int64_t)in.item * 24);
    struct Pending { uint64_t obj, sstruct, blk8, cb, entry; uint32_t a, b, c, s11; HlB2P10Regs r; uint32_t out; };
    std::vector<Pending> pend;
    int64_t idx = first;
    for (;;) {
        const uint64_t elems = m.r64(tbl_entry);
        const uint64_t obj = m.r64(elems + (uint64_t)(idx * 8));
        if (obj != 0 && (uint8_t)m.mem[obj + 0x18 - kBase] == 1 && !(m.mem[obj + 0x1a - kBase] & 1)) {
            const uint64_t mb = in.mask_b, ma = in.mask_a;
            if ((m.r64(obj + 0x30) & mb) != 0 && (m.r64(obj + 0x38) & ma) != 0) {
                if (mock_getter(m, obj) == -1) {
                    Pending p{};
                    p.obj = obj;
                    p.sstruct = m.r64(in.blk);
                    p.cb = m.r64(ctx + 0x930);
                    const uint64_t pl = m.r64(ctx + 0x50);
                    p.entry = pl + (uint64_t)((int64_t)in.slot * 24);
                    (void)m.r64(p.entry);
                    p.r.v1[0] = m.r64(obj + 0xa0);
                    p.r.v1[1] = m.r64(obj + 0xa8);
                    p.r.v10 = m.r32(obj + 0x28);
                    const uint64_t p9 = m.r64(obj + 0x50);
                    p.r.v9 = p9 ? m.r32(p9) : 0u;
                    p.a = m.r32(p.sstruct + 0x60);
                    p.b = m.r32(p.sstruct + 0x64);
                    p.c = m.r32(p.sstruct + 0x68);
                    p.s11 = m.r32(p.sstruct + 0x6c);
                    p.r.v0 = p.c;
                    p.r.v11 = p.s11;
                    if (p.cb) {
                        p.blk8 = m.r64(in.blk + 8);
                        if (!io_callable(&m, p.cb)) return res;   /* declined: the callback target */
                    } else {
                        /* the dot product: every input and every step must be ordinary (or an exact zero) */
                        const float q[4] = {fbits(uint32_t(p.r.v1[0])), fbits(uint32_t(p.r.v1[0] >> 32)),
                                            fbits(uint32_t(p.r.v1[1])), fbits(uint32_t(p.r.v1[1] >> 32))};
                        const float a = fbits(p.a), b = fbits(p.b), c = fbits(p.c), s11 = fbits(p.s11);
                        const float s9 = fbits(p.r.v9), s10 = fbits(p.r.v10);
                        const float ins[10] = {q[0], q[1], q[2], q[3], a, b, c, s11, s9, s10};
                        for (float x : ins) if (!ordinary_f(x)) return res;   /* every input must be ordinary (or a zero) */
                        /* each product: normal, or zero from a zero operand (the guest's FMUL rule) */
                        const float prod[4] = {q[0] * a, q[1] * b, q[2] * c, q[3] * 0.0f};
                        const float opx[4] = {q[0], q[1], q[2], q[3]}, opy[4] = {a, b, c, 0.0f};
                        for (int i = 0; i < 4; i++)
                            if (!(normal_f(prod[i]) || (prod[i] == 0.0f && (opx[i] == 0.0f || opy[i] == 0.0f)))) return res;
                        /* the sums in the guest's order: (p2 + p0) + (p3 + p1), then s11, s9, s10 added on in turn */
                        const float lo = prod[2] + prod[0], hi = prod[3] + prod[1];
                        const float t1 = lo + hi;
                        const float r1 = s11 + t1, r2 = s9 + r1, r3 = s10 + r2;
                        if (!ordinary_f(lo) || !ordinary_f(hi) || !ordinary_f(t1) || !ordinary_f(r1) || !ordinary_f(r2) || !ordinary_f(r3)) return res;
                        const float v = r3 > 0.0f ? 0.0f : r3;
                        p.out = bitsf(v);
                    }
                    pend.push_back(p);
                }
            }
        }
        idx++;
        if (idx >= (int64_t)(int32_t)m.r32(rec + 4)) break;
    }
    if (pend.size() > 256) return res;
    /* pass B: the effects, in order */
    static const uint8_t z16[16] = {0};
    for (const Pending &p : pend) {
        m.w(sp + 0x48, z16, 16);
        const uint64_t lst = m.r64(p.entry);
        mock_emit(m, lst, sp, p.r);
        const uint64_t lst2 = m.r64(p.entry);
        const uint64_t R = m.r64(lst2 + 8);
        m.w64(R - 0x10, p.obj);
        if (p.cb) {
            m.w64(sp + 0x48, ctx);
            m.w64(sp + 0x50, p.sstruct);
            m.w64(sp + 0x58, p.blk8);
            const uint32_t s0 = mock_virt(m, p.cb, p.obj, sp, p.r);
            m.w32(R - 8, s0);
        } else {
            m.w32(R - 8, p.out);
        }
        m.w32(R - 4, 0);
    }
    res.answered = 1;
    return res;
}

/* ---- random model construction (the same for the reference and the kernel, from one seed) ---- */
struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed * 0x9e3779b97f4a7c15ull + 1) {}
    uint64_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
    uint32_t u(uint32_t n) { return (uint32_t)(next() % n); }
    bool chance(uint32_t pct) { return u(100) < pct; }
};

uint32_t rand_float(Rng &g, bool bad_ok) {
    const uint32_t k = g.u(100);
    float f;
    if (k < 55) f = (float)((int)g.u(200001) - 100000) / 1000.0f;
    else if (k < 70) f = 0.0f;
    else if (k < 75) f = -0.0f;
    else if (k < 82) f = std::ldexp((float)g.u(1000) / 997.0f - 0.5f, (int)g.u(60) - 30);
    else if (k < 84 && bad_ok) { uint32_t b = g.u(0x7fffff) | 1u; std::memcpy(&f, &b, 4); }   /* subnormal */
    else if (k < 86 && bad_ok) { uint32_t b = 0x7fc00000u | g.u(0x3fffff); std::memcpy(&f, &b, 4); }   /* NaN */
    else if (k < 88 && bad_ok) f = (g.chance(50) ? 1.0f : -1.0f) * INFINITY;
    else if (k < 92) f = (float)g.u(9) - 4.0f;
    else f = (float)((int)g.u(2001) - 1000) * 3e37f;   /* big: overflows in a product */
    return bitsf(f);
}

struct Built {
    HlB2P10In in;
};

Built build(Model &m, uint64_t seed) {
    Rng g(seed);
    Built b{};
    const uint64_t ctx = m.alloc(0x940);
    const uint64_t tbl = m.alloc(3 * 24);            /* the element tables' entries */
    const uint64_t rb = m.alloc(3 * 12);             /* the ranges */
    const uint64_t ptab = m.alloc(3 * 24);           /* the list entries (the context's table at +0x50) */
    const uint64_t blk = m.alloc(16);
    const uint64_t S = m.alloc(0x80);
    const uint64_t sp = m.alloc(0x200);
    const uint64_t cbv = g.chance(35) ? m.alloc(0x10) : 0;   /* a callback target (a value; the mock accepts any non-zero) */
    m.w64(ctx + 0x20, tbl);
    m.w64(ctx + 0x38, rb);
    m.w64(ctx + 0x50, ptab);
    m.w64(ctx + 0x930, cbv);
    for (int it = 0; it < 3; it++) {
        const uint64_t elems = m.alloc(8 * 8);
        m.w64(tbl + it * 24, elems);
        const int32_t first = (int32_t)g.u(3);
        const int32_t end = first + (int32_t)g.u(6);
        m.w32(rb + it * 12, (uint32_t)first);
        m.w32(rb + it * 12 + 4, (uint32_t)end);
        for (int e = 0; e < 8; e++) {
            uint64_t obj = 0;
            if (!g.chance(12)) {
                obj = m.alloc(0xb0);
                const uint8_t ty = g.chance(92) ? 1 : 2;
                m.w(obj + 0x18, &ty, 1);
                const uint8_t fl = g.chance(88) ? 0 : 1;
                m.w(obj + 0x1a, &fl, 1);
                m.w64(obj + 0x30, g.chance(85) ? 0xffffffffffffffffull : 0);
                m.w64(obj + 0x38, g.chance(85) ? 0xffffffffffffffffull : 0);
                m.w64(obj + 0x40, g.chance(75) ? (uint64_t)-1 : g.next());
                const uint64_t pf = g.chance(60) ? m.alloc(4) : 0;
                if (pf) m.w32(pf, rand_float(g, true));
                m.w64(obj + 0x50, pf);
                m.w32(obj + 0x28, rand_float(g, true));
                for (int q = 0; q < 4; q++) m.w32(obj + 0xa0 + 4 * q, rand_float(g, true));
            }
            m.w64(elems + e * 8, obj);
        }
    }
    for (int sl = 0; sl < 3; sl++) {
        const uint64_t lst = m.alloc(0x20 + 16 * 300);
        const uint64_t begin = lst + 0x20;
        m.w64(lst, begin);
        m.w64(lst + 8, begin + 16 * g.u(4));
        m.w64(ptab + sl * 24, lst);
    }
    m.w64(blk, S);
    m.w64(blk + 8, g.next());
    for (int k = 0; k < 4; k++) m.w32(S + 0x60 + 4 * k, rand_float(g, true));
    b.in.self = ctx;
    b.in.item = (int32_t)g.u(3);
    b.in.slot = (int32_t)g.u(3);
    b.in.mask_a = g.chance(90) ? 0xffffffffffffffffull : 0x0f0f;
    b.in.mask_b = g.chance(90) ? 0xffffffffffffffffull : 0xf0f0;
    b.in.blk = blk;
    b.in.sp = sp;
    return b;
}

const float *nullptr_q() {
    static const float q[4] = {1, 1, 1, 1};
    return q;
}

/* one item, one candidate at slot 0, the row q; cb: 0 none, 1 a callback, 2 a callback that is not callable (set by the caller) */
void build_one(Model &m, HlB2P10In &in, const float *q, float a, float b, float c, float s9, float s10, float s11, int cb) {
    const uint64_t ctx = m.alloc(0x940), tbl = m.alloc(24), rb = m.alloc(12), ptab = m.alloc(24), blk = m.alloc(16);
    const uint64_t S = m.alloc(0x80), sp = m.alloc(0x200), elems = m.alloc(8), obj = m.alloc(0xb0);
    const uint64_t cbv = cb ? m.alloc(0x10) : 0;
    m.w64(ctx + 0x20, tbl);
    m.w64(ctx + 0x38, rb);
    m.w64(ctx + 0x50, ptab);
    m.w64(ctx + 0x930, cb == 2 ? 0x77000000ull : cbv);
    m.w64(tbl, elems);
    m.w32(rb, 0);
    m.w32(rb + 4, 1);
    m.w64(elems, obj);
    const uint8_t ty = 1, fl = 0;
    m.w(obj + 0x18, &ty, 1);
    m.w(obj + 0x1a, &fl, 1);
    m.w64(obj + 0x30, ~0ull);
    m.w64(obj + 0x38, ~0ull);
    m.w64(obj + 0x40, (uint64_t)-1);
    m.w64(obj + 0x50, 0);
    m.w32(obj + 0x28, bitsf(s10));
    for (int k = 0; k < 4; k++) m.w32(obj + 0xa0 + 4 * k, bitsf(q[k]));
    const uint64_t lst = m.alloc(0x20 + 16 * 8);
    m.w64(lst, lst + 0x20);
    m.w64(lst + 8, lst + 0x20);
    m.w64(ptab, lst);
    m.w64(blk, S);
    m.w64(blk + 8, 0x1234);
    m.w32(S + 0x60, bitsf(a));
    m.w32(S + 0x64, bitsf(b));
    m.w32(S + 0x68, bitsf(c));
    m.w32(S + 0x6c, bitsf(s11));
    m.w32(obj + 0x50, 0);
    /* s9: the float at +0x50 is read through a pointer */
    const uint64_t p9 = m.alloc(4);
    m.w32(p9, bitsf(s9));
    m.w64(obj + 0x50, p9);
    in.self = ctx;
    in.item = 0;
    in.slot = 0;
    in.mask_a = ~0ull;
    in.mask_b = ~0ull;
    in.blk = blk;
    in.sp = sp;
}

int run_kernel(Model &m, const HlB2P10In &in, HlB2P10Stat &st) {
    HlB2P10Io io{&m, io_read, io_store, io_getter, io_callable, io_emit, io_virt};
    return hl_b2p10_scan(&io, &in, &st);
}

bool same_logs(const Model &a, const Model &b) {
    if (a.emits.size() != b.emits.size() || a.virts.size() != b.virts.size()) return false;
    for (size_t i = 0; i < a.emits.size(); i++) {
        const EmitRec &x = a.emits[i], &y = b.emits[i];
        if (x.list != y.list || x.sp != y.sp || std::memcmp(&x.r, &y.r, sizeof x.r) != 0) return false;
    }
    for (size_t i = 0; i < a.virts.size(); i++) {
        const VirtRec &x = a.virts[i], &y = b.virts[i];
        if (x.fn != y.fn || x.obj != y.obj || x.sp != y.sp || x.rec0 != y.rec0 || x.rec1 != y.rec1 || x.rec2 != y.rec2 ||
            std::memcmp(&x.r, &y.r, sizeof x.r) != 0)
            return false;
    }
    return true;
}

}  // namespace

int main(int argc, char **argv) {
    const int cases = argc > 1 ? std::atoi(argv[1]) : 40000;
    int failures = 0;
    int answered = 0, declined = 0, lost = 0, inline_cases = 0, virt_cases = 0, cand_total = 0;
    int reason_hist[5] = {0, 0, 0, 0, 0};
    for (int i = 0; i < cases; i++) {
        const uint64_t seed = 0x5eed0000ull + (uint64_t)i;
        Model ma, mb;
        Built ba = build(ma, seed), bb = build(mb, seed);
        /* the mock's corruption of the list is the LOST case: set on some cases, on both models */
        const int corrupt = (int)(seed % 97) == 0;
        ma.corrupt_on_emit = corrupt;
        mb.corrupt_on_emit = corrupt;
        const RefResult rr = reference(ma, ba.in);
        HlB2P10Stat st{};
        const int rk = run_kernel(mb, bb.in, st);
        if (rr.answered && !corrupt) {
            if (rk != HLB2P10_ANSWER) { failures++; std::printf("case %d: reference answers, kernel %d (reason %u)\n", i, rk, st.reason); continue; }
        } else if (!rr.answered) {
            if (rk != HLB2P10_DECLINE) { failures++; std::printf("case %d: reference declines, kernel %d\n", i, rk); continue; }
            /* a decline stores nothing and emits / callbacks nothing */
            if (!mb.stores.empty() || !mb.emits.empty() || !mb.virts.empty()) { failures++; std::printf("case %d: decline with effects\n", i); continue; }
            declined++;
            if (st.reason >= 1 && st.reason <= 4) reason_hist[st.reason]++;
            continue;
        }
        if (rk == HLB2P10_LOST) {
            lost++;
            continue;   /* (the reference does not model the lost case: nothing to compare beyond the kernel's own return) */
        }
        /* regression (integrator's replay: 480 outside-store bytes at the ENTRY sp + 0x48): in.sp is the guest's FRAME sp (entry sp - 0xe0), the record
           the callees read lives at in.sp + 0x48 .. +0x60, and nothing above it in the frame (up to the entry sp, here sp + 0xe0, and the caller's area
           after it) may be stored */
        {
            bool bad = false;
            for (uint64_t a : mb.stores) if (a >= bb.in.sp + 0x60 && a < bb.in.sp + 0x200) bad = true;
            if (bad) { failures++; std::printf("case %d: a store above the callee record (the frame's sp contract)\n", i); continue; }
        }
        if (std::memcmp(ma.mem.data(), mb.mem.data(), ma.mem.size()) != 0 || !same_logs(ma, mb)) {
            failures++;
            if (failures < 10) std::printf("case %d (seed %llx): memory or callee logs differ\n", i, (unsigned long long)seed);
            continue;
        }
        answered++;
        cand_total += (int)st.elements;
        if (st.inline_n) inline_cases++;
        if (st.virt_n) virt_cases++;
    }
    /* hand cases: one candidate, the values fixed; the expected score is written out by hand */
    struct Hand { const char *name; float q[4], a, b, c, s9, s10, s11; uint32_t expect; int cb; int expect_ret; };
    const Hand hands[] = {
        {"walk: q = {-1,-2,-3,-4}, a = b = c = 1", {-1, -2, -3, -4}, 1, 1, 1, 0, 0, 0, 0xc0c00000u, 0, HLB2P10_ANSWER},
        {"clamp: positive sum gives +0", {1, 2, 3, 4}, 1, 1, 1, 0.5f, 0.25f, 0.125f, 0x00000000u, 0, HLB2P10_ANSWER},
        {"-0 passes: every term -0", {-0.0f, -0.0f, -0.0f, -0.0f}, 0, 0, 0, -0.0f, -0.0f, -0.0f, 0x80000000u, 0, HLB2P10_ANSWER},
        {"+0 when the +0 addends come last", {-0.0f, -0.0f, -0.0f, -0.0f}, 0, 0, 0, 0, 0, 0, 0x00000000u, 0, HLB2P10_ANSWER},
        {"NaN in the row declines", {NAN, 1, 1, 1}, 1, 1, 1, 0, 0, 0, 0, 0, HLB2P10_DECLINE},
        {"NaN in the row with a callback answers (raw callback value)", {NAN, 1, 1, 1}, 1, 1, 1, 0, 0, 0, 0, 1, HLB2P10_ANSWER},
        {"a subnormal input declines", {1e-40f, 1, 1, 1}, 1, 1, 1, 0, 0, 0, 0, 0, HLB2P10_DECLINE},
        {"a product that overflows declines", {3e38f, 1, 1, 1}, 3e38f, 1, 1, 0, 0, 0, 0, 0, HLB2P10_DECLINE},
        {"a bad callback target declines", {1, 1, 1, 1}, 1, 1, 1, 0, 0, 0, 0, 2, HLB2P10_DECLINE},
    };
    for (const Hand &h : hands) {
        Model m;
        HlB2P10In in{};
        build_one(m, in, h.q, h.a, h.b, h.c, h.s9, h.s10, h.s11, h.cb);
        if (h.cb == 2) m.bad_fn = m.r64(in.self + 0x930);
        HlB2P10Stat st{};
        const int rk = run_kernel(m, in, st);
        bool ok = rk == h.expect_ret;
        if (ok && rk == HLB2P10_ANSWER && h.cb == 0) {
            const uint64_t list = m.r64(m.r64(in.self + 0x50));
            const uint64_t R = m.r64(list + 8);
            const uint32_t sc = m.r32(R - 8);
            if (sc != h.expect) { ok = false; std::printf("hand '%s': score %08x, expected %08x\n", h.name, sc, h.expect); }
        }
        if (!ok) { failures++; std::printf("hand '%s': kernel returned %d\n", h.name, rk); }
    }
    {
        /* the empty range: no effect at all */
        Model m;
        HlB2P10In in{};
        build_one(m, in, nullptr_q(), 1, 1, 1, 0, 0, 0, 0);
        m.w32(m.r64(in.self + 0x38) + 4, 0);   /* end = first (0) */
        HlB2P10Stat st{};
        if (run_kernel(m, in, st) != HLB2P10_ANSWER || !m.stores.empty() || !m.emits.empty()) { failures++; std::printf("hand 'empty range' failed\n"); }
    }
    {
        /* the list's end pointer unreadable after the emit: LOST, the emit's own effect stays */
        Model m;
        HlB2P10In in{};
        build_one(m, in, nullptr_q(), 1, 1, 1, 0, 0, 0, 0);
        m.corrupt_on_emit = 1;
        HlB2P10Stat st{};
        const int rk = run_kernel(m, in, st);
        if (rk != HLB2P10_LOST || m.emits.size() != 1) { failures++; std::printf("hand 'lost' failed (kernel %d, emits %zu)\n", rk, m.emits.size()); }
    }

    std::printf("scan kernel: cases %d, answered %d (candidates %d, cases with dot products %d, with callbacks %d), declined %d "
                "(reasons: read %d, callback %d, value %d, too many %d), lost %d, failures %d\n",
                cases, answered, cand_total, inline_cases, virt_cases, declined, reason_hist[1], reason_hist[2], reason_hist[3],
                reason_hist[4], lost, failures);
    return failures ? 1 : 0;
}
