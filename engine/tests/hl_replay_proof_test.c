// Copyright (C) 2026 Sacrappy

/* REPLAY2 proof unit (host/hl_replay_proof.c) against the REAL lifted text of 0x81920000: tests/test_replay_proof.py copies that function from the lift's work
   folder into hl_proof_gen.h (a temporary file: nothing of the game is kept in the repo) and this harness compiles it with a made-up register file and guest
   memory, as the "translation", and replays the unit's native on thousands of random objects: both branches (the callee taken or not), the ladder of limits.
   The callee 0x81708ea0 is made up (it writes a word on the caller's frame and says yes or no). Built with -DHL_REPLAY_TEST -DA64_STORE_LOG -DA64_LIFT_ATOMIC_LOG. */
#include "hl_replay.h"
#include <stdarg.h>
#include <time.h>

uint8_t *rt_mem;
static int failed;
typedef struct { uint64_t a, old, nw; uint32_t n; } sl_ent;
_Thread_local uint32_t a64_slog_on;
static sl_ent slog[4096];
static uint32_t sl_n, sl_over;
void a64_slog_rec(uint64_t a, uint32_t n, uint64_t v) {
    if (sl_n >= 4096) { sl_over++; return; }
    sl_ent *e = &slog[sl_n++];
    e->a = a; e->n = n; e->old = 0; e->nw = n == 8 ? v : v & ((1ull << (8 * n)) - 1);
    memcpy(&e->old, GP(a), n);
}
void a64_slog_rec2(uint64_t a, uint32_t n, uint64_t old, uint64_t nw) {
    if (sl_n >= 4096) { sl_over++; return; }
    sl_ent *e = &slog[sl_n++];
    e->a = a; e->n = n; e->old = old; e->nw = nw;
}
void hl_slog_reset(void) { sl_n = sl_over = 0; }
const void *hl_slog_stores(uint32_t *n, uint32_t *over) { *n = sl_n; *over = sl_over; return slog; }
void a64_slog_atomic(uint32_t kind, uint64_t a, uint32_t n, uint64_t old, uint64_t nw);
static int nlogs;
void hos_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if (nlogs++ < 3) { vprintf(fmt, ap); printf("\n"); }
    va_end(ap);
}
int64_t hos_now_ns(void) { return (int64_t)clock() * (1000000000LL / CLOCKS_PER_SEC); }
int hl_supported_build(void) { return 1; }
static A64Fn table[8];
static uint64_t table_at[8];
static int ntable;
A64Fn hl_translated(uint64_t g) {
    for (int i = 0; i < ntable; i++) if (table_at[i] == g) return table[i];
    return NULL;
}

/* the lifted chunk's header, as far as this function needs it */
#define A64_NOESC
#define A64_MEM rt_mem
#define A64_PTR(a) (A64_MEM + (uint64_t)(a))
#define A64_MARK(a, n) ((void)(a), (void)(n))
#define A64_POLL(c) ((void)0)
static uint64_t recomp_load32(Ctx *c, uint64_t a) { uint32_t v; (void)c; memcpy(&v, GP(a), 4); return v; }
static uint64_t recomp_load64(Ctx *c, uint64_t a) { uint64_t v; (void)c; memcpy(&v, GP(a), 8); return v; }
static void tstore(uint64_t a, const void *p, uint32_t n) {
    if (a64_slog_on) { uint64_t v = 0; memcpy(&v, p, n); a64_slog_rec(a, n, v); }
    memcpy(GP(a), p, n);
}
static void recomp_store64_sp(Ctx *c, uint64_t a, uint64_t v) { (void)c; tstore(a, &v, 8); }
static void recomp_stp64_sp(Ctx *c, uint64_t a, uint64_t v0, uint64_t v1) { recomp_store64_sp(c, a, v0); recomp_store64_sp(c, a + 8, v1); }
static void recomp_ldp64(Ctx *c, uint64_t a, uint64_t *lo, uint64_t *hi) { *lo = recomp_load64(c, a); *hi = recomp_load64(c, a + 8); }
#include "hl_alog.h"

