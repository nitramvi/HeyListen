// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) SUBSYS2: the Havok cloth world step, 0x8016b620(world, simulations, x2, dt in s0), at its boundary.
   What this file is for: measuring, before any native code is written, what one call of the step writes and calls out to.
   The game's function stays the translated one; nothing here changes what the game computes.

     HL_CLOTH_TIME=1    every call timed whole (rdtsc, translated, no log) and sized (simulations, particles); counters every 10 s
     HL_CLOTH_REC=1|2   the recorder (1 the world step 0x8016b620, 2 the integrate operator 0x8003d320) (a CHECK build only: RX_STORE_LOG=1, host/hl_storelog.c): each call runs with the thread's
                        store log and call-out log on. Per call: stores, distinct bytes written, bytes whose last value is not
                        their first (net), runs, the bytes by region (the call's own stack, the world, the simulations and their
                        data, the thread's context records, the rest by 64 KB block), and the indirect call targets with counts.
                        Counters every 10 s and at exit.
     HL_CLOTH_EVERY=n   record one call in n (default 1)
     HL_CLOTH_DUMP=<file>  a text line per recorded call, and its net runs for the first HL_CLOTH_DUMP_N calls (default 200)
                        and one call in 500 after (the file lies on E:, never the repo)

   The log keeps the stores of the translated code only (the native units' stores are not in it): run it with HL_MATH=0, so that
   every unit is the translation. Not logged: atomic read-modify-writes and bytes the host writes itself. Reads are not logged. */
#include "hl_host.h"
#include "hl_guest.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static int time_on, rec_on;
#if defined(A64_STORE_LOG)
static int every = 1, dump_n = 200;
static FILE *dump_f;
#endif
static _Thread_local int bypass;
static A64Fn trans[2];   /* [0] the world step 0x8016b620, [1] the integrate operator 0x8003d320 */
static const uint64_t fn_addr[2] = {0x8016b620ULL, 0x8003d320ULL};
static volatile LONG started;

/* ---- the counters every mode keeps ---- */
static volatile LONG64 n_calls, n_ticks, n_sims, n_run_sims, n_particles, n_ops;
static volatile LONG64 first_ns;
static volatile LONG64 last_report;

static void tell(void);
static void tell_exit(void) { tell(); }

static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    trans[0] = hl_translated(fn_addr[0]);
    trans[1] = hl_translated(fn_addr[1]);
    if (!hl_supported_build() || !trans[0] || !trans[1]) rec_on = time_on = 0;
    hos_log("hl cloth: %s", rec_on == 2 ? "integrate operator 0x8003d320 recorded (store log)" : rec_on ? "world step 0x8016b620 recorded (store log)" : time_on ? "world step 0x8016b620 timed" : "off");
    if (rec_on || time_on) atexit(tell_exit);
    started = 1;
}

/* the simulations of a call: the array record {pointer, count} at x1, each a simulation object (+0x18 its data, +0x1b0 the index
   of its operator set in the data's list at +0x60, +0x1b4 a byte that enables it); the data's particle count at +0x48 */
typedef struct { uint32_t nsim, nrun, particles, ops; } Shape;
static Shape shape_of(uint64_t arr) {
    Shape s = {0, 0, 0, 0};
    uint64_t base = 0;
    uint32_t n = 0;
    if (!arr || !hl_game_read(arr, &base, 8) || !hl_game_read(arr + 8, &n, 4) || n > 64) return s;
    s.nsim = n;
    for (uint32_t i = 0; i < n; i++) {
        uint64_t sim = 0, d = 0, list = 0, set = 0;
        uint32_t idx = 0, np = 0, nops = 0;
        uint8_t on = 0;
        if (!hl_game_read(base + 8ull * i, &sim, 8) || !sim) continue;
        if (!hl_game_read(sim + 0x1b4, &on, 1) || !on) continue;
        s.nrun++;
        if (hl_game_read(sim + 0x18, &d, 8) && d) {
            if (hl_game_read(d + 0x48, &np, 4) && np < 100000) s.particles += np;
            if (hl_game_read(sim + 0x1b0, &idx, 4) && hl_game_read(d + 0x60, &list, 8) && list && hl_game_read(list + 8ull * idx, &set, 8) && set &&
                hl_game_read(set + 0x28, &nops, 4) && nops < 1000)
                s.ops += nops;
        }
    }
    return s;
}

#if defined(A64_STORE_LOG)
typedef struct { uint64_t a, old, nw; uint32_t n; } sl_ent;
extern _Thread_local uint32_t a64_slog_on;
void hl_slog_reset(void);
const void *hl_slog_stores(uint32_t *n, uint32_t *over);
const uint64_t *hl_slog_calls(uint32_t *n, uint32_t *over);

enum { C_STACK, C_WORLD, C_ARG, C_X2, C_X3, C_SIM, C_DATA, C_CTX, C_OTHER, C_N };
static const char *const cname[C_N] = {"stack", "x0 object", "x1 object", "x2 object", "x3 object", "simulation", "sim data", "thread context", "other"};
typedef struct { uint64_t lo, hi; int cls; } Reg;

/* per call, thread-local scratch */
typedef struct { uint64_t a; uint8_t first, last, used; } Byte;
#define BT (1u << 21)
static _Thread_local Byte *btab;
static _Thread_local uint32_t *bused;
static _Thread_local uint64_t *touched, *changed;
static _Thread_local Reg regs[512];
static _Thread_local int nregs;

static void reg_add(uint64_t lo, uint64_t len, int cls) {
    if (nregs < 512) regs[nregs++] = (Reg){lo, lo + len, cls};
}
static int cmp64(const void *x, const void *y) {
    const uint64_t a = *(const uint64_t *)x, b = *(const uint64_t *)y;
    return a < b ? -1 : a > b;
}
static int classify(uint64_t a, uint64_t sp) {
    if (a < sp && a + 0x80000 >= sp) return C_STACK;
    for (int i = 0; i < nregs; i++)
        if (a >= regs[i].lo && a < regs[i].hi) return regs[i].cls;
    return C_OTHER;
}

/* ---- aggregates (one lock) ---- */
static volatile LONG lock_state;
static void lock(void) { while (InterlockedCompareExchange(&lock_state, 1, 0)) Sleep(0); }
static void unlock(void) { InterlockedExchange(&lock_state, 0); }
typedef struct { uint64_t calls, stores, stored, touched, changed, runs, over; uint64_t max_stores, max_touched, max_changed, max_runs; } Agg;
static Agg agg;
static uint64_t cls_changed[C_N], cls_touched[C_N];
static volatile LONG64 n_idle;
static uint64_t sum_ticks_logged, sum_nsim, sum_nrun, sum_part, sum_ops, max_part;
#define TG 4096
typedef struct { uint64_t target, count, calls; } Tgt;
static Tgt tgt[TG];
static uint64_t tgt_total, tgt_over;
typedef struct { uint64_t block, changed, calls; } Blk;
#define BG 4096
static Blk blk[BG];
static uint64_t blk_over;
static uint64_t dumped;

static void tgt_add(uint64_t t, uint64_t n, int first_in_call) {
    uint32_t h = (uint32_t)((t * 0x9E3779B97F4A7C15ull) >> 40) & (TG - 1);
    for (uint32_t k = 0; k < TG; k++, h = (h + 1) & (TG - 1)) {
        if (!tgt[h].target) { tgt[h].target = t; }
        if (tgt[h].target == t) { tgt[h].count += n; tgt[h].calls += first_in_call; return; }
    }
    tgt_over++;
}
static void blk_add(uint64_t b, uint64_t n) {
    uint32_t h = (uint32_t)((b * 0x9E3779B97F4A7C15ull) >> 40) & (BG - 1);
    for (uint32_t k = 0; k < BG; k++, h = (h + 1) & (BG - 1)) {
        if (!blk[h].block) blk[h].block = b;
        if (blk[h].block == b) { blk[h].changed += n; blk[h].calls++; return; }
    }
    blk_over++;
}
static int cmp_tgt(const void *x, const void *y) {
    const Tgt *a = x, *b = y;
    return a->count < b->count ? 1 : a->count > b->count ? -1 : 0;
}
static int cmp_blk(const void *x, const void *y) {
    const Blk *a = x, *b = y;
    return a->changed < b->changed ? 1 : a->changed > b->changed ? -1 : 0;
}
static void rec_report(void) {
    lock();
    if (agg.calls) {
        const double n = (double)agg.calls;
        hos_log("hl cloth rec: %llu calls recorded, %lld more had no running simulation (log overflowed in %llu): per call stores %.0f (max %llu), bytes stored %.0f, distinct bytes written %.0f (max %llu), "
                "net-changed bytes %.0f (max %llu), net runs %.1f (max %llu)",
                (unsigned long long)agg.calls, (long long)n_idle, (unsigned long long)agg.over, agg.stores / n, (unsigned long long)agg.max_stores, agg.stored / n,
                agg.touched / n, (unsigned long long)agg.max_touched, agg.changed / n, (unsigned long long)agg.max_changed, agg.runs / n,
                (unsigned long long)agg.max_runs);
        for (int i = 0; i < C_N; i++)
            hos_log("hl cloth rec: region %-15s distinct bytes written %.1f a call, net-changed %.1f a call", cname[i], cls_touched[i] / n, cls_changed[i] / n);
        hos_log("hl cloth rec: a recorded call has %.2f simulations (%.2f running), %.0f particles (max %llu), %.1f operators", sum_nsim / n, sum_nrun / n, sum_part / n, (unsigned long long)max_part, sum_ops / n);
        hos_log("hl cloth rec: logged calls took %.0f ticks a call (the log is on: not the game's cost)", sum_ticks_logged / n);
        static Tgt t[TG];
        memcpy(t, tgt, sizeof t);
        qsort(t, TG, sizeof t[0], cmp_tgt);
        int distinct = 0;
        for (int i = 0; i < TG; i++) distinct += t[i].target != 0;
        hos_log("hl cloth rec: indirect calls %.1f a call (%llu in all), %d distinct targets (table overflow %llu)", tgt_total / n, (unsigned long long)tgt_total,
                distinct, (unsigned long long)tgt_over);
        for (int i = 0; i < 40 && t[i].target; i++)
            hos_log("hl cloth rec:   target %#llx: %.2f a call, in %.1f %% of calls", (unsigned long long)t[i].target, t[i].count / n, 100.0 * t[i].calls / n);
        static Blk b[BG];
        memcpy(b, blk, sizeof b);
        qsort(b, BG, sizeof b[0], cmp_blk);
        int nb = 0;
        for (int i = 0; i < BG; i++) nb += b[i].block != 0;
        hos_log("hl cloth rec: net-changed bytes outside the named regions fall in %d distinct 64 KB blocks (overflow %llu); the biggest:", nb, (unsigned long long)blk_over);
        for (int i = 0; i < 24 && b[i].block; i++)
            hos_log("hl cloth rec:   block %#llx: %.1f bytes a call (in %.1f %% of calls)", (unsigned long long)b[i].block, b[i].changed / n, 100.0 * b[i].calls / n);
    }
    unlock();
}

static int record(Ctx *c, int which) {
    static volatile LONG seen[2];
    if (which == 0 && !shape_of(c->x[2]).nrun) { InterlockedIncrement64(&n_idle); return 0; }
    if (every > 1 && InterlockedIncrement(&seen[which]) % every) return 0;
    if (!btab) {
        btab = (Byte *)calloc(BT, sizeof(Byte));
        bused = (uint32_t *)malloc(sizeof(uint32_t) * (BT / 2));
        touched = (uint64_t *)malloc(sizeof(uint64_t) * (BT / 2));
        changed = (uint64_t *)malloc(sizeof(uint64_t) * (BT / 2));
        if (!btab || !bused || !touched || !changed) return 0;
    }
    const uint64_t world = c->x[0], arg1 = c->x[1], arr = c->x[2], sp = c->x[31];
    uint32_t dtb = 0;
    memcpy(&dtb, &c->vreg[0][0], 4);
    Shape sh = {0, 0, 0, 0};
    nregs = 0;
    if (which == 0) {
        /* the world step: x0 the world, x1 an output record on the caller's stack, x2 the array record {pointer, count} of the
           simulations, each a simulation object with its data */
        sh = shape_of(arr);
        reg_add(world, 0x400, C_WORLD);
        if (arg1 && hl_game_ok(arg1, 0x200)) reg_add(arg1, 0x200, C_ARG);
        uint64_t base = 0;
        if (arr && hl_game_read(arr, &base, 8))
            for (uint32_t i = 0; i < sh.nsim; i++) {
                uint64_t sim = 0, d = 0;
                if (!hl_game_read(base + 8ull * i, &sim, 8) || !sim) continue;
                reg_add(sim, 0x300, C_SIM);
                if (hl_game_read(sim + 0x18, &d, 8) && d) reg_add(d, 0x200, C_DATA);
            }
    } else {
        /* the integrate operator 0x8003d320: its four first arguments, each a record of 0x400 bytes when it is a guest address */
        const uint64_t a[4] = {c->x[0], c->x[1], c->x[2], c->x[3]};
        static const int cl[4] = {C_WORLD, C_ARG, C_X2, C_X3};
        for (int i = 0; i < 4; i++)
            if (a[i] >= 0x80000000ull && hl_game_ok(a[i], 0x400)) reg_add(a[i], 0x400, cl[i]);
    }
    {
        uint64_t tp = 0;   /* (the guest's thread pointer: the game's thread record, its context at +0x20 of the thread area) */
        tp = c->tpidr_el0;
        uint64_t ctx = 0;
        if (hl_game_ok(tp + 0x20, 8)) ctx = G64(tp + 0x20);
        if (ctx && hl_game_ok(ctx, 0x400)) {
            reg_add(ctx, 0x400, C_CTX);
            for (uint32_t off = 0x3d0; off <= 0x3e8; off += 8) {
                uint64_t p = G64(ctx + off);
                if (p && hl_game_ok(p, 0x100)) {
                    reg_add(p, 0x100, C_CTX);
                    uint64_t q = G64(p + 0x10);   /* (a stack allocator's block) */
                    if (q && (q & 7) == 0 && hl_game_ok(q, 0x100)) reg_add(q, 0x100, C_CTX);
                }
            }
        }
    }
    const uint64_t t0 = __builtin_ia32_rdtsc();
    hl_slog_reset();
    bypass = 1;
    a64_slog_on = 1;
    trans[which](c);
    a64_slog_on = 0;
    bypass = 0;
    const uint64_t t1 = __builtin_ia32_rdtsc();
    uint32_t ns = 0, over = 0, ncall = 0, over_call = 0;
    const sl_ent *log = (const sl_ent *)hl_slog_stores(&ns, &over);
    const uint64_t *calls = hl_slog_calls(&ncall, &over_call);
    if (!log && ns) return 1;
    /* distinct bytes: first old value and last new value of each */
    uint32_t nused = 0, nt = 0, nc = 0;
    uint64_t stored = 0;
    int full = 0;
    for (uint32_t i = 0; i < ns && !full; i++) {
        stored += log[i].n;
        for (uint32_t j = 0; j < log[i].n; j++) {
            const uint64_t a = log[i].a + j;
            uint32_t h = (uint32_t)((a * 0x9E3779B97F4A7C15ull) >> 40) & (BT - 1);
            while (btab[h].used && btab[h].a != a) h = (h + 1) & (BT - 1);
            const uint8_t o = (uint8_t)(log[i].old >> (8 * j)), nb = (uint8_t)(log[i].nw >> (8 * j));
            if (!btab[h].used) {
                if (nused >= BT / 2) { full = 1; break; }
                btab[h].used = 1;
                btab[h].a = a;
                btab[h].first = o;
                bused[nused++] = h;
            }
            btab[h].last = nb;
        }
    }
    for (uint32_t u = 0; u < nused; u++) {
        const Byte *b = &btab[bused[u]];
        touched[nt++] = b->a;
        if (b->first != b->last) changed[nc++] = b->a;
    }
    for (uint32_t u = 0; u < nused; u++) memset(&btab[bused[u]], 0, sizeof(Byte));
    qsort(touched, nt, sizeof(uint64_t), cmp64);
    qsort(changed, nc, sizeof(uint64_t), cmp64);
    uint64_t cl_t[C_N] = {0}, cl_c[C_N] = {0}, runs = 0;
    for (uint32_t i = 0; i < nt; i++) cl_t[classify(touched[i], sp)]++;
    /* net runs (consecutive addresses), their class by the first byte */
    const int dump_this = dump_f && (dumped < (uint64_t)dump_n || dumped % 500 == 0);
    char *dbuf = NULL;
    size_t dcap = 0, dlen = 0;
    if (dump_this) { dcap = 1u << 20; dbuf = (char *)malloc(dcap); }
    uint64_t bl_key[64], bl_n[64];
    int nbd = 0;
    for (uint32_t i = 0; i < nc;) {
        uint32_t k = i + 1;
        while (k < nc && changed[k] == changed[k - 1] + 1) k++;
        const int cls = classify(changed[i], sp);
        runs++;
        cl_c[cls] += k - i;
        if (cls == C_OTHER) {
            const uint64_t blk64 = changed[i] & ~0xffffull;
            int q = 0;
            while (q < nbd && bl_key[q] != blk64) q++;
            if (q == nbd && nbd < 64) { bl_key[nbd] = blk64; bl_n[nbd++] = 0; }
            if (q < nbd) bl_n[q] += k - i;
        }
        if (dbuf && cls != C_STACK && dlen + 64 < dcap) dlen += snprintf(dbuf + dlen, dcap - dlen, "  run %#llx +%u %s\n", (unsigned long long)changed[i], k - i, cname[cls]);
        i = k;
    }
    lock();
    for (int q = 0; q < nbd; q++) blk_add(bl_key[q], bl_n[q]);
    agg.calls++;
    agg.stores += ns;
    agg.stored += stored;
    agg.touched += nt;
    agg.changed += nc;
    agg.runs += runs;
    agg.over += over != 0 || full;
    if (ns > agg.max_stores) agg.max_stores = ns;
    if (nt > agg.max_touched) agg.max_touched = nt;
    if (nc > agg.max_changed) agg.max_changed = nc;
    if (runs > agg.max_runs) agg.max_runs = runs;
    for (int k = 0; k < C_N; k++) { cls_touched[k] += cl_t[k]; cls_changed[k] += cl_c[k]; }
    sum_ticks_logged += t1 - t0;
    sum_nsim += sh.nsim; sum_nrun += sh.nrun; sum_part += sh.particles; sum_ops += sh.ops;
    if (sh.particles > max_part) max_part = sh.particles;
    tgt_total += ncall;
    for (uint32_t i = 0; i < ncall; i++) {
        int first_in_call = 1;
        for (uint32_t k = 0; k < i && first_in_call; k++) first_in_call = calls[k] != calls[i];   /* (quadratic, but a call has a few hundred) */
        tgt_add(calls[i], 1, first_in_call);
    }
    const uint64_t me = dumped++;
    if (dump_this && dump_f) {
        fprintf(dump_f, "call %llu fn %d tid %lu world %#llx x1 %#llx x2 %#llx dt %08x sims %u running %u particles %u ops %u stores %u distinct %u net %u runs %llu callouts %u ticks %llu%s\n",
                (unsigned long long)me, which, (unsigned long)GetCurrentThreadId(), (unsigned long long)world, (unsigned long long)arg1, (unsigned long long)arr, dtb, sh.nsim, sh.nrun,
                sh.particles, sh.ops, ns, nt, nc, (unsigned long long)runs, ncall, (unsigned long long)(t1 - t0), over || full ? " OVERFLOW" : "");
        if (dbuf) fwrite(dbuf, 1, dlen, dump_f);
        fflush(dump_f);
    }
    unlock();
    free(dbuf);
    return 1;
}
#endif /* A64_STORE_LOG */

static void tell(void) {
    if (n_calls) {
        const double secs = first_ns ? (double)(hos_now_ns() - first_ns) / 1e9 : 1.0;
        hos_log("hl cloth: %lld calls (%.0f a second), %.0f ticks a call, %.2f simulations (%.2f running), %.0f particles, %.1f operators a call",
                (long long)n_calls, n_calls / secs, (double)n_ticks / n_calls, (double)n_sims / n_calls, (double)n_run_sims / n_calls,
                (double)n_particles / n_calls, (double)n_ops / n_calls);
    }
#if defined(A64_STORE_LOG)
    if (rec_on) rec_report();
#endif
}

/* the gate of 0x8016b620 (hl_math.c's HL_GATE calls it first): 1 when answered (the translated step ran under the recorder or the timer) */
int hl_cloth_step_gate(Ctx *c) {
    if (bypass || !(rec_on == 1 || time_on)) return 0;
    if (started != 1) start();
    if (!trans[0] || !(rec_on == 1 || time_on)) return 0;
    if (!first_ns) InterlockedCompareExchange64(&first_ns, hos_now_ns(), 0);
    int done = 0;
#if defined(A64_STORE_LOG)
    if (rec_on == 1) done = record(c, 0);
#endif
    if (!done) {
        const Shape sh = shape_of(c->x[2]);
        const uint64_t t0 = __builtin_ia32_rdtsc();
        bypass = 1;
        trans[0](c);
        bypass = 0;
        const uint64_t t1 = __builtin_ia32_rdtsc();
        InterlockedAdd64(&n_ticks, (LONG64)(t1 - t0));
        InterlockedAdd64(&n_sims, sh.nsim);
        InterlockedAdd64(&n_run_sims, sh.nrun);
        InterlockedAdd64(&n_particles, sh.particles);
        InterlockedAdd64(&n_ops, sh.ops);
        InterlockedIncrement64(&n_calls);
    }
    const int64_t now = hos_now_ns(), was = last_report;
    if (!was) last_report = now;
    else if (now - was >= 10000000000LL && InterlockedCompareExchange64(&last_report, now, was) == was) tell();
    return 1;
}

/* the gate of the integrate operator 0x8003d320 (hl_math.c's HL_GATE calls it first): the recorder only (HL_CLOTH_REC=2) */
int hl_integrate_gate(Ctx *c);   /* (hl_integrate.c: CLOTH2's native unit and its replay check) */
int hl_cloth_integrate_gate(Ctx *c) {
    if (hl_integrate_gate(c)) return 1;
#if defined(A64_STORE_LOG)
    if (bypass || rec_on != 2) return 0;
    if (started != 1) start();
    if (rec_on != 2 || !trans[1]) return 0;
    if (!first_ns) InterlockedCompareExchange64(&first_ns, hos_now_ns(), 0);
    if (!record(c, 1)) return 0;
    const int64_t now = hos_now_ns(), was = last_report;
    if (!was) last_report = now;
    else if (now - was >= 10000000000LL && InterlockedCompareExchange64(&last_report, now, was) == was) tell();
    return 1;
#else
    (void)c;
    return 0;
#endif
}
int hl_cloth_integrate_on(void) { return rec_on == 2; }
int hl_cloth_on(void) { return rec_on || time_on; }

/* HL_CLOTH_TIME=1 times every cloth world step; HL_CLOTH_REC=1 (world step) or 2 (integrate operator) records what a call writes and calls (a check build, RX_STORE_LOG=1);
   HL_CLOTH_EVERY=n records one call in n; HL_CLOTH_DUMP=<file> writes a line a recorded call (the net runs of the first HL_CLOTH_DUMP_N, default 200). Diagnostics for the native cloth work: SUBSYS2. */
__attribute__((constructor)) static void hl_cloth_switches(void) {
    const char *t = getenv("HL_CLOTH_TIME"), *r = getenv("HL_CLOTH_REC"), *e = getenv("HL_CLOTH_EVERY"), *d = getenv("HL_CLOTH_DUMP"), *dn = getenv("HL_CLOTH_DUMP_N");
    time_on = t && atoi(t) == 1;
#if defined(A64_STORE_LOG)
    rec_on = r ? atoi(r) : 0;
    if (rec_on < 0 || rec_on > 2) rec_on = 0;
    if (e && atoi(e) > 0) every = atoi(e);
    if (dn && atoi(dn) > 0) dump_n = atoi(dn);
    if (rec_on && d && d[0]) dump_f = fopen(d, "w");
#else
    (void)r, (void)e, (void)d, (void)dn;
#endif
}
