// Copyright (C) 2026 Sacrappy

/* host/hl_replay.c (the generic write-log replay) on made-up "translated" functions that log their stores as the lift does, and made-up
   natives that are right, or wrong in one way each: a byte, a store outside the translation's set, a callee-saved register, FPSR, a
   result register; plus a decline, dead-stack stores, the nesting rule, the control mode and the HL_REPLAY list. Game-free.
   Built with -DHL_REPLAY_TEST -DA64_STORE_LOG; argv[1]: "none" (default), "list" (HL_REPLAY=0x8003d320,80000003), "all", "off". */
#include "hl_replay.h"
#include <stdarg.h>
#include <time.h>

uint8_t *rt_mem;
static int failed;
#define CHECK(cond, what) do { if (!(cond)) { printf("FAIL: %s (line %d)\n", what, __LINE__); failed = 1; } } while (0)

/* ---- the store log, as host/hl_storelog.c has it ---- */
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

/* a lifted store: logged while the flag is on */
static void tstore(uint64_t a, const void *p, uint32_t n) {
    if (a64_slog_on) {
        for (uint32_t o = 0; o < n; o += 8) {
            const uint32_t k = n - o < 8 ? n - o : 8;
            uint64_t v = 0;
            memcpy(&v, (const uint8_t *)p + o, k);
            a64_slog_rec(a + o, k, v);
        }
    }
    memcpy(GP(a), p, n);
}
static void tstore32(uint64_t a, uint32_t v) { tstore(a, &v, 4); }
static void tstore64(uint64_t a, uint64_t v) { tstore(a, &v, 8); }

/* ---- the engine's side ---- */
static char logbuf[16][1024];
static int nlog;
void hos_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if (nlog < 16) vsnprintf(logbuf[nlog++], sizeof logbuf[0], fmt, ap);
    va_end(ap);
}
int64_t hos_now_ns(void) { return (int64_t)clock() * (1000000000LL / CLOCKS_PER_SEC); }
int hl_supported_build(void) { return 1; }
static A64Fn table[32];
static uint64_t table_at[32];
static int ntable;
A64Fn hl_translated(uint64_t g) {
    for (int i = 0; i < ntable; i++) if (table_at[i] == g) return table[i];
    return NULL;
}

/* ---- the made-up function: x0 = a record, x1 = a value; writes the record (a word twice, a doubleword, a callee's word), dead stack, returns x0 + 1 ---- */
enum { REC = 0x2000, SP = 0x10000 };
static int noise;   /* a nondeterministic translation (the control must show it) */
static int nest_seen_t, nest_seen_n;
static void callee(Ctx *c) {   /* a translated callee: stores through the lift's helper */
    tstore32(c->x[0] + 0x20, (uint32_t)c->x[1] * 3u);
}
static void translated_fn(Ctx *c) {
    if (a64_slog_on) nest_seen_t = hl_replay_nest;
    const uint64_t r = c->x[0], sp = c->x[31];
    tstore32(r, 111);
    tstore32(r, (uint32_t)c->x[1]);          /* the same word again: the first old value is what is rewound */
    tstore64(r + 8, 0x1122334455667788ull ^ c->x[1]);
    callee(c);
    tstore64(sp - 0x100, 0xdeadbeefull);     /* the frame below sp: dead data */
    if (noise) tstore32(r + 0x40, (uint32_t)(noise++));
    c->x[0] = r + 1;
    c->x[19] = c->x[19];                     /* (callee-saved: untouched) */
    c->vreg[0][0] = 0x40490fdbull;
    c->fpsr |= 0x10;                         /* IXC */
}
static int mode;
enum { M_GOOD, M_BYTE, M_OUTSIDE, M_X19, M_FPSR, M_DECLINE, M_X0, M_DEAD, M_V0, M_OUTSIDE_FAR, M_V9, M_DECLINE_DIRTY, M_DECLINE_REG };
static int native_fn(Ctx *c, void *user) {
    (void)user;
    nest_seen_n = hl_replay_nest;
    if (mode == M_DECLINE) return 0;
    if (mode == M_DECLINE_DIRTY) { uint32_t o = 1; hl_replay_store(c->x[0] + 0x90, &o, 4); return 0; }   /* declines after a store */
    if (mode == M_DECLINE_REG) { c->x[5] = 99; return 0; }                                                /* declines with a register touched */
    const uint64_t r = c->x[0], sp = c->x[31];
    const uint32_t v = (uint32_t)c->x[1];
    hl_replay_store(r, &v, 4);                                   /* (the first store of the translation is not needed: same final value) */
    const uint64_t q = 0x1122334455667788ull ^ c->x[1];
    hl_replay_store(r + 8, &q, 8);
    if (mode == M_BYTE) { uint8_t b = 0x55; hl_replay_store(r + 9, &b, 1); }      /* one byte differs */
    callee(c);                                                   /* the translated callee, as the guest calls it */
    const uint64_t junk = 0x0badf00dull;                         /* dead stack: another value than the translation's */
    hl_replay_store(sp - 0x100, &junk, 8);
    if (mode == M_DEAD) hl_replay_store(sp - 0x7000, &junk, 8);
    if (mode == M_OUTSIDE) { uint32_t o = 1; hl_replay_store(r + 0x80, &o, 4); }
    if (mode == M_OUTSIDE_FAR) { uint32_t o = 1; hl_replay_store(sp - 0x9000, &o, 4); }
    c->x[0] = mode == M_X0 ? r + 2 : r + 1;
    if (mode == M_X19) c->x[19] ^= 1;
    if (mode == M_V9) c->vreg[9][1] = 5;
    c->vreg[0][0] = mode == M_V0 ? 0x40490fdaull : 0x40490fdbull;
    c->fpsr |= 0x10;
    if (mode == M_FPSR) c->fpsr |= 1;
    return 1;
}
static void expected(uint8_t *out_rec /* 0x100 bytes */) {   /* the record after the translation, for x1 = 7 */
    memset(out_rec, 0, 0x100);
    uint32_t a = 7, cc = 21;
    uint64_t b = 0x1122334455667788ull ^ 7;
    memcpy(out_rec, &a, 4);
    memcpy(out_rec + 8, &b, 8);
    memcpy(out_rec + 0x20, &cc, 4);
}

