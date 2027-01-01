// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, group g3, unit "bvhq": guest 0x81e69500, the box query over the physics system's linked
   bounding-volume trees (hl/math/BvhQuery.h; notes docs/native-engine/b2-g3d.md). The function is, around that query: Havok's profiler
   scope (a begin and an end call on the thread's context object, when its profiler flag is off), two 1 KB blocks taken from the thread's
   arena (or from the allocator behind *0x84ca78c0) and given back, and the query itself. This file keeps the scope calls, the block
   allocation and release (the arena's own fast path in native stores, the slow ones as the translated callees) and the filter's two
   virtual methods translated, and runs the query natively. It declines, before anything is done, on: an FPCR with a bit but FZ, no
   thread block yet, no arena object, the profiler flag on, a callee the lift has no body for.

     HL_MATH=0               nothing native (hl_math.c's switch, read here too)
     HL_B2G3D_BVHQ=0|1       the unit off / on (default OFF until the replay check has passed)
     HL_B2G3D_LOG=1          counters every 10 s and at exit (also on whenever the unit is on)
   Replay (check builds, RX_STORE_LOG=1): HL_REPLAY=81e69500 (host/hl_replay.c, docs/native-engine/replay.md). Every store of the native goes
   through hl_replay_store (the table, the stack, the list, the arena's bump); the frame the guest builds below its entry sp is dead data. */
#include "hl_host.h"
#include "hl/c/hl_b2g3d.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)
#define FPSR_IXC 0x10ull

#define PROFILER_FLAG_PTR 0x84cb83b0ULL   /* *it = the byte of Havok's profiler; non-zero: the scope writes monitor records (declined) */
#define ALLOC_TABLE_PTR 0x84ca78c0ULL      /* *it = a two-entry function table {allocate(w0 = 1, x1 = &size, w2 = 0x40), free(w0 = 1, x1 = ptr, x2 = size)} */
#define CONSTS_PTR 0x84ca4680ULL           /* *it = the constants block the query reads (+0x50, +0x60, +0x150, +0x250) */
#define SCOPE_BEGIN_FN 0x800430a0ULL
#define SCOPE_END_FN 0x800431c8ULL
#define SCOPE_BEGIN_NAME 0x83d3fc2fULL     /* the scope's name text: [name, name + 0x1a) */
#define SCOPE_END_NAME 0x83d0a419ULL       /* [name, name + 2) */
#define ARENA_SLOW_FN 0x80ab8e00ULL
#define ARENA_FREE_FN 0x816ae208ULL
#define ARENA_RELEASE_FN 0x816ae060ULL
#define BLOCK 0x400ULL

enum { D_FPCR = 1, D_THREAD, D_ARENA, D_PROFILER, D_FUNCTION, D_N };

static volatile LONG started;
static int mode = 1, log_on, unit_on;
static A64Fn t_self, t_scope_begin, t_scope_end, t_arena_slow, t_arena_free, t_arena_release;

static volatile LONG64 n_calls, n_answered, n_declined[D_N], n_flag_toggled, n_noop;
static volatile LONG64 s_popped, s_visited, s_leaves, s_appended, s_links, s_rejected, s_flags_nonzero, s_flags_union, s_fz, s_nofilter;

extern volatile int hl_gate_on_81e69500;
static int native_bvhq(Ctx *c);
static int native_bvhq_cb(Ctx *c, void *user) { (void)user; return native_bvhq(c); }
static void bvhq_describe(const Ctx *c0, char *buf, size_t n, void *user) {
    (void)user;
    snprintf(buf, n, "handle %#llx filter %#llx list %#llx fpcr %#llx", (unsigned long long)c0->x[1], (unsigned long long)c0->x[3], (unsigned long long)c0->x[5],
             (unsigned long long)c0->fpcr);
}
HL_REPLAY_UNIT(bvhq_unit, 0x81e69500ULL, "bvhq", native_bvhq_cb, NULL, 0, 0, 0, bvhq_describe)   /* (a void function: no result register) */

static void report(int force);
static void report_at_exit(void) { report(1); }

__attribute__((constructor)) static void hl_b2g3d_switches(void) {
    const char *m = getenv("HL_MATH"), *l = getenv("HL_B2G3D_LOG"), *o = getenv("HL_B2G3D_BVHQ");
    mode = m && m[0] ? atoi(m) : 1;
    log_on = l && atoi(l) == 1;
    unit_on = mode != 0 && o && atoi(o) == 1;
    hl_gate_on_81e69500 = unit_on || hl_replay_wanted(&bvhq_unit);
}

static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    const int supported = hl_supported_build();
    t_self = supported ? hl_translated(0x81e69500ULL) : 0;
    t_scope_begin = supported ? hl_translated(SCOPE_BEGIN_FN) : 0;
    t_scope_end = supported ? hl_translated(SCOPE_END_FN) : 0;
    t_arena_slow = supported ? hl_translated(ARENA_SLOW_FN) : 0;
    t_arena_free = supported ? hl_translated(ARENA_FREE_FN) : 0;
    t_arena_release = supported ? hl_translated(ARENA_RELEASE_FN) : 0;
    if (!t_self || !t_scope_begin || !t_scope_end || !t_arena_slow || !t_arena_free || !t_arena_release) unit_on = 0;
    hl_gate_on_81e69500 = unit_on || hl_replay_wanted(&bvhq_unit);
    hos_log("hl b2g3d: bvhq %s%s", hl_replay_wanted(&bvhq_unit) ? "replay check (host/hl_replay.c)" : unit_on ? "native" : "off",
            supported ? "" : " (not the build the native engine's addresses are of)");
    if (log_on || unit_on) atexit(report_at_exit);
    started = 1;
}

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    if (!n_calls) return;
    hos_log("hl b2g3d: bvhq: calls %lld native %lld (no start handle %lld) declined: fpcr %lld, thread block %lld, arena %lld, profiler %lld, function %lld; "
            "nodes popped %lld visited %lld, leaves %lld, appended %lld, links %lld, rejected %lld; fpsr flags: calls with one besides IXC %lld, union %#llx; "
            "FZ calls %lld, no filter %lld, profiler flag toggled in a call %lld",
            (long long)n_calls, (long long)n_answered, (long long)n_noop, (long long)n_declined[D_FPCR], (long long)n_declined[D_THREAD],
            (long long)n_declined[D_ARENA], (long long)n_declined[D_PROFILER], (long long)n_declined[D_FUNCTION], (long long)s_popped, (long long)s_visited,
            (long long)s_leaves, (long long)s_appended, (long long)s_links, (long long)s_rejected, (long long)s_flags_nonzero, (long long)s_flags_union,
            (long long)s_fz, (long long)s_nofilter, (long long)n_flag_toggled);
}

/* ---- calling the game's code from the native body: the whole Ctx saved, the callee run below the frame the guest would have built ---- */
typedef struct {
    Ctx *c;
    uint64_t sp;      /* the sp the callees run at: the entry sp less the guest's frame (0x190) */
    uint64_t P, F;    /* the physics system, the filter object */
} Run;

static uint64_t gcall(Run *r, A64Fn fn, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3) {
    Ctx *c = r->c;
    const Ctx keep = *c;
    c->x[0] = a0;
    c->x[1] = a1;
    c->x[2] = a2;
    c->x[3] = a3;
    c->x[31] = r->sp;
    fn(c);
    const uint64_t ret = c->x[0], fps = c->fpsr;
    *c = keep;
    c->fpsr = fps;
    c->x[0] = ret;   /* (as the translation leaves x0: the last callee's) */
    return ret;
}

static uint8_t *cb_at(void *u, uint64_t a) { (void)u; return (uint8_t *)GP(a); }
static void cb_store(void *u, uint64_t a, const void *p, uint32_t n) { (void)u; hl_replay_store(a, p, n); }
static int cb_node(void *u, uint64_t id, uint64_t rec) {
    Run *r = (Run *)u;
    const A64Fn f = a64_lookup(G64(G64(r->F) + 0x20));
    return f ? (int)(gcall(r, f, r->F, r->P, id, rec) & 1) : 0;
}
static int cb_leaf(void *u, uint64_t id) {
    Run *r = (Run *)u;
    const A64Fn f = a64_lookup(G64(G64(r->F) + 0x28));
    return f ? (int)(gcall(r, f, r->F, r->P, id, 0) & 1) : 0;
}

/* a 1 KB block from the arena X (0: the allocator's function table): the arena's own fast path in native, the rest translated.
   `szvar` is a guest address (inside the dead frame) the callee reads the size from. Returns the block. */
static uint64_t block_alloc(Run *r, uint64_t X, uint64_t szvar) {
    const uint64_t size = BLOCK;
    memcpy(GP(szvar), &size, 8);
    if (X) {
        if (G64(X + 0x28) >= BLOCK) {
            const uint64_t cur = G64(X + 0x38), end = G64(X + 0x40), next = cur + BLOCK;
            if (end >= next) {
                hl_replay_store(X + 0x38, &next, 8);
                return cur;
            }
        }
        return gcall(r, t_arena_slow, X, szvar, 0, 0);
    }
    const A64Fn f = a64_lookup(G64(G64(ALLOC_TABLE_PTR)));
    return gcall(r, f, 1, szvar, 0x40, 0);
}
/* the block given back, last allocated first */
static void block_free(Run *r, uint64_t X, uint64_t ptr) {
    if (!X) {
        const A64Fn f = a64_lookup(G64(G64(ALLOC_TABLE_PTR) + 8));
        gcall(r, f, 1, ptr, BLOCK, 0);
        return;
    }
    if (G64(X + 0x28) >= BLOCK && G64(X + 0x38) == ptr + BLOCK) {
        const uint64_t first = G64(X + 0x48);
        hl_replay_store(X + 0x38, &ptr, 8);
        if (first == ptr) gcall(r, t_arena_release, X, 0, 0, 0);
        return;
    }
    gcall(r, t_arena_free, X, ptr, BLOCK, 0);
}

static uint64_t arena_of(uint64_t ctx) {
    const uint64_t X = G64(G64(ctx + 0x3d0) + 0x10);
    return X && G64(X + 8) ? 0 : X;   /* (an arena object whose +8 word is set is not used: the allocator's table instead) */
}

/* the native call: 0 declined (nothing done, c untouched), 1 answered */
static int native_bvhq(Ctx *c) {
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&n_declined[D_FPCR]); return 0; }
    const uint64_t ctx = G64(c->tpidr_el0 + 0x20);
    if (!ctx) { InterlockedIncrement64(&n_declined[D_THREAD]); return 0; }
    const uint64_t x22 = G64(ctx + 0x3e0), flag_ptr = G64(PROFILER_FLAG_PTR);
    if (*(const uint8_t *)GP(flag_ptr)) { InterlockedIncrement64(&n_declined[D_PROFILER]); return 0; }
    const uint64_t h = c->x[1];
    uint64_t arena_obj = 0;
    if (h != ~0ull) {
        arena_obj = G64(G64(ctx + 0x3d0) + 0x10);
        if (!arena_obj) { InterlockedIncrement64(&n_declined[D_ARENA]); return 0; }
        if (!arena_of(ctx)) {   /* the allocator's table: both entries must resolve */
            const uint64_t tab = G64(ALLOC_TABLE_PTR);
            if (!tab || !a64_lookup(G64(tab)) || !a64_lookup(G64(tab + 8))) { InterlockedIncrement64(&n_declined[D_FUNCTION]); return 0; }
        }
    }
    if (!x22 && h == ~0ull) {   /* (the guest does nothing at all but restore d8..d12) */
        InterlockedIncrement64(&n_noop);
        for (int i = 8; i <= 12; i++) memset((char *)c->vreg[i] + 8, 0, 8);
        return 1;
    }

    /* the arguments, read ONCE before any translated call: gcall leaves the callee's result in c->x[0] (as the translation does), so a later read of
       c->x[0] is the scope's or the allocator's result, not the physics system. (That was the crash of the first version: the query read its
       system pointer from the scope-begin call's result and dereferenced a null at guest 0, inside bvh_query, as soon as x22 was set.) */
    const uint64_t in_sys = c->x[0], in_box = c->x[2], in_filter = c->x[3], in_out = c->x[5];
    Run run = {c, c->x[31] - 0x190, in_sys, in_filter};
    const uint64_t sz0 = run.sp + 0x20, sz1 = run.sp + 0x30;   /* the guest's size variables live in its frame: dead bytes below the entry sp */
    uint64_t last_x0 = c->x[0];
    int scoped = 0;
    if (x22) {
        last_x0 = gcall(&run, t_scope_begin, x22, SCOPE_BEGIN_NAME, SCOPE_BEGIN_NAME + 0x1a, 0);
        scoped = 1;
    }
    if (h != ~0ull) {
        const uint64_t X1 = arena_of(ctx);
        const uint64_t stack = block_alloc(&run, X1, sz0);
        const uint64_t X2 = arena_of(ctx);
        const uint64_t table = block_alloc(&run, X2, sz1);

        hl_b2g3d_env env = {cb_at, cb_store, cb_node, cb_leaf, &run};
        hl_b2g3d_args a;
        memset(&a, 0, sizeof a);
        a.sys = in_sys;
        a.handle = h;
        a.box = in_box;
        a.out = in_out;
        a.stack = stack;
        a.table = table;
        a.consts = G64(CONSTS_PTR);
        a.has_filter = in_filter != 0;
        a.fz = (c->fpcr & FPCR_FZ) != 0;
        hl_b2g3d_stats st;
        hl_b2g3d_query(&env, &a, &st);
        c->fpsr |= (uint64_t)st.flags | FPSR_IXC;
        InterlockedAdd64(&s_popped, st.popped);
        InterlockedAdd64(&s_visited, st.visited);
        InterlockedAdd64(&s_leaves, st.leaves);
        InterlockedAdd64(&s_appended, st.appended);
        InterlockedAdd64(&s_links, st.links);
        InterlockedAdd64(&s_rejected, st.rejected);
        if (st.flags) { InterlockedIncrement64(&s_flags_nonzero); InterlockedOr64(&s_flags_union, st.flags); }
        if (a.fz) InterlockedIncrement64(&s_fz);
        if (!a.has_filter) InterlockedIncrement64(&s_nofilter);

        block_free(&run, X2, table);
        block_free(&run, X1, stack);
        last_x0 = c->x[0];
    }
    if (*(const uint8_t *)GP(flag_ptr)) InterlockedIncrement64(&n_flag_toggled);   /* (the guest's epilogue would write monitor records here: not reproduced) */
    if (scoped) last_x0 = gcall(&run, t_scope_end, x22, SCOPE_END_NAME, SCOPE_END_NAME + 2, 0);
    (void)last_x0;
    /* the guest's epilogue restores d8..d12 from the stack: their upper halves are zero afterwards */
    for (int i = 8; i <= 12; i++) memset((char *)c->vreg[i] + 8, 0, 8);
    return 1;
}

HL_GATE(81e69500, "bdbc167f820dcd6b/b6b6ba723f4ceae8") { /* hash TO RETAKE from the integrator's check-build lift (placeholder) */
    if (started != 1) start();
    if (hl_replay_wanted(&bvhq_unit) && hl_replay_gate(&bvhq_unit, c)) return 1;   /* the check (HL_REPLAY names it): c holds the translation's results */
    if (!unit_on) return 0;
    InterlockedIncrement64(&n_calls);
    const int done = native_bvhq(c);
    if (done) InterlockedIncrement64(&n_answered);
    if (log_on) report(0);
    return done;
}
