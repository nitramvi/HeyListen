// Copyright (C) 2026 Sacrappy

/* REPLAY2, the game's LSE atomics under the write-log replay. The lifted forms are NOT written here: tests/test_lse_replay.py makes them with nx2/insn.py
   (lse(), cas(): LDADD, LDSET, LDCLR, SWP, CAS) into hl_lse_gen.h, and nx2/rtgen.py's ALOG_OVERRIDE (the macros that log the builtins) into hl_alog.h; this
   file compiles both exactly as the check build's lifted chunk does, runs each as the "translated" function and replays a native that uses
   hl_replay_atomic_*. Right natives are clean; wrong ones (operand, address, a CAS that should have failed) are mismatches; a failed CAS is a load event.
   Built with -DHL_REPLAY_TEST -DA64_STORE_LOG -DA64_LIFT_ATOMIC_LOG. */
#include "hl_replay.h"
#include <stdarg.h>
#include <time.h>

uint8_t *rt_mem;
static int failed;
#define CHECK(cond, what) do { if (!(cond)) { printf("FAIL: %s (line %d)\n", what, __LINE__); failed = 1; } } while (0)

typedef struct { uint64_t a, old, nw; uint32_t n; } sl_ent;
_Thread_local uint32_t a64_slog_on;
static sl_ent slog[256];
static uint32_t sl_n, sl_over;
void a64_slog_rec(uint64_t a, uint32_t n, uint64_t v) {
    if (sl_n >= 256) { sl_over++; return; }
    sl_ent *e = &slog[sl_n++];
    e->a = a; e->n = n; e->old = 0; e->nw = n == 8 ? v : v & ((1ull << (8 * n)) - 1);
    memcpy(&e->old, GP(a), n);
}
void a64_slog_rec2(uint64_t a, uint32_t n, uint64_t old, uint64_t nw) {
    if (sl_n >= 256) { sl_over++; return; }
    sl_ent *e = &slog[sl_n++];
    e->a = a; e->n = n; e->old = old; e->nw = nw;
}
void hl_slog_reset(void) { sl_n = sl_over = 0; }
const void *hl_slog_stores(uint32_t *n, uint32_t *over) { *n = sl_n; *over = sl_over; return slog; }
void a64_slog_atomic(uint32_t kind, uint64_t a, uint32_t n, uint64_t old, uint64_t nw);
void hos_log(const char *fmt, ...) { (void)fmt; }
int64_t hos_now_ns(void) { return (int64_t)clock() * (1000000000LL / CLOCKS_PER_SEC); }
int hl_supported_build(void) { return 1; }
static A64Fn table[16];
static uint64_t table_at[16];
static int ntable;
A64Fn hl_translated(uint64_t g) {
    for (int i = 0; i < ntable; i++) if (table_at[i] == g) return table[i];
    return NULL;
}

/* what the lifted chunk's header gives its code */
#define A64_MEM rt_mem
#define A64_PTR(a) (A64_MEM + (uint64_t)(a))
#define A64_MARK(a, n) ((void)(a), (void)(n))
#include "hl_alog.h"
#include "hl_lse_gen.h"

enum { W = 0x2000 };   /* the atomic word; x1 = the operand (or the expected value), x2 = the new value (CAS) / the old value comes back in x2 */
static int op_under_test;
static void tr_fn(Ctx *c) {
    switch (op_under_test) {
    case 0: em_ldadd(c); break;
    case 1: em_ldset(c); break;
    case 2: em_ldclr(c); break;
    case 3: em_swp(c); break;
    case 4: em_cas(c); break;
    }
    const uint64_t r = c->x[0] + 0x10;
    const uint64_t res = op_under_test == 4 ? c->x[1] : c->x[2];   /* the old value as the guest sees it */
    a64_slog_on ? a64_slog_rec(r, 8, res) : (void)0;
    memcpy(GP(r), &res, 8);
    c->x[0] = res;
}
static int nmode;   /* 0 right, 1 wrong operand, 2 wrong address, 3 a CAS that the native thinks should fail / succeed the other way */
static int nat_fn(Ctx *c, void *user) {
    (void)user;
    const uint64_t a = nmode == 2 ? c->x[0] + 4 : c->x[0];
    uint64_t old = 0;
    const uint64_t operand = nmode == 1 ? c->x[1] + 1 : c->x[1];
    switch (op_under_test) {
    case 0: old = hl_replay_atomic_rmw(a, 4, HLA_ADD, operand); break;
    case 1: old = hl_replay_atomic_rmw(a, 4, HLA_OR, operand); break;
    case 2: old = hl_replay_atomic_rmw(a, 4, HLA_AND, ~operand); break;
    case 3: old = hl_replay_atomic_rmw(a, 4, HLA_SWAP, operand); break;
    case 4: {
        const int ok = hl_replay_atomic_cas(a, 4, nmode == 3 ? c->x[1] ^ 1 : c->x[1], c->x[2], &old);
        (void)ok;
        break;
    }
    }
    const uint64_t r = c->x[0] + 0x10;
    hl_replay_store(r, &old, 8);
    c->x[0] = old;
    return 1;
}
HL_REPLAY_UNIT(unit_lse, 0x80000100ULL, "lse", nat_fn, NULL, HLR_X0, 0, 0, NULL)