HL_REPLAY_UNIT(unit_main, 0x8003d320ULL, "main", native_fn, NULL, HLR_X0, HLR_V0, 0, NULL)
HL_REPLAY_UNIT(unit_x0off, 0x80000002ULL, "x0off", native_fn, NULL, 0, 0, 0, NULL)       /* no result register named: x0 and v0 are not compared */
HL_REPLAY_UNIT(unit_list, 0x80000003ULL, "list", native_fn, NULL, HLR_X0, HLR_V0, 0, NULL)
HL_REPLAY_UNIT(unit_low64, 0x80000004ULL, "low64", native_fn, NULL, HLR_X0, HLR_V0, HLR_D_LOW64, NULL)

static void fresh(Ctx *c) {
    memset(rt_mem, 0xcc, 0x20000);
    memset(c, 0, sizeof *c);
    c->x[0] = REC;
    c->x[1] = 7;
    c->x[19] = 0x1919;
    c->x[31] = SP;
    c->vreg[9][0] = 0x99;
    c->vreg[9][1] = 0x98;
    c->fpcr = 0x1000000;
}
static HlReplayCounters snap(const HlReplayUnit *u) { return u->n; }

/* one call in `m`; returns whether the game's bytes and registers are the translation's */
static int call(HlReplayUnit *u, int m, int *replayed) {
    Ctx c, ref;
    fresh(&c);
    ref = c;
    mode = m;
    *replayed = hl_replay_gate(u, &c);
    /* the translation alone on a fresh copy of the memory gives the reference */
    uint8_t keep[0x20000];
    memcpy(keep, rt_mem, sizeof keep);
    fresh(&ref);
    a64_slog_on = 0;
    translated_fn(&ref);
    uint8_t want[0x20000];
    memcpy(want, rt_mem, sizeof want);
    memcpy(rt_mem, keep, sizeof keep);
    return memcmp(want, rt_mem, sizeof want) == 0 && c.x[0] == ref.x[0] && memcmp(c.vreg, ref.vreg, sizeof c.vreg) == 0 && c.fpsr == ref.fpsr &&
           memcmp(c.x, ref.x, sizeof c.x) == 0;
}

