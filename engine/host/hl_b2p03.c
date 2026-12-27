// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, packet P03 (TRIAGE1): hot functions of the animated-object module answered natively, one unit
   each, in this file (its own switches and counters; the shared hl_math.c stays as it is). Notes: docs/native-engine/b2-p03.md.

   Units:
     anchor  0x81281850  the offset of an attachment point through two basis inverses (hl/math/AnimRows.h); the power function it calls
                         (the import stub 0x83c61d10) stays translated and is called back into on the guest's stack
     record  0x81260600  the per-object update: buffer copies, the visible-range bookkeeping, the 0x1d0-byte draw record (the same
                         kernels), then four lists of virtual calls, which stay translated (a64_icall, the lifted BLR)

   HL_B2P03=anchor     the units named (a list, or "all") native; HL_B2P03_ANCHOR=0|1 the one unit off / on
   HL_MATH=0           nothing native (hl_math.c's switch, read here too)
   Off by default; the gate's hash is a placeholder (TO RETAKE from the integrator's one check build: nx2/hl_gates.py <gen> --hash <addr>).
   The write-log replay check of the generic module (hl_replay.c): HL_REPLAY=0x81281850 (or all) in a check build; every store goes
   through hl_replay_store. A call is declined (the translated function runs, nothing written, the Ctx as at entry) for an FPCR with a
   bit but FZ set, a null pointer, an output overlapping an input, or any value outside the exact rules. Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2p03.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)
#define FPSR_IXC 0x10ull

enum { ANCHOR, RECORD, B2P03_UNITS };

typedef struct {
    const char *name, *env;
    uint64_t guest;
    int on;
    A64Fn translated;
    volatile LONG64 calls, answered, d_fpcr, d_ptr, d_overlap, d_value;
} P3Unit;

static P3Unit units[B2P03_UNITS] = {
    [ANCHOR] = {.name = "anchor", .env = "HL_B2P03_ANCHOR", .guest = 0x81281850ULL},
    [RECORD] = {.name = "record", .env = "HL_B2P03_RECORD", .guest = 0x81260600ULL},
};
static A64Fn t_powf;   /* the callee kept translated: the import stub 0x83c61d10 (the game's libm powf) */
static volatile LONG started;

static int listed(const char *list, const char *name) {
    if (!strcmp(list, "all")) return 1;
    const size_t n = strlen(name);
    for (const char *p = list; *p;) {
        while (*p == ',' || *p == ' ') p++;
        size_t k = 0;
        while (p[k] && p[k] != ',' && p[k] != ' ') k++;
        if (k == n && !_strnicmp(p, name, n)) return 1;
        p += k;
    }
    return 0;
}

static void start(void);
static void report(int force);
static void report_at_exit(void) { report(1); }

/* a store of the native: logged while it is replayed (host/hl_replay.c), else the plain guest store with its page marks */
static void gstore(uint64_t a, const void *p, uint32_t n) { hl_replay_store(a, p, n); }

static void zero_upper_d(Ctx *c, unsigned from, unsigned to) {
    for (unsigned i = from; i < to; i++) memset((char *)c->vreg[i] + 8, 0, 8);
}
static uint64_t rd64(uint64_t a) { uint64_t v; memcpy(&v, GP(a), 8); return v; }
static int guest_ok(uint64_t a) { return a != 0 && a < (1ULL << 40); }
static int overlaps(uint64_t a0, uint64_t n0, uint64_t a1, uint64_t n1) { return a0 < a1 + n1 && a1 < a0 + n0; }

/* ---- anchor: 0x81281850(x0 object, x1 context, s0 step) ----
   Reads: object +0x30 (a vector's address), +0x38 (a scale's), +0x40 (a float's address), +0x48 (the mode byte); the context +8 (a
   record whose +0x70.. holds three basis rows), +0x10 (a record: +0x530 / +0x538 / +0x540 are three-float addresses, +0x548.. three
   floats); the game's data: a shift vector, a sine and a cosine polynomial (each reached through one pointer slot of the module's
   import table), read at each call. Writes: object +0x98 (the power function's result) and +0x9c..+0xa7 (the offset), 16 bytes in
   all. The guest saves and restores x19, x20, x29, x30 and d8-d13 (their upper halves come back zero): d8-d13 are zeroed above 64
   bits. It has a frame of 0xf0 bytes below the entry stack pointer: the power function is called with that frame's stack pointer. */