static HlReplayCounters run1(int op, int nm, uint32_t word, uint64_t x1, uint64_t x2) {
    Ctx c;
    memset(rt_mem, 0xcc, 0x4000);
    memset(&c, 0, sizeof c);
    memcpy(rt_mem + W, &word, 4);
    c.x[0] = W; c.x[1] = x1; c.x[2] = x2; c.x[31] = 0x10000;
    op_under_test = op; nmode = nm;
    hl_replay_gate(&unit_lse, &c);
    return unit_lse.n;
}

int main(void) {
    rt_mem = (uint8_t *)calloc(1, 0x40000);
    table[ntable] = tr_fn; table_at[ntable++] = 0x80000100ULL;
    hl_replay_enable(&unit_lse, 0);
    static const char *const names[5] = {"ldadd", "ldset", "ldclr", "swp", "cas"};
    for (int op = 0; op < 5; op++) {
        HlReplayCounters b = unit_lse.n, a = run1(op, 0, op == 2 ? 0x7F : 100, op == 4 ? 100 : 5, op == 4 ? 777 : 0);
        CHECK(a.compared == b.compared + 1 && a.atomic_events == b.atomic_events + 1 && a.atomic_mismatch_calls == b.atomic_mismatch_calls &&
              a.mismatch_calls == b.mismatch_calls && a.outside_calls == b.outside_calls && a.reg_calls == b.reg_calls && a.racy == b.racy && a.unsupported == b.unsupported,
              names[op]);
        uint32_t w;
        memcpy(&w, rt_mem + W, 4);
        const uint32_t want = op == 0 ? 105 : op == 1 ? (100 | 5) : op == 2 ? (0x7F & ~5u) : op == 3 ? 5 : 777;
        CHECK(w == want, "the word holds the translation's result after the replay");
        b = unit_lse.n;
        a = run1(op, 1, op == 2 ? 0x7F : 100, op == 4 ? 100 : 5, op == 4 ? 777 : 0);
        if (op == 4) {   /* (the native's operand x2 is the same: a wrong expected value is mode 3) */
            CHECK(a.atomic_mismatch_calls == b.atomic_mismatch_calls, "cas: operand mode 1 changes nothing the native passes");
        } else {
            CHECK(a.atomic_mismatch_calls == b.atomic_mismatch_calls + 1, "a wrong operand is an atomic mismatch");
        }
        b = unit_lse.n;
        a = run1(op, 2, op == 2 ? 0x7F : 100, op == 4 ? 100 : 5, op == 4 ? 777 : 0);
        CHECK(a.atomic_mismatch_calls == b.atomic_mismatch_calls + 1, "a wrong address is an atomic mismatch");
    }
    /* a failed CAS (the word is not what it expected): a load event; the native's failing cas matches, the native that expects it to work does not */
    {
        HlReplayCounters b = unit_lse.n, a = run1(4, 0, 50, 100, 777);
        CHECK(a.compared == b.compared + 1 && a.atomic_mismatch_calls == b.atomic_mismatch_calls && a.atomic_events == b.atomic_events + 1, "a failed cas: answered as a load");
        uint32_t w;
        memcpy(&w, rt_mem + W, 4);
        CHECK(w == 50, "a failed cas leaves the word");
        b = unit_lse.n;
        a = run1(4, 3, 50, 100, 777);   /* the native expects another value: x1 ^ 1 = 101, still not 50: also fails: matches */
        CHECK(a.atomic_mismatch_calls == b.atomic_mismatch_calls, "a native cas that also fails matches");
        b = unit_lse.n;
        a = run1(4, 3, 100, 100, 777);   /* the translation's cas succeeds, the native's expected value is wrong: mismatch */
        CHECK(a.atomic_mismatch_calls == b.atomic_mismatch_calls + 1, "a native cas that should have worked does not match");
    }
    printf(failed ? "FAILED\n" : "OK: lifted LSE atomics through the replay\n");
    return failed;
}