static int callee_yes = 1;
static void f_81708ea0(Ctx *c) {   /* made up: the word on the caller's frame (x3) gets a value, x0 says whether it worked */
    const uint32_t v = 3 + (uint32_t)c->x[1];
    tstore(c->x[3], &v, 4);
    c->x[0] = callee_yes;
}
#include "hl_proof_gen.h"   /* f_81920000, the lifted text */

/* the unit under test, with the engine's macros made up */
#define HL_CHECK_GATE(addr, hash) volatile int hl_gate_on_##addr; int hl_gate_##addr(Ctx *c)
#define G32(a) (*(uint32_t *)GP(a))
#define G64(a) (*(uint64_t *)GP(a))
#include "../host/hl_replay_proof.c"

static uint64_t rs = 88172645463325252ull;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 11); }

enum { OBJ = 0x1000, TAB = 0x2000, CELLS = 0x3000, SP = 0x10000 };
static void layout(uint32_t idx, uint32_t cellno, uint32_t taken, uint32_t limit, uint32_t recno) {
    memset(rt_mem, 0, 0x20000);
    const uint64_t t = TAB, cells = CELLS;
    memcpy(rt_mem + OBJ + 368, &t, 8);
    memcpy(rt_mem + OBJ + 1472, &cells, 8);
    memcpy(rt_mem + OBJ + 296, &recno, 4);
    memcpy(rt_mem + TAB + (uint64_t)(int64_t)(int32_t)(idx + 1) * 64, &cellno, 4);
    const uint64_t cell = ((uint64_t)limit << 32) | taken;
    memcpy(rt_mem + CELLS + (uint64_t)cellno * 64, &cell, 8);
    /* the ladder: (limit at -8, value at -16 from the next pair) records, descending limits, a 0 at the bottom */
    for (uint32_t k = 0; k < 10; k++) {
        const uint64_t at = OBJ + (uint64_t)recno * 16 + 56 - 16 * (uint64_t)k;
        const uint32_t lim = k == 9 ? 0 : 200 - k * 20 - (rnd() % 10);
        memcpy(rt_mem + at - 8, &lim, 4);
        const uint64_t val = 0x1000 + rnd() % 0x100;
        memcpy(rt_mem + at - 16, &val, 8);
    }
}

int main(void) {
    rt_mem = (uint8_t *)calloc(1, 0x40000);
    table[ntable] = f_81920000; table_at[ntable++] = 0x81920000ULL;
    table[ntable] = f_81708ea0; table_at[ntable++] = 0x81708ea0ULL;
    hl_replay_enable(&proof_unit, 0);
    int ncallee = 0, nfail0 = 0;
    for (int trial = 0; trial < 4000; trial++) {
        const uint32_t idx = rnd() % 8, cellno = rnd() % 6, recno = rnd() % 3;
        const uint32_t limit = rnd() % 60, taken = rnd() % 70;
        callee_yes = (rnd() % 5) != 0;
        layout(idx, cellno, taken, limit, recno);
        Ctx c;
        memset(&c, 0, sizeof c);
        c.x[0] = OBJ; c.x[1] = idx; c.x[19] = 0x1919; c.x[29] = 0x2929; c.x[30] = 0x3030; c.x[31] = SP;
        const int wasyes = taken >= limit;
        ncallee += wasyes;
        nfail0 += wasyes && !callee_yes;
        hl_replay_gate(&proof_unit, &c);
    }
    const HlReplayCounters n = proof_unit.n;
    printf("proof unit: %lld calls, %lld compared, %lld mismatching, %lld outside, %lld reg, %lld atomic mismatches, %lld racy; %d took the callee, %d of them answered 0\n",
           (long long)n.calls, (long long)n.compared, (long long)n.mismatch_calls, (long long)n.outside_calls, (long long)n.reg_calls, (long long)n.atomic_mismatch_calls,
           (long long)n.racy, ncallee, nfail0);
    if (n.compared != 4000 || n.mismatch_calls || n.outside_calls || n.reg_calls || n.fpsr_calls || n.atomic_mismatch_calls || n.racy || n.declined || n.unlisted_atomic_calls)
        failed = 1;
    printf(failed ? "FAILED\n" : "OK: the proof unit is CLEAN against the lifted text\n");
    return failed;
}