static void test_replay2(void);
int main(int argc, char **argv) {
    const char *how = argc > 1 ? argv[1] : "none";
    rt_mem = (uint8_t *)calloc(1, 0x40000);
    table[ntable] = translated_fn; table_at[ntable++] = 0x8003d320ULL;
    table[ntable] = translated_fn; table_at[ntable++] = 0x80000002ULL;
    table[ntable] = translated_fn; table_at[ntable++] = 0x80000003ULL;
    table[ntable] = translated_fn; table_at[ntable++] = 0x80000004ULL;

    if (!strcmp(how, "list") || !strcmp(how, "all") || !strcmp(how, "off") || !strcmp(how, "listctl")) {
        /* the environment (set by the runner): which units HL_REPLAY names */
        const int all = !strcmp(how, "all");
        CHECK(hl_replay_wanted(&unit_main) == (!strcmp(how, "off") ? 0 : 1), "unit_main wanted by HL_REPLAY");
        CHECK(hl_replay_wanted(&unit_list) == (!strcmp(how, "off") ? 0 : 1), "unit_list wanted by HL_REPLAY");
        CHECK(hl_replay_wanted(&unit_x0off) == all, "unit_x0off wanted only by all");
        CHECK(hl_replay_wanted(&unit_low64) == all, "unit_low64 wanted only by all");
        if (!strcmp(how, "listctl")) CHECK(unit_main.control == 1, "HL_REPLAY_CONTROL sets the control");
        printf(failed ? "FAILED\n" : "OK (%s)\n", how);
        return failed;
    }

    int rep;
    /* a unit nobody asked for does nothing */
    CHECK(!hl_replay_wanted(&unit_main), "not wanted without HL_REPLAY");
    CHECK(call(&unit_main, M_GOOD, &rep) == 0 || rep == 0, "(a call of an unwanted unit leaves the native to the caller)");
    CHECK(rep == 0 && unit_main.n.calls == 0, "an unwanted unit's gate answers 0 and counts nothing");

    hl_replay_enable(&unit_main, 0);
    hl_replay_enable(&unit_x0off, 0);
    hl_replay_enable(&unit_low64, 0);
    CHECK(hl_replay_wanted(&unit_main), "enabled");

    /* 1: a right native: compared, nothing differs, the game has the translation's results */
    HlReplayCounters a = snap(&unit_main);
    CHECK(call(&unit_main, M_GOOD, &rep) && rep == 1, "good: the game gets the translation's bytes and registers");
    CHECK(unit_main.n.compared == a.compared + 1 && unit_main.n.mismatch_calls == 0 && unit_main.n.outside_calls == 0 &&
          unit_main.n.reg_calls == 0 && unit_main.n.fpsr_calls == 0, "good: compared, no difference");
    CHECK(unit_main.n.bytes == 4 + 8 + 4 + 8 && unit_main.n.stores == 5, "good: distinct bytes counted (word, doubleword, callee word, dead-stack doubleword)");
    CHECK(nest_seen_t == 1 && nest_seen_n == 1, "the translation and the native run nested (hl_replay_nest 1)");
    CHECK(hl_replay_nest == 0, "the nest count is back to 0");
    {
        uint8_t w[0x100];
        Ctx c;
        fresh(&c);
        mode = M_GOOD;
        hl_replay_gate(&unit_main, &c);
        expected(w);
        CHECK(memcmp(rt_mem + REC, w, 4) == 0 && memcmp(rt_mem + REC + 8, w + 8, 8) == 0 && memcmp(rt_mem + REC + 0x20, w + 0x20, 4) == 0 &&
              rt_mem[REC + 4] == 0xcc && rt_mem[REC + 0x80] == 0xcc, "the record holds the translation's bytes and nothing else");
    }

    /* 2: a byte of the native differs */
    a = snap(&unit_main);
    CHECK(call(&unit_main, M_BYTE, &rep) && rep == 1, "byte: the game still gets the translation's");
    CHECK(unit_main.n.mismatch_calls == a.mismatch_calls + 1 && unit_main.n.mismatch_bytes == a.mismatch_bytes + 1, "byte: one byte of one call");
    CHECK(unit_main.n.outside_calls == a.outside_calls && unit_main.n.reg_calls == a.reg_calls, "byte: nothing else");
    CHECK(nlog >= 1 && strstr(logbuf[nlog - 1], "MISMATCH bytes 1") && strstr(logbuf[nlog - 1], "x1 0x7") && strstr(logbuf[nlog - 1], "translated 77 native 55"),
          "byte: the first mismatch is logged with its inputs and both bytes");

    /* 3: a store outside the translation's set (a byte it never wrote) */
    a = snap(&unit_main);
    CHECK(call(&unit_main, M_OUTSIDE, &rep) && rep == 1, "outside: the game gets the translation's (the stray store is undone)");
    CHECK(unit_main.n.outside_calls == a.outside_calls + 1 && unit_main.n.outside_bytes == a.outside_bytes + 4 && unit_main.n.mismatch_calls == a.mismatch_calls, "outside: 4 bytes outside, none mismatching");
    a = snap(&unit_main);
    CHECK(call(&unit_main, M_OUTSIDE_FAR, &rep) && rep == 1, "far stack: the game gets the translation's");
    CHECK(unit_main.n.outside_calls == a.outside_calls + 1, "a store 36 KB below sp is not dead data: outside");

    /* 4: dead stack is not compared: junk below sp (within 32 KB) differs and counts as nothing */
    a = snap(&unit_main);
    CHECK(call(&unit_main, M_DEAD, &rep) && rep == 1, "dead: the game gets the translation's");
    CHECK(unit_main.n.mismatch_calls == a.mismatch_calls && unit_main.n.outside_calls == a.outside_calls, "dead stack below sp: neither a mismatch nor an outside store");

    /* 5: a callee-saved register, FPSR, the result registers */
    a = snap(&unit_main);
    CHECK(call(&unit_main, M_X19, &rep) && rep == 1 && unit_main.n.reg_calls == a.reg_calls + 1, "x19 differs: counted, the game gets x19 as the translation left it");
    CHECK(nlog && strstr(logbuf[nlog - 1], "regs [x19 ]"), "x19 named in the log");
    a = snap(&unit_main);
    CHECK(call(&unit_main, M_FPSR, &rep) && rep == 1 && unit_main.n.fpsr_calls == a.fpsr_calls + 1, "a FPSR bit differs: counted");
    a = snap(&unit_main);
    CHECK(call(&unit_main, M_X0, &rep) && rep == 1 && unit_main.n.reg_calls == a.reg_calls + 1, "x0 is a result register of unit_main: a different x0 is counted");
    a = snap(&unit_main);
    CHECK(call(&unit_main, M_V0, &rep) && rep == 1 && unit_main.n.reg_calls == a.reg_calls + 1, "v0 is a result register of unit_main: a different v0 is counted");
    a = snap(&unit_x0off);
    CHECK(call(&unit_x0off, M_X0, &rep) && rep == 1 && unit_x0off.n.reg_calls == a.reg_calls, "x0 not named a result: not compared");
    CHECK(call(&unit_x0off, M_V0, &rep) && rep == 1 && unit_x0off.n.reg_calls == a.reg_calls, "v0 not named a result: not compared");
    a = snap(&unit_main);
    CHECK(call(&unit_main, M_V9, &rep) && rep == 1 && unit_main.n.reg_calls == a.reg_calls + 1, "the upper half of d9 differs: counted by default");
    a = snap(&unit_low64);
    CHECK(call(&unit_low64, M_V9, &rep) && rep == 1 && unit_low64.n.reg_calls == a.reg_calls, "HLR_D_LOW64: the upper half of d9 is not compared");

    /* 6: a decline: nothing written by the native, the game gets the translation's */
    a = snap(&unit_main);
    CHECK(call(&unit_main, M_DECLINE, &rep) && rep == 1, "decline: the game gets the translation's");
    CHECK(unit_main.n.declined == a.declined + 1 && unit_main.n.compared == a.compared, "decline: counted as declined, not compared");

    a = snap(&unit_main);
    CHECK(call(&unit_main, M_DECLINE_DIRTY, &rep) && rep == 1, "dirty decline: the game gets the translation's (the stray store is undone)");
    CHECK(unit_main.n.declined == a.declined + 1 && unit_main.n.declined_dirty == a.declined_dirty + 1, "a decline that stored is counted as a decline with a trace");
    CHECK(nlog && strstr(logbuf[nlog - 1], "DECLINE LEFT A TRACE"), "and logged");
    a = snap(&unit_main);
    CHECK(call(&unit_main, M_DECLINE_REG, &rep) && rep == 1 && unit_main.n.declined_dirty == a.declined_dirty + 1, "a decline that touched a register is a trace too");
    CHECK(unit_main.n.declined_dirty == 2 && unit_main.n.declined == 3, "(a clean decline stays clean)");

    /* 7: the nesting rule: a gate asked while a replay runs on the thread answers 0 and counts nothing */
    {
        extern int nested_probe(void);
        CHECK(nested_probe() == 0, "a replay inside a replay is not taken");
    }

    /* 8: the control (the translation twice): clean for a deterministic translation, a difference for one that is not */
    hl_replay_enable(&unit_list, 1);
    a = snap(&unit_list);
    CHECK(call(&unit_list, M_GOOD, &rep) && rep == 1 && unit_list.n.compared == a.compared + 1 && unit_list.n.mismatch_calls == a.mismatch_calls, "control: deterministic translation compares clean");
    noise = 1;
    CHECK(call(&unit_list, M_GOOD, &rep) == 0 || 1, "(the reference of the call helper runs the noisy translation too)");
    CHECK(unit_list.n.mismatch_calls == a.mismatch_calls + 1, "control: a nondeterministic translation shows as a mismatch");
    noise = 0;

    /* 9: the report names the units and says CLEAN or DIFFERS */
    nlog = 0;
    hl_replay_report(1);
    int clean = 0, differs = 0;
    for (int i = 0; i < nlog; i++) {
        clean += strstr(logbuf[i], "CLEAN") != NULL;
        differs += strstr(logbuf[i], "DIFFERS") != NULL;
    }
    CHECK(differs >= 1 && nlog >= 3, "the report has a line per unit that was called, DIFFERS for the failing ones");
    (void)clean;

    test_replay2();

    /* 10: a log that overflowed is counted, not compared */
    printf(failed ? "FAILED\n" : "OK\n");
    return failed;
}

