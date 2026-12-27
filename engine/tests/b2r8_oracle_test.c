// Copyright (C) 2026 Sacrappy

/* RESCUE8: the register-level body of host/hl_b2r8_body.h (the native unit of the guest function 0x83647b20) replayed against the REAL lifted function
   (tests/test_b2r8_oracle.py builds this over a temporary copy of the lift and the dump's image: nothing of the game is kept in the repo).
   The world is made up: a pass object, its list, the frame record, the per-class pool, the thread records, with random contents; the two host functions the
   lifted text reaches (GetTlsValue, GetCurrentCoreNumber) are mocked. argv: segments file [mutant n]. */
#define HL_B2R8_MUTANTS 1
#include "hl_oracle_env.h"
#include "hl_oracle_gen.h"
#include "hl_b2r8_body.h"

int b8_mutant;

/* ---- the made-up host functions the lifted text calls ---- */
static uint64_t tls_value, core_value;
static uint32_t last_tls_key;
void f_851095f0(Ctx *A64_NOESC c) { last_tls_key = (uint32_t)c->x[0]; c->x[0] = tls_value; }
void f_85106270(Ctx *A64_NOESC c) { c->x[0] = core_value; }
uint64_t recomp_cntpct(GuestContext *A64_NOESC c) { (void)c; return 12345; }   /* (reached by the profiler helpers of rare paths) */
static void mock_vcall(Ctx *A64_NOESC c) { c->x[0] = c->x[0] ^ 0x55; }   /* the sub-object's non-default virtual: a side effect-free mock */

/* ---- the guest arena ---- */
#define ARENA 0x90000000ull
#define ARENA_SZ (8u << 20)
static uint64_t arena_top;
static uint64_t walloc(uint64_t n, uint64_t align) {
    arena_top = (arena_top + align - 1) & ~(align - 1);
    const uint64_t a = arena_top;
    arena_top += n;
    if (arena_top > ARENA + ARENA_SZ) { fprintf(stderr, "arena full\n"); exit(2); }
    return a;
}
static void wfill(uint64_t a, uint64_t n) { for (uint64_t i = 0; i < n; i += 8) { const uint64_t v = rnd64(); memcpy(GP(a + i), &v, n - i < 8 ? n - i : 8); } }
static void w16(uint64_t a, uint16_t v) { memcpy(GP(a), &v, 2); }
static void w32(uint64_t a, uint32_t v) { memcpy(GP(a), &v, 4); }
static void w64(uint64_t a, uint64_t v) { memcpy(GP(a), &v, 8); }

/* the replayed unit */
static int why_counts[B8W_KINDS], answered_by_native;
static int native(Ctx *c, void *user) {
    (void)user;
    int why = 0;
    const int d = b2r8_body(c, NULL, &why);
    if (d) answered_by_native++;
    else why_counts[why & 7]++;
    return d;
}
HL_REPLAY_UNIT(b8_unit, 0x83647b20ULL, "0x83647b20", native, NULL, HLR_X0, 0, 0, NULL)