#define ANCHOR_SLOT_SHIFT 0x84cad728ULL
#define ANCHOR_SLOT_SIN 0x84ca2be8ULL
#define ANCHOR_SLOT_COS 0x84ca2bf0ULL
static int native_anchor(Ctx *c, void *user) {
    (void)user;
    P3Unit *u = &units[ANCHOR];
    if (started != 1) start();
    if (!t_powf) return 0;
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    const uint64_t obj = c->x[0], ctx = c->x[1], sp0 = c->x[31];
    float dt;
    memcpy(&dt, c->vreg[0], 4);
    if (!guest_ok(obj) || !guest_ok(ctx)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    const uint64_t pa = rd64(obj + 0x40), pv = rd64(obj + 0x30), ps = rd64(obj + 0x38);
    if (!guest_ok(pa) || !guest_ok(pv) || !guest_ok(ps)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    const int rotate = *(const uint8_t *)GP(obj + 0x48) == 1;
    hl_b2p03_anchor_args a;
    memset(&a, 0, sizeof a);
    a.vec = (const uint8_t *)GP(pv);
    a.rotate = rotate;
    memcpy(&a.base_scale, GP(ps), 4);
    a.dt = dt;
    uint64_t reads[12][2];
    int nr = 0;
    reads[nr][0] = pv; reads[nr++][1] = 12;
    reads[nr][0] = ps; reads[nr++][1] = 4;
    reads[nr][0] = pa; reads[nr++][1] = 4;
    if (rotate) {
        const uint64_t rec = rd64(ctx + 8), g = rd64(ctx + 0x10);
        if (!guest_ok(rec) || !guest_ok(g)) { InterlockedIncrement64(&u->d_ptr); return 0; }
        const uint64_t pscale = rd64(g + 0x530), pbase = rd64(g + 0x538), pmul1 = rd64(g + 0x540);
        const uint64_t pshift = rd64(ANCHOR_SLOT_SHIFT) + 0x30;
        const uint64_t psin = rd64(ANCHOR_SLOT_SIN), pcos = rd64(ANCHOR_SLOT_COS);
        if (!guest_ok(pscale) || !guest_ok(pbase) || !guest_ok(pmul1) || !guest_ok(pshift) || !guest_ok(psin) || !guest_ok(pcos)) {
            InterlockedIncrement64(&u->d_ptr);
            return 0;
        }
        a.rows = (const uint8_t *)GP(rec + 0x70);
        a.row_scale = (const uint8_t *)GP(pscale);
        a.ang_base = (const uint8_t *)GP(pbase);
        a.ang_mul0 = (const uint8_t *)GP(g + 0x548);
        a.ang_mul1 = (const uint8_t *)GP(pmul1);
        a.shift = (const uint8_t *)GP(pshift);
        a.sin_poly = (const uint8_t *)GP(psin);
        a.cos_poly = (const uint8_t *)GP(pcos);
        reads[nr][0] = rec + 0x70; reads[nr++][1] = 48;
        reads[nr][0] = pscale; reads[nr++][1] = 12;
        reads[nr][0] = pbase; reads[nr++][1] = 12;
        reads[nr][0] = g + 0x548; reads[nr++][1] = 12;
        reads[nr][0] = pmul1; reads[nr++][1] = 12;
        reads[nr][0] = pshift; reads[nr++][1] = 12;
        reads[nr][0] = psin; reads[nr++][1] = 20;
        reads[nr][0] = pcos; reads[nr++][1] = 20;
    }
    for (int i = 0; i < nr; i++)
        if (overlaps(obj + 0x98, 16, reads[i][0], reads[i][1])) { InterlockedIncrement64(&u->d_overlap); return 0; }
    float out[3];
    if (hl_b2p03_anchor_offset(&a, out)) { InterlockedIncrement64(&u->d_value); return 0; }
    /* the power function (translated): s0 = *pa ^ dt (s0 = base, s1 = exponent), on the frame the guest's own call had */
    float base, r;
    memcpy(&base, GP(pa), 4);
    {
        const Ctx keep = *c;
        memset(c->vreg[0], 0, 16);
        memset(c->vreg[1], 0, 16);
        memcpy(c->vreg[0], &base, 4);
        memcpy(c->vreg[1], &dt, 4);
        c->x[31] = sp0 - 0xf0;
        t_powf(c);
        memcpy(&r, c->vreg[0], 4);
        const uint64_t fps = c->fpsr;
        *c = keep;
        c->fpsr = fps;
    }
    float all[4] = {r, out[0], out[1], out[2]};
    gstore(obj + 0x98, all, 16);
    c->fpsr |= FPSR_IXC;
    zero_upper_d(c, 8, 14);
    return 1;
}


/* ---- record: 0x81260600(x0 object, x1 call block {x21 owner, x23 context, x25, w22 slot}) ----
   In the guest's order: (1) when byte +0x1b8 is 1: one float stored through the pointer at +0x108 when it is not null, and a byte range
   [+0x140, +0x144) of the buffer at +0x128 copied to the slot's buffer (+0x1d8 + slot * +0x1c0); (2) when +0x20 is 1 and byte +0x288 is 1:
   the three (low, high) pairs of +0x110 / +0x11c widened by +0x218 / +0x21c for as many pairs as the owner's count (owner +0x4f0 + 0x78),
   then the slot's staging buffer (+0x2a8 + slot * +0x290) filled from +0x1f8 (all of +0x200 bytes, or the rows low..high of the pairs
   when +0x220 is above 1), the pair of the slot reset to (0x7fffffff, -1); (3) when byte +0x2e0 is 1 and +0xd0 is at least 1: the slot's
   16-byte rows (+0x300 + slot * +0x2e8) filled from +0x2c8; (4) when byte +0x4f0 is 1: the 0x1d0-byte record at +0x508 + slot * +0x520
   (hl/math/AnimRows.h build_record); then (5) four lists of virtual calls through the vtables of the objects at +0x38 / +0x50 (slot offsets
   0x378, 0x2b0, 0x398, 0x4f0), the first, third and fourth with the call block as x1 (kept at its own address, sp - 0xd0), the second with
   the slot; and (6) when the owner's word at +0xc48 is not zero, the owner's finishing call 0x812ad6a0(owner, object, block).
   The small helper calls of the guest (getters, an empty function) are inlined; memcpy / memset are plain copies (a decline for overlapping
   or huge ranges). Every store of the first four parts is decided before the first one (a decline stores nothing): the destinations may not
   overlap anything the function reads, or one another. The frame of the guest is 0x150 bytes: the callbacks run with that stack pointer. */
typedef struct { uint64_t a, n; } Rng;
static uint32_t rd32(uint64_t a) { uint32_t v; memcpy(&v, GP(a), 4); return v; }
static int rd8u(uint64_t a) { return *(const uint8_t *)GP(a); }
static int rng_overlap(Rng x, Rng y) { return x.n && y.n && x.a < y.a + y.n && y.a < x.a + x.n; }

static int native_record(Ctx *c, void *user) {
    (void)user;
    P3Unit *u = &units[RECORD];
    if (started != 1) start();
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    const uint64_t P = c->x[0], blk = c->x[1], sp0 = c->x[31];
    if (!guest_ok(P) || !guest_ok(blk)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    const uint64_t owner = rd64(blk), C = rd64(blk + 8);
    const int32_t slot = (int32_t)rd32(blk + 0x18);
    if (!guest_ok(owner) || !guest_ok(C)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    Rng W[8], R[40];
    int nw = 0, nr = 0;
    uint64_t wsrc_ok = 1;
    R[nr++] = (Rng){P, 0x110}; R[nr++] = (Rng){P + 0x128, 0x5d0 - 0x128};   /* the object, but the pair window (a destination below) */
    R[nr++] = (Rng){C + 0x70, 0x340 - 0x70}; R[nr++] = (Rng){blk, 0x1c};
    R[nr++] = (Rng){owner + 0x4f0, 0xeb0 - 0x4f0};
    /* (1) */
    uint64_t d1p = 0, m1dst = 0, m1src = 0, m1n = 0;
    if (rd8u(P + 0x1b8) == 1) {
        d1p = rd64(P + 0x108);
        if (d1p) { if (!guest_ok(d1p)) wsrc_ok = 0; else W[nw++] = (Rng){d1p, 4}; }
        const uint32_t w8 = rd32(P + 0x140), w9 = rd32(P + 0x144);
        if (w9 > w8) {
            m1n = w9 - w8;
            m1dst = rd64(P + 0x1d8) + rd64(P + 0x1c0) * (uint64_t)(int64_t)slot + w8;
            m1src = rd64(P + 0x128) + w8;
        }
    }
    /* (2) */
    int32_t lo[3], hi[3];
    memcpy(lo, GP(P + 0x110), 12);
    memcpy(hi, GP(P + 0x11c), 12);
    int step2 = 0, pairs = 0;
    uint64_t m2dst = 0, m2src = 0, m2n = 0;
    if (rd32(P + 0x20) == 1 && rd8u(P + 0x288) == 1) {
        step2 = 1;
        if (slot < 0 || slot > 2) { InterlockedIncrement64(&u->d_value); return 0; }
        const int32_t a24 = (int32_t)rd32(P + 0x218), a27 = (int32_t)rd32(P + 0x21c);
        pairs = (int32_t)rd32(owner + 0x4f0 + 0x78);
        if (pairs > 3) { InterlockedIncrement64(&u->d_value); return 0; }
        for (int i = 0; i < pairs; i++) {
            if (a24 < lo[i]) lo[i] = a24;
            if (hi[i] < a27) hi[i] = a27;
        }
        const uint64_t base = rd64(P + 0x2a8) + rd64(P + 0x290) * (uint64_t)(int64_t)slot;
        m2dst = base;
        if ((int32_t)rd32(P + 0x220) > 1) {
            const int32_t l = lo[slot], h = hi[slot];
            if (h >= l) {
                const uint64_t x11 = rd64(P + 0x208), x10 = rd64(P + 0x1f8);
                m2dst = base + x11 * (uint64_t)(int64_t)l;
                m2src = x10 + x11 * (uint64_t)(int64_t)l;
                m2n = x11 * (uint64_t)(uint32_t)(h - l + 1);
            }
        } else {
            m2src = rd64(P + 0x1f8);
            m2n = rd64(P + 0x200);
        }
        lo[slot] = 0x7fffffff;
        hi[slot] = -1;
        W[nw++] = (Rng){P + 0x110, 0x18};
    }
    /* (3) */
    uint64_t m3dst = 0, m3src = 0, m3n = 0;
    const int32_t cnt = (int32_t)rd32(P + 0xd0);
    if (rd8u(P + 0x2e0) == 1 && cnt >= 1) {
        m3dst = rd64(P + 0x300) + rd64(P + 0x2e8) * (uint64_t)(int64_t)slot;
        m3src = rd64(P + 0x2c8);
        m3n = (uint64_t)(int64_t)cnt << 4;
    }
    struct { uint64_t dst, src, n; } cp[3] = {{m1dst, m1src, m1n}, {m2dst, m2src, m2n}, {m3dst, m3src, m3n}};
    for (int i = 0; i < 3; i++) {
        if (!cp[i].n) continue;
        if (cp[i].n > (1u << 26) || !guest_ok(cp[i].dst) || !guest_ok(cp[i].src)) { InterlockedIncrement64(&u->d_value); return 0; }
        if (rng_overlap((Rng){cp[i].dst, cp[i].n}, (Rng){cp[i].src, cp[i].n})) { InterlockedIncrement64(&u->d_overlap); return 0; }
        W[nw++] = (Rng){cp[i].dst, cp[i].n};
        R[nr++] = (Rng){cp[i].src, cp[i].n};
    }
    /* (4) */
    uint8_t rec[0x1d0];
    uint64_t D = 0;
    const int make = rd8u(P + 0x4f0) == 1;
    if (make) {
        D = rd64(P + 0x508) + rd64(P + 0x520) * (uint64_t)(int64_t)slot;
        const uint64_t pa = rd64(P + 0x530), px = rd64(P + 0x538), py = rd64(P + 0x540), qx = rd64(P + 0x558), qy = rd64(P + 0x560);
        const uint64_t psin = rd64(ANCHOR_SLOT_SIN), pcos = rd64(ANCHOR_SLOT_COS);
        if (!guest_ok(D) || !guest_ok(pa) || !guest_ok(px) || !guest_ok(py) || !guest_ok(qx) || !guest_ok(qy) || !guest_ok(psin) || !guest_ok(pcos)) {
            InterlockedIncrement64(&u->d_ptr);
            return 0;
        }
        hl_b2p03_record_args a;
        memset(&a, 0, sizeof a);
        a.c70 = GP(C + 0x70); a.c270 = GP(C + 0x270); a.c2b0 = GP(C + 0x2b0); a.c300 = GP(C + 0x300);
        a.c320 = GP(C + 0x320); a.c330 = GP(C + 0x330); a.o_ea0 = GP(owner + 0xea0);
        memcpy(&a.pe4, GP(P + 0xe4), 4); memcpy(&a.pdc, GP(P + 0xdc), 4); memcpy(&a.pe0, GP(P + 0xe0), 4);
        memcpy(&a.pd4, GP(P + 0xd4), 4); memcpy(&a.pd8, GP(P + 0xd8), 4);
        a.scale = GP(pa); a.a_base = GP(px); a.a_mul1 = GP(py); a.a_mul0 = GP(P + 0x548);
        a.b_base = GP(qx); a.b_mul1 = GP(qy); a.b_mul0 = GP(P + 0x568);
        a.sin_poly = GP(psin); a.cos_poly = GP(pcos);
        const uint64_t tgt[7][2] = {{pa, 12}, {px, 12}, {py, 12}, {qx, 12}, {qy, 12}, {psin, 20}, {pcos, 20}};
        for (int i = 0; i < 7; i++) R[nr++] = (Rng){tgt[i][0], tgt[i][1]};
        W[nw++] = (Rng){D, 0x1d0};
        if (hl_b2p03_build_record(&a, rec)) { InterlockedIncrement64(&u->d_value); return 0; }
    }
    if (!wsrc_ok) { InterlockedIncrement64(&u->d_ptr); return 0; }
    for (int i = 0; i < nw; i++) {
        for (int j = 0; j < nr; j++)
            if (rng_overlap(W[i], R[j])) { InterlockedIncrement64(&u->d_overlap); return 0; }
        for (int j = 0; j < i; j++)
            if (rng_overlap(W[i], W[j])) { InterlockedIncrement64(&u->d_overlap); return 0; }
    }
    /* committed: the guest's stores, in its order */
    if (d1p) { uint8_t t[4]; memcpy(t, GP(P + 0xe8), 4); gstore(d1p, t, 4); }
    if (cp[0].n) gstore(cp[0].dst, GP(cp[0].src), (uint32_t)cp[0].n);
    if (step2) {
        for (int i = 0; i < pairs; i++) { gstore(P + 0x110 + 4 * i, &lo[i], 4); gstore(P + 0x11c + 4 * i, &hi[i], 4); }
        if (cp[1].n) gstore(cp[1].dst, GP(cp[1].src), (uint32_t)cp[1].n);
        gstore(P + 0x110 + 4 * (uint64_t)slot, &lo[slot], 4);
        gstore(P + 0x11c + 4 * (uint64_t)slot, &hi[slot], 4);
    }
    if (cp[2].n) gstore(cp[2].dst, GP(cp[2].src), (uint32_t)cp[2].n);
    if (make) gstore(D, rec, 0x1d0);
    c->fpsr |= FPSR_IXC;
    /* the call block and the callbacks, on the guest's frame */
    const Ctx keep = *c;
    const uint64_t x25 = rd64(blk + 0x10), cb = sp0 - 0xd0;
    uint8_t block[0x24];
    memset(block, 0, sizeof block);
    memcpy(block, &owner, 8); memcpy(block + 8, &C, 8); memcpy(block + 16, &P, 8); memcpy(block + 24, &x25, 8);
    memcpy(block + 32, &slot, 4);
    memcpy(GP(cb), block, 0x24);   /* dead stack: below the entry stack pointer, nothing marked */
    c->x[31] = sp0 - 0x150;
    static const struct { uint32_t cnt, ptr, tab, fn; int with_slot; } lists[4] = {
        {0x5b0, 0x5a8, 0x38, 0x378, 0}, {0x580, 0x578, 0x50, 0x2b0, 1}, {0x5c8, 0x5c0, 0x50, 0x398, 0}, {0x598, 0x590, 0x50, 0x4f0, 0}};
    for (int l = 0; l < 4; l++) {
        int64_t n = (int64_t)(int32_t)rd32(P + lists[l].cnt);
        if (!n) continue;
        uint64_t p = rd64(P + lists[l].ptr);
        for (; n; n--) {
            const uint64_t b = (uint64_t)rd8u(p++);
            const uint64_t obj = rd64(rd64(P + lists[l].tab) + b * 8);
            const uint64_t fn = rd64(rd64(obj) + lists[l].fn);
            c->x[0] = obj;
            c->x[1] = lists[l].with_slot ? (uint64_t)(uint32_t)slot : cb;
            a64_icall(c, fn);
        }
    }
    if (rd32(owner + 0xc48) != 0) {
        c->x[0] = owner; c->x[1] = P; c->x[2] = blk;
        a64_icall(c, 0x812ad6a0ULL);
    }
    /* back to the registers the guest returns with (callee-saved x19-x30, sp, d8-d15 whose upper halves the guest zeroes) */
    for (int i = 19; i <= 30; i++) c->x[i] = keep.x[i];
    c->x[31] = keep.x[31];
    for (int i = 8; i < 16; i++) memcpy(c->vreg[i], keep.vreg[i], 8);
    zero_upper_d(c, 8, 16);
    return 1;
}

/* the replay checks (host/hl_replay.c, docs/native-engine/replay.md): HL_REPLAY=0x81281850 / 0x81260600 in a check build. Both are void. */
HL_REPLAY_UNIT(anchor_replay, 0x81281850ULL, "anchor", native_anchor, NULL, 0, 0, 0, NULL)
HL_REPLAY_UNIT(record_replay, 0x81260600ULL, "record", native_record, NULL, 0, 0, 0, NULL)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    for (int i = 0; i < B2P03_UNITS; i++) {
        const P3Unit *u = &units[i];
        if (u->calls)
            hos_log("hl b2p03: %s: calls %lld native %lld declined %lld (fpcr %lld, pointer %lld, overlap %lld, value %lld)", u->name,
                    (long long)u->calls, (long long)u->answered,
                    (long long)(u->d_fpcr + u->d_ptr + u->d_overlap + u->d_value), (long long)u->d_fpcr, (long long)u->d_ptr,
                    (long long)u->d_overlap, (long long)u->d_value);
    }
}

static int mode = 1;
static const char *chosen;
extern volatile int hl_gate_on_81281850, hl_gate_on_81260600;
static void raise_gates(void) {
    hl_gate_on_81281850 = units[ANCHOR].on || hl_replay_wanted(&anchor_replay);
    hl_gate_on_81260600 = units[RECORD].on || hl_replay_wanted(&record_replay);
}
__attribute__((constructor)) static void hl_b2p03_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    chosen = getenv("HL_B2P03");
    if (chosen && !chosen[0]) chosen = NULL;
    for (int i = 0; i < B2P03_UNITS; i++) {
        P3Unit *u = &units[i];
        u->on = mode != 0 && chosen && listed(chosen, u->name);
        const char *o = getenv(u->env);
        if (o && o[0]) u->on = atoi(o) != 0 && mode != 0;
    }
    raise_gates();
}

static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    const int supported = hl_supported_build();
    t_powf = hl_translated(0x83c61d10ULL);
    char line[256];
    int n = snprintf(line, sizeof line, "hl b2p03:");
    for (int i = 0; i < B2P03_UNITS; i++) {
        P3Unit *u = &units[i];
        u->translated = hl_translated(u->guest);
        if (!supported || !u->translated || !t_powf) u->on = 0;
        n += snprintf(line + n, sizeof line - n, " %s %s;", u->name, u->on ? "native" : "off");
    }
    if (!supported) snprintf(line + n, sizeof line - n, " (not the build the native engine's addresses are of)");
    raise_gates();
    hos_log("%s", line);
    atexit(report_at_exit);
    started = 1;
}

static int gate(P3Unit *u, int (*fn)(Ctx *, void *), Ctx *c) {
    if (!u->on) return 0;
    if (started != 1) start();
    if (!u->on) return 0;
    InterlockedIncrement64(&u->calls);
    const int done = fn(c, NULL);
    if (done) InterlockedIncrement64(&u->answered);
    report(0);
    return done;
}

/* placeholder hash, TO RETAKE (nx2/hl_gates.py <gen> --hash 81281850): until then the lift leaves the function alone */
HL_GATE(81281850, "194ad7493abed0e9/4306efc866649d20") {
    if (hl_replay_wanted(&anchor_replay) && hl_replay_gate(&anchor_replay, c)) return 1;
    return gate(&units[ANCHOR], native_anchor, c);
}

HL_GATE(81260600, "524546cf5ac1691e/455273ea56a52f5e") {
    if (hl_replay_wanted(&record_replay) && hl_replay_gate(&record_replay, c)) return 1;
    return gate(&units[RECORD], native_record, c);
}