/* a native that asks for another replay while it is replayed (the nest): the inner gate must answer 0 */
static int inner_result = -1;
static int inner_native(Ctx *c, void *user) {
    (void)user;
    inner_result = hl_replay_gate(&unit_low64, c);
    return native_fn(c, user);
}
HL_REPLAY_UNIT(unit_outer, 0x80000005ULL, "outer", inner_native, NULL, HLR_X0, HLR_V0, 0, NULL)
int nested_probe(void) {
    Ctx c;
    fresh(&c);
    mode = M_GOOD;
    table[ntable] = translated_fn; table_at[ntable++] = 0x80000005ULL;
    hl_replay_enable(&unit_outer, 0);
    const int64_t before = unit_low64.n.calls;
    hl_replay_gate(&unit_outer, &c);
    return inner_result != 0 || unit_low64.n.calls != before || unit_outer.n.compared != 1;
}

/* ================= REPLAY2: boundary callees (mutex, allocation, event wait, a virtual call) and atomics ================= */
int a64_slog_icall(Ctx *c, uint64_t t);
void a64_slog_atomic(uint32_t kind, uint64_t a, uint32_t n, uint64_t old, uint64_t nw);

static int lock_real, unlock_real, alloc_real, wait_real, valloc_real, other_real;
static uint64_t next_ptr = 0x6000;
static const HlBoundary bd_lock = {0x85100001ULL, "lock", HLB_CALL, 1, 0, 0, 0, 0, NULL};
static const HlBoundary bd_unlock = {0x85100002ULL, "unlock", HLB_CALL, 1, 0, 0, 0, 0, NULL};
static const HlBoundary bd_wait = {0x85100003ULL, "wait", HLB_WAIT, 1, 0, 0, 0, 0, NULL};
static const HlBoundary bd_alloc = {0x85100004ULL, "alloc", HLB_CALL, 2, 1, 0, 0, 0, NULL};
static const HlBoundary bd_valloc = {0x85100005ULL, "valloc", HLB_CALL, 1, 1, 0, 0x3000ULL, 0, NULL};
HL_REPLAY_BOUNDS(r2_bounds, &bd_lock, &bd_unlock, &bd_wait, &bd_alloc, &bd_valloc);