/* one made-up world of layer 0 (an empty list): returns the entry Ctx */
static struct { int drawn, tls_zero, view_in, nondefault, nobj_nonzero; } cover;
static void world(Ctx *c, int objects, int drawn_one) {
    arena_top = ARENA;
    memset(c, 0, sizeof *c);
    const uint64_t P = walloc(0x200, 16), R = walloc(0x40, 16), L = walloc(0x1000, 16), OT = walloc(0x100, 16), LST = walloc(0x100, 16);
    wfill(P, 0x200); wfill(R, 0x40); wfill(L, 0x1000); wfill(OT, 0x100); wfill(LST, 0x100);
    const uint32_t nslots = rnd() % 7, view = rnd() % 10;
    const uint64_t slots = walloc(16 * 8, 16), objarr = walloc(8 * 16, 16);
    wfill(slots, 128);
    w64(R, L); w16(L, (uint16_t)view);
    w64(P + 0x38, OT); w64(P + 0x40, walloc(0x4000, 256)); w64(P + 0x48, LST); w64(P + 0x88, rnd64());
    const uint32_t nobj = objects || drawn_one ? 1 + rnd() % 6 : 0;
    for (uint32_t i = 0; i < nobj; i++) {   /* objects the guest skips (bit 6 of +0x86 clear), or, rarely, one it would draw: the body must decline that call */
        const uint64_t o = walloc(0x200, 16);
        wfill(o, 0x200);
        const int drawn = drawn_one && i == nobj / 2;
        w16(o + 0x86, (uint16_t)((rnd() & ~0x40u) | (drawn ? 0x40 : 0)));
        w64(objarr + 8ull * i, o);
        cover.drawn += drawn;
    }
    w64(LST + 0x10, objarr); w16(LST + 0x24, (uint16_t)nobj); w32(LST + 0x30, nslots); w64(LST + 0x38, slots);
    cover.nobj_nonzero += objects;
    cover.view_in += view < nslots;
    /* the sub-object at P+0x90: a vtable with the default (or not) virtual at +0x10 */
    const uint64_t vt = walloc(0x40, 16);
    wfill(vt, 0x40);
    const int nondef = !drawn_one && rnd() % 8 == 0;
    cover.nondefault += nondef;
    w64(P + 0x90, vt);
    w64(vt + 0x10, nondef ? 0x90300000ull : b8_r64(0x84cb5d20ull));
    /* the per-class pool and the thread records */
    const uint64_t pool_var = b8_r64(0x84cb5a10ull);
    if (pool_var < 0x80000000ull || pool_var > 0x86000000ull) { fprintf(stderr, "pool variable outside the image\n"); exit(2); }
    const uint64_t pool = walloc(0x18 * 16, 16) + 0x18 * 4;   /* (classes -4..11 are inside) */
    wfill(pool - 0x18 * 4, 0x18 * 16);
    w64(pool_var, pool);
    for (int k = -4; k < 12; k++) {
        const uint32_t pick = rnd() % 5;
        w64(pool + 0x18 * (uint64_t)(int64_t)k + 0x10, pick == 0 ? 0 : pick == 1 ? 0x1000 : pick == 2 ? 0x1040 : pick == 3 ? (rnd64() & 0xffffffffffull) : 0xffffffffffffff80ull);
    }
    /* the thread numbers a record: bound the sizes so that records stay inside the pool (the first 12 records hold the threads, indices 0..11) */
    for (int k = 0; k < 12; k++) {
        const uint64_t rec = pool + 0x18 * (uint64_t)k;
        const uint32_t m = rnd() % 4;
        w32(rec + 8, m == 0 ? 100 : rnd());
        w32(rec + 0x10, m == 1 ? 100 : rnd() % 1000);
        w32(rec + 0x18, rnd() % 1000);
        w32(rec + 0x1c, m == 2 ? 0xffffffffu : rnd() % 3000);
    }
    const uint64_t keyvar = b8_r64(0x84ca78d0ull);
    w32(keyvar, rnd());
    tls_value = rnd() % 4 == 0 ? 0 : 1 + rnd() % 9;
    cover.tls_zero += tls_value == 0;
    core_value = 1 + rnd() % 9;
    c->x[0] = P; c->x[1] = R; c->x[2] = rnd64(); c->x[3] = walloc(0x1000, 16); wfill(c->x[3], 0x1000);
    c->x[4] = rnd() % 4 ? (rnd() & 0xffff) : rnd64(); c->x[5] = (uint32_t)(int32_t)((int)(rnd() % 14) - 3);
    c->x[30] = 0x30303030; c->x[29] = 0x2929; c->x[31] = 0x10000000ull;
    for (int i = 19; i <= 28; i++) c->x[i] = rnd64();
    for (int i = 8; i <= 15; i++) { c->vreg[i][0] = rnd64(); c->vreg[i][1] = rnd64(); }
    c->fpcr = rnd() % 2 ? (1ull << 24) : 0;
    (void)OT;
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    int mut_n = 0;
    if (argc > 3 && !strcmp(argv[2], "mutant")) mut_n = atoi(argv[3]);
    b8_mutant = mut_n;
    
    oracle_window();
    
    oracle_load(argv[1]);
    
    oracle_register_all();
    oracle_register(0x851095f0ull, f_851095f0);
    oracle_register(0x85106270ull, f_85106270);
    oracle_register(0x90300000ull, mock_vcall);
    const uint64_t SP = 0x10000000ull;
    oracle_commit(SP - 0x20000, 0x22000);
    oracle_commit(ARENA, ARENA_SZ);
    hl_replay_enable(&b8_unit, 0);
    const int N = 60000;
    for (int trial = 0; trial < N; trial++) {
        Ctx c;
        world(&c, rnd() % 3 == 0, 0);
        hl_replay_gate(&b8_unit, &c);
    }
    /* a list with an object the guest WOULD draw: the translation cannot run on this made-up world, so the body is called directly: it must decline,
       store nothing and leave the registers alone */
    int drawn_declined = 0;
    for (int trial = 0; trial < 2000; trial++) {
        Ctx c;
        world(&c, 1, 1);
        static uint8_t snap[ARENA_SZ];
        memcpy(snap, GP(ARENA), ARENA_SZ);
        const Ctx before = c;
        int why = 0;
        const int d = b2r8_body(&c, NULL, &why);
        const int same = !memcmp(snap, GP(ARENA), ARENA_SZ) && !memcmp(&before, &c, sizeof c);
        if (d || why != B8W_OBJECTS || !same) { printf("FAIL: a drawn object was not declined cleanly (answered %d, why %d, untouched %d)\n", d, why, same); failed = 1; break; }
        drawn_declined++;
    }
    const HlReplayCounters n = b8_unit.n;
    printf("0x83647b20 layer 0: %lld calls, %lld compared, %lld declined (%lld with a trace), %lld mismatching, %lld outside stores, %lld register diffs, %lld fpsr diffs\n",
           (long long)n.calls, (long long)n.compared, (long long)n.declined, (long long)n.declined_dirty, (long long)n.mismatch_calls, (long long)n.outside_calls,
           (long long)n.reg_calls, (long long)n.fpsr_calls);
    printf("declined by the body: sub-object virtual %d, objects present %d, no callee %d; answered %d. drawn objects declined directly %d. coverage: lists with objects %d, non-default virtual %d, tls zero %d, view in the slots %d\n",
           why_counts[B8W_SUBOBJ], why_counts[B8W_OBJECTS], why_counts[B8W_NOCALLEE], answered_by_native, drawn_declined, cover.nobj_nonzero, cover.nondefault, cover.tls_zero, cover.view_in);
    const int dirty = n.mismatch_calls || n.outside_calls || n.reg_calls || n.fpsr_calls || n.declined_dirty;
    if (mut_n) {
        printf(dirty ? "OK (mutant %d): the replay found it\n" : "FAILED: mutant %d was not detected\n", mut_n);
        return dirty ? 0 : 1;
    }
    if (dirty || n.compared < (long long)N / 2) failed = 1;
    printf(failed ? "FAILED\n" : "OK: layer 0 is CLEAN against the lifted text\n");
    return failed;
}
