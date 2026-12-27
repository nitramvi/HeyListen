// Copyright (C) 2026 Sacrappy

/* Game-free harness for the rescue-3 units (host/hl_r3_*.c): a made-up register file and guest memory, the store log and the atomic
   events as the check build has them, the lifted function's helpers, a table of fake translated callees, and the engine's macros.
   Include once in a test file (it defines the globals), BEFORE the lifted text (hl_r3_gen.h, copied from the lift's work folder at run
   time by tests/test_b2r3.py: nothing of the game stays in the repo) and the unit's .c. Built with
   -DHL_REPLAY_TEST -DA64_STORE_LOG -DA64_LIFT_ATOMIC_LOG. */
#include "hl_replay.h"
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

uint8_t *rt_mem;
static int failed;
typedef struct { uint64_t a, old, nw; uint32_t n; } sl_ent;
_Thread_local uint32_t a64_slog_on;
static sl_ent slog[1 << 16];
static uint32_t sl_n, sl_over;
void a64_slog_rec(uint64_t a, uint32_t n, uint64_t v) {
    if (sl_n >= (1 << 16)) { sl_over++; return; }
    sl_ent *e = &slog[sl_n++];
    e->a = a; e->n = n; e->old = 0; e->nw = n == 8 ? v : v & ((1ull << (8 * n)) - 1);
    memcpy(&e->old, GP(a), n);
}
void a64_slog_rec2(uint64_t a, uint32_t n, uint64_t old, uint64_t nw) {
    if (sl_n >= (1 << 16)) { sl_over++; return; }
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

/* the table of translated functions (the lifted ones and the made-up callees): guest address -> function */
#define MAXFN 64
static A64Fn table[MAXFN];
static uint64_t table_at[MAXFN];
static int ntable;
static void reg_fn(uint64_t g, A64Fn f) { table[ntable] = f; table_at[ntable++] = g; }
A64Fn hl_translated(uint64_t g) {
    for (int i = 0; i < ntable; i++) if (table_at[i] == g) return table[i];
    return NULL;
}
#define a64_lookup hl_translated
static void a64_icall(Ctx *c, uint64_t t) {
    A64Fn f = hl_translated(t);
    if (!f) { printf("FAILED: a call to the unknown function 0x%llx\n", (unsigned long long)t); exit(2); }
    f(c);
}
static void a64_ijump(Ctx *c, uint64_t t) { a64_icall(c, t); }
int a64_slog_icall(Ctx *c, uint64_t t);

/* the lifted chunk's header, as far as these functions need it */
#define A64_NOESC
#define A64_MEM rt_mem
#define A64_PTR(a) ((uint8_t *)GP(a))
#define A64_MARK(a, n) ((void)(a), (void)(n))
#define A64_POLL(c) ((void)0)
#define g_module_base ((uint64_t)0)
#define A64_ICALL(c, t) do { const uint64_t a64_ict_ = (t); if (a64_slog_on && a64_slog_icall(c, a64_ict_)) break; a64_icall(c, a64_ict_); } while (0)
#define A64_IJUMP(c, t) A64_ICALL(c, t)
static uint64_t recomp_load8(Ctx *c, uint64_t a) { (void)c; return *(uint8_t *)GP(a); }
static uint64_t recomp_load16(Ctx *c, uint64_t a) { uint16_t v; (void)c; memcpy(&v, GP(a), 2); return v; }
static uint64_t recomp_load32(Ctx *c, uint64_t a) { uint32_t v; (void)c; memcpy(&v, GP(a), 4); return v; }
static uint64_t recomp_load64(Ctx *c, uint64_t a) { uint64_t v; (void)c; memcpy(&v, GP(a), 8); return v; }
static void tstore(uint64_t a, const void *p, uint32_t n) {   /* a translated store: logged, then written */
    if (a64_slog_on) { uint64_t v = 0; memcpy(&v, p, n); a64_slog_rec(a, n, v); }
    memcpy(GP(a), p, n);
}
static void recomp_store8(Ctx *c, uint64_t a, uint64_t v) { (void)c; tstore(a, &v, 1); }
static void recomp_store16(Ctx *c, uint64_t a, uint64_t v) { (void)c; tstore(a, &v, 2); }
static void recomp_store32(Ctx *c, uint64_t a, uint64_t v) { (void)c; tstore(a, &v, 4); }
static void recomp_store64(Ctx *c, uint64_t a, uint64_t v) { (void)c; tstore(a, &v, 8); }
#define recomp_store8_sp recomp_store8
#define recomp_store16_sp recomp_store16
#define recomp_store32_sp recomp_store32
#define recomp_store64_sp recomp_store64
static void recomp_stp32_sp(Ctx *c, uint64_t a, uint64_t v0, uint64_t v1) { recomp_store32(c, a, v0); recomp_store32(c, a + 4, v1); }
static void recomp_stp64_sp(Ctx *c, uint64_t a, uint64_t v0, uint64_t v1) { recomp_store64(c, a, v0); recomp_store64(c, a + 8, v1); }
#define recomp_stp32 recomp_stp32_sp
#define recomp_stp64 recomp_stp64_sp
static void recomp_ldp32(Ctx *c, uint64_t a, uint64_t *lo, uint64_t *hi) { *lo = recomp_load32(c, a); *hi = recomp_load32(c, a + 4); }
static void recomp_ldp64(Ctx *c, uint64_t a, uint64_t *lo, uint64_t *hi) { *lo = recomp_load64(c, a); *hi = recomp_load64(c, a + 8); }
#include "hl_alog.h"   /* the check build's override of the lifted atomic builtins (from nx2/rtgen.py, written by the driver) */

/* the engine's macros, made up */
#define HL_GATE(addr, hash) volatile int hl_gate_on_##addr; int hl_gate_##addr(Ctx *c)
#define HL_CHECK_GATE HL_GATE
#define G32(a) (*(uint32_t *)GP(a))
#define G64(a) (*(uint64_t *)GP(a))
#define GUEST_TEST_SIZE 0x200000ULL
static int hl_game_ok(uint64_t a, uint64_t n) {   /* the made-up guest: the first MB, and main-image addresses (folded into the second) */
    if (!n || a + n < a) return 0;
    if (a < 0x100000ULL) return a + n <= 0x100000ULL;
    return a >= 0x80000000ULL && a < 0x86000000ULL && (a & 0xfffffULL) + n <= 0x100000ULL;
}

static uint64_t rs = 88172645463325252ull;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 11); }
static void w32(uint64_t a, uint32_t v) { memcpy(GP(a), &v, 4); }
static void w64(uint64_t a, uint64_t v) { memcpy(GP(a), &v, 8); }
static void report_counters(const char *name, const HlReplayCounters *n) {
    printf("%s: %lld calls, %lld compared, %lld declined, %lld mismatching, %lld outside, %lld reg, %lld fpsr, %lld atomic mismatches, %lld callee mismatches, %lld racy, %lld unlisted atomics\n",
           name, (long long)n->calls, (long long)n->compared, (long long)n->declined, (long long)n->mismatch_calls, (long long)n->outside_calls, (long long)n->reg_calls,
           (long long)n->fpsr_calls, (long long)n->atomic_mismatch_calls, (long long)n->bd_mismatch_calls, (long long)n->racy, (long long)n->unlisted_atomic_calls);
}
static int counters_clean(const HlReplayCounters *n) {
    return !(n->mismatch_calls || n->outside_calls || n->reg_calls || n->fpsr_calls || n->atomic_mismatch_calls || n->bd_mismatch_calls || n->racy || n->unlisted_atomic_calls);
}