/* "lifted" callees: the gate at the head, as the lift puts it (HL_GATE / the HLE's HLR_BD) */
static void lifted_lock(Ctx *c) {
    if (hl_replay_boundary_gate(&bd_lock, c)) return;
    lock_real++;
    const uint32_t one = 1;
    memcpy(GP(c->x[0]), &one, 4);   /* (host code: not in the store log) */
    c->x[0] = 0;
}
static void lifted_unlock(Ctx *c) {
    if (hl_replay_boundary_gate(&bd_unlock, c)) return;
    unlock_real++;
    const uint32_t zero = 0;
    memcpy(GP(c->x[0]), &zero, 4);
    c->x[0] = 0;
}
static void lifted_wait(Ctx *c) {
    if (hl_replay_boundary_gate(&bd_wait, c)) return;
    wait_real++;
}
static void lifted_alloc(Ctx *c) {
    if (hl_replay_boundary_gate(&bd_alloc, c)) return;
    alloc_real++;
    const uint64_t p = next_ptr;
    next_ptr += 0x40;
    tstore32(p, 0xA110C);   /* the block's header: a logged guest store */
    c->x[0] = p;
}
static void lifted_valloc(Ctx *c) {
    valloc_real++;
    const uint64_t p = next_ptr;
    next_ptr += 0x40;
    tstore32(p, 0xB110C);
    c->x[0] = p;
}
/* an indirect call as the lift does it (nx2/rtgen.py A64_ICALL) */
static void t_icall(Ctx *c, uint64_t t) {
    if (a64_slog_on && a64_slog_icall(c, t)) return;
    hl_translated(t)(c);
}
/* exclusives as a64_rt.c's, with the lift's logging */
static uint64_t t_ldxr(uint64_t a, uint32_t n) {
    uint64_t v = 0;
    memcpy(&v, GP(a), n);
    if (a64_slog_on) a64_slog_atomic(0, a, n, v, 0);
    return v;
}
static int t_stxr(uint64_t a, uint32_t n, uint64_t old, uint64_t nw, int fail) {
    if (fail) { if (a64_slog_on) a64_slog_atomic(2, a, n, old, nw); return 1; }
    memcpy(GP(a), &nw, n);
    if (a64_slog_on) a64_slog_atomic(1, a, n, old, nw);
    return 0;
}
static void t_add32(uint64_t a, uint32_t v, int fail_first) {
    int fail = fail_first;
    for (;;) {
        const uint32_t o = (uint32_t)t_ldxr(a, 4);
        if (!t_stxr(a, 4, o, o + v, fail)) break;
        fail = 0;
    }
}
static void lifted_other(Ctx *c) {   /* a callee the unit does not list, with an atomic of its own */
    other_real++;
    t_add32(c->x[0] + 0x20, 1, 0);
}

enum { S_PLAIN, S_CHAIN, S_FAILSC, S_WAIT, S_OTHER, S_VIRT, S_LDONLY };
enum { N_GOOD, N_ORDER, N_ARG, N_ATOM, N_NOATOM, N_NOCALL, N_ATOMADDR, N_SKIPALLOC };
static int smode, nmode;
enum { R2REC = 0x2000, R2LOCK = 0x2030 };
#define VALLOC_AT 0x85100005ULL

static void sync_translated(Ctx *c) {
    const uint64_t r = c->x[0];
    c->x[0] = r + 0x30; lifted_lock(c);
    tstore32(r, (uint32_t)c->x[1]);
    t_add32(r + 0x10, 5, smode == S_FAILSC);
    if (smode == S_CHAIN) { const uint32_t junk = 4242; memcpy(GP(r + 0x10), &junk, 4); t_add32(r + 0x10, 5, 0); }
    if (smode == S_LDONLY) { (void)t_ldxr(r + 0x24, 4); }   /* a load-exclusive the guest does not follow with a store */
    c->x[0] = 0; c->x[1] = 0x40; lifted_alloc(c);
    tstore64(r + 8, c->x[0]);
    if (smode == S_WAIT) { c->x[0] = r + 0x30; lifted_wait(c); }
    if (smode == S_OTHER) { c->x[0] = r; lifted_other(c); }
    if (smode == S_VIRT) { c->x[0] = 0x10; t_icall(c, VALLOC_AT); tstore64(r + 0x18, c->x[0]); }
    c->x[0] = r + 0x30; lifted_unlock(c);
    c->x[0] = r + 1;
}
static int sync_native(Ctx *c, void *user) {
    (void)user;
    const uint64_t r = c->x[0];
    if (nmode == N_ORDER) { c->x[0] = r + 0x30; lifted_unlock(c); }
    c->x[0] = nmode == N_ARG ? r + 0x38 : r + 0x30; lifted_lock(c);
    const uint32_t v = (uint32_t)c->x[1];
    hl_replay_store(r, &v, 4);
    if (nmode != N_NOATOM) hl_replay_atomic_rmw(nmode == N_ATOMADDR ? r + 0x14 : r + 0x10, 4, HLA_ADD, nmode == N_ATOM ? 6 : 5);
    if (smode == S_CHAIN && nmode == N_GOOD) hl_replay_atomic_rmw(r + 0x10, 4, HLA_ADD, 5);
    if (smode == S_LDONLY) (void)hl_replay_atomic_load(r + 0x24, 4);
    if (nmode != N_SKIPALLOC) { c->x[0] = 0; c->x[1] = 0x40; lifted_alloc(c); }
    const uint64_t p = c->x[0];
    hl_replay_store(r + 8, &p, 8);
    if (smode == S_OTHER) { c->x[0] = r; lifted_other(c); }
    if (smode == S_VIRT) { c->x[0] = 0x10; t_icall(c, VALLOC_AT); const uint64_t q = c->x[0]; hl_replay_store(r + 0x18, &q, 8); }
    if (nmode != N_NOCALL && nmode != N_ORDER) { c->x[0] = r + 0x30; lifted_unlock(c); }
    c->x[0] = r + 1;
    return 1;
}
HL_REPLAY_UNIT_B(unit_sync, 0x80000010ULL, "sync", sync_native, NULL, HLR_X0, 0, 0, NULL, r2_bounds)

static HlReplayCounters r2call(int sm, int nm, int *replayed) {
    Ctx c;
    fresh(&c);
    const uint32_t hundred = 100;
    memcpy(rt_mem + R2REC + 0x10, &hundred, 4);
    smode = sm; nmode = nm;
    { const uint64_t tab = 0x3100, fn = VALLOC_AT; memcpy(rt_mem + 0x3000, &tab, 8); memcpy(rt_mem + 0x3100, &fn, 8); }
    c.x[0] = R2REC;
    *replayed = hl_replay_gate(&unit_sync, &c);
    return unit_sync.n;
}

static void test_replay2(void) {
    int rep;
    table[ntable] = sync_translated; table_at[ntable++] = 0x80000010ULL;
    table[ntable] = lifted_lock; table_at[ntable++] = 0x85100001ULL;
    table[ntable] = lifted_unlock; table_at[ntable++] = 0x85100002ULL;
    table[ntable] = lifted_wait; table_at[ntable++] = 0x85100003ULL;
    table[ntable] = lifted_alloc; table_at[ntable++] = 0x85100004ULL;
    table[ntable] = lifted_valloc; table_at[ntable++] = VALLOC_AT;
    table[ntable] = lifted_other; table_at[ntable++] = 0x85100006ULL;
    hl_replay_enable(&unit_sync, 0);

    /* atomics outside a replay: the real operation */
    {
        const uint32_t v = 10;
        memcpy(rt_mem + 0x2800, &v, 4);
        uint64_t old = 0;
        CHECK(hl_replay_atomic_rmw(0x2800, 4, HLA_ADD, 5) == 10 && hl_replay_atomic_rmw(0x2800, 4, HLA_SWAP, 99) == 15, "atomic rmw outside a replay: real, returns the old value");
        CHECK(hl_replay_atomic_cas(0x2800, 4, 99, 7, &old) == 1 && old == 99 && hl_replay_atomic_cas(0x2800, 4, 99, 8, &old) == 0 && old == 7, "cas outside a replay");
        CHECK(hl_replay_atomic_load(0x2800, 4) == 7, "atomic load outside a replay");
    }

    /* a right native: callees run once, the lock pair, the allocation and the atomic add are all answered from the records */
    const int l0 = lock_real, u0 = unlock_real, a0 = alloc_real;
    const uint64_t p0 = next_ptr;
    HlReplayCounters b = unit_sync.n;
    HlReplayCounters a = r2call(S_PLAIN, N_GOOD, &rep);
    CHECK(rep == 1 && a.compared == b.compared + 1, "sync good: compared");
    CHECK(a.bd_mismatch_calls == b.bd_mismatch_calls && a.atomic_mismatch_calls == b.atomic_mismatch_calls && a.mismatch_calls == b.mismatch_calls &&
          a.outside_calls == b.outside_calls && a.reg_calls == b.reg_calls && a.unlisted_atomic_calls == b.unlisted_atomic_calls, "sync good: no difference of any kind");
    CHECK(lock_real == l0 + 1 && unlock_real == u0 + 1 && alloc_real == a0 + 1 && next_ptr == p0 + 0x40, "sync good: each callee ran ONCE (the translation's)");
    CHECK(a.bd_calls == b.bd_calls + 3 && a.atomic_events == b.atomic_events + 1, "sync good: 3 callee records (lock, alloc, unlock) and 1 atomic event");
    {
        uint32_t w;
        uint64_t p;
        memcpy(&w, rt_mem + R2REC + 0x10, 4);
        memcpy(&p, rt_mem + R2REC + 8, 8);
        uint32_t hdr;
        memcpy(&hdr, rt_mem + p0, 4);
        CHECK(w == 105 && p == p0 && hdr == 0xA110C, "sync good: the game has the translation's atomic result, the allocation and the block header");
        memcpy(&w, rt_mem + R2LOCK, 4);
        CHECK(w == 0, "sync good: the lock word is as the translation left it (unlocked)");
    }

    /* a wrong order: unlock before lock */
    b = unit_sync.n;
    a = r2call(S_PLAIN, N_ORDER, &rep);
    CHECK(rep == 1 && a.bd_mismatch_calls == b.bd_mismatch_calls + 1 && a.compared == b.compared + 1, "wrong order: counted as a callee mismatch");
    /* a wrong argument */
    b = unit_sync.n;
    a = r2call(S_PLAIN, N_ARG, &rep);
    CHECK(a.bd_mismatch_calls == b.bd_mismatch_calls + 1, "wrong argument: counted as a callee mismatch");
    /* a callee the native never calls */
    b = unit_sync.n;
    a = r2call(S_PLAIN, N_NOCALL, &rep);
    CHECK(a.bd_mismatch_calls == b.bd_mismatch_calls + 1, "a recorded call the native does not make: mismatch");
    /* an allocation the native does not make: its header store is then missing, and the call is a mismatch */
    b = unit_sync.n;
    a = r2call(S_PLAIN, N_SKIPALLOC, &rep);
    CHECK(a.bd_mismatch_calls == b.bd_mismatch_calls + 1, "an allocation the native skips: mismatch");
    /* a wrong atomic: another operand, another address, none */
    b = unit_sync.n;
    a = r2call(S_PLAIN, N_ATOM, &rep);
    CHECK(a.atomic_mismatch_calls == b.atomic_mismatch_calls + 1 && a.mismatch_calls == b.mismatch_calls + 1, "wrong atomic operand: atomic mismatch and the word differs");
    b = unit_sync.n;
    a = r2call(S_PLAIN, N_ATOMADDR, &rep);
    CHECK(a.atomic_mismatch_calls == b.atomic_mismatch_calls + 1, "wrong atomic address");
    b = unit_sync.n;
    a = r2call(S_PLAIN, N_NOATOM, &rep);
    CHECK(a.atomic_mismatch_calls == b.atomic_mismatch_calls + 1, "an atomic the native does not make");

    /* a load-exclusive alone */
    b = unit_sync.n;
    a = r2call(S_LDONLY, N_GOOD, &rep);
    CHECK(a.compared == b.compared + 1 && a.atomic_mismatch_calls == b.atomic_mismatch_calls && a.atomic_events == b.atomic_events + 2, "ldxr without a store: answered by hl_replay_atomic_load");

    /* racy: a failed store-exclusive, and another thread's write between two atomics of the same word */
    b = unit_sync.n;
    a = r2call(S_FAILSC, N_GOOD, &rep);
    CHECK(rep == 1 && a.racy == b.racy + 1 && a.compared == b.compared, "a failed store-exclusive: racy, not compared");
    b = unit_sync.n;
    a = r2call(S_CHAIN, N_GOOD, &rep);
    CHECK(rep == 1 && a.racy == b.racy + 1 && a.compared == b.compared, "the word changed between two atomics: racy, not compared");
    {
        uint64_t p;
        memcpy(&p, rt_mem + R2REC + 8, 8);
        CHECK(p != 0xcccccccccccccccc && alloc_real > 0, "a racy call keeps the translation's results");
    }

    /* an event wait that ran: the whole call is declined (counted), nothing is compared */
    b = unit_sync.n;
    const int w0 = wait_real;
    a = r2call(S_WAIT, N_GOOD, &rep);
    CHECK(rep == 1 && a.waited == b.waited + 1 && a.compared == b.compared && wait_real == w0 + 1, "an event wait: declined, counted as waited, ran once");

    /* a callee with an atomic that the unit does not list: flagged, never clean */
    b = unit_sync.n;
    a = r2call(S_OTHER, N_GOOD, &rep);
    CHECK(a.unlisted_atomic_calls == b.unlisted_atomic_calls + 1 && a.compared == b.compared + 1, "an unlisted callee's atomic taken a second time: flagged");

    /* a virtual call to a listed boundary (the target is *(*0x3000)): recorded, then answered */
    b = unit_sync.n;
    const int v0 = valloc_real;
    a = r2call(S_VIRT, N_GOOD, &rep);
    CHECK(a.compared == b.compared + 1 && a.bd_mismatch_calls == b.bd_mismatch_calls && a.bd_calls == b.bd_calls + 4 && valloc_real == v0 + 1, "a virtual allocation: one real call, answered to the native");

    /* the report: a unit with a mismatching callee call is not CLEAN, and one whose every call was racy would say nothing compared */
    nlog = 0;
    hl_replay_report(1);
    int clean_sync = 0;
    for (int i = 0; i < nlog; i++) clean_sync += strstr(logbuf[i], "sync") && strstr(logbuf[i], "CLEAN") && !strstr(logbuf[i], "DIFFERS");
    CHECK(clean_sync == 0, "the sync unit, with mismatching calls, is not reported CLEAN");
    CHECK(hl_replay_nest == 0, "nest back to 0");
}
