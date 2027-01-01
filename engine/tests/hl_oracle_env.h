// Copyright (C) 2026 Sacrappy

/* The environment of the ORACLE tests (tests/test_*_oracle.py): the REAL lifted text of game functions (copied at run time from the lift's work folder into
   a temporary header: nothing of the game stays in the repo) compiled against the real runtime header a64.h (the generated one, with a64_suyu.h and
   a64_fpx.h), over a guest window at A64_HOST_BASE whose pages and image bytes the test commits, with the replay's store log made up (as
   tests/hl_replay_proof_test.c does). A native unit's register-level body is then replayed against the lifted function by host/hl_replay.c: every written
   byte, the callee-saved registers, FPSR, the result registers. Built with -DHL_REPLAY_TEST -DA64_STORE_LOG -DA64_LIFT_ATOMIC_LOG, hl_replay.c as its own
   unit (with -include a64.h), a64_suyu.c from the lift. The test includes this header once, then the lifted text (hl_oracle_gen.h, which ends with a
   function oracle_register_all() filling the call table), then the unit's body. */
#ifndef HL_ORACLE_ENV_H
#define HL_ORACLE_ENV_H
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "a64.h"
#include "hl_replay.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

uint8_t *rt_mem = A64_MEM;
static int failed;

/* ---- the guest window: reserved at A64_HOST_BASE, committed by range, filled from the image segments the driver wrote ---- */
static void oracle_commit(uint64_t a, uint64_t n) {
    const uint64_t lo = a & ~0xfffull, hi = (a + n + 0xfff) & ~0xfffull;
    if (!VirtualAlloc(A64_MEM + lo, hi - lo, MEM_COMMIT, PAGE_READWRITE)) {
        fprintf(stderr, "oracle: cannot commit guest %llx+%llx (%lu)\n", (unsigned long long)a, (unsigned long long)n, GetLastError());
        exit(2);
    }
}
static void oracle_window(void) {
    if (!VirtualAlloc(A64_MEM, 0xa0000000ull, MEM_RESERVE, PAGE_READWRITE)) { fprintf(stderr, "oracle: cannot reserve the guest window\n"); exit(2); }
}
/* segments file: repeated {u64 address, u64 length, bytes} */
static void oracle_load(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "oracle: no segments file %s\n", path); exit(2); }
    uint64_t h[2];
    while (fread(h, 8, 2, f) == 2) {
        oracle_commit(h[0], h[1]);
        if (fread(A64_MEM + h[0], 1, h[1], f) != h[1]) { fprintf(stderr, "oracle: short segments file\n"); exit(2); }
    }
    fclose(f);
}

/* ---- the made-up store log (as tests/hl_replay_proof_test.c) ---- */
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
void a64_slog_call(uint64_t t) { (void)t; }
static int nlogs;
void hos_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if (nlogs++ < 40) { vprintf(fmt, ap); printf("\n"); }
    va_end(ap);
}
int64_t hos_now_ns(void) { return (int64_t)clock() * (1000000000LL / CLOCKS_PER_SEC); }
int hl_supported_build(void) { return 1; }
void hos_fpcr_follow(void) {}

/* ---- the lifted functions' call table (filled by oracle_register_all in the generated header) ---- */
#define ORACLE_MAX 512
static uint64_t oracle_at[ORACLE_MAX];
static A64Fn oracle_fn[ORACLE_MAX];
static int oracle_n;
static void oracle_register(uint64_t g, A64Fn f) { oracle_at[oracle_n] = g; oracle_fn[oracle_n++] = f; }
A64Fn hl_translated(uint64_t g) {
    for (int i = 0; i < oracle_n; i++) if (oracle_at[i] == g) return oracle_fn[i];
    return NULL;
}
/* (the runtime the lifted text links against: indirect calls by guest address through the table; a target the test did not register is a test error) */
A64Fn a64_lookup(uint64_t addr) { return hl_translated(addr); }
static void oracle_call(Ctx *c, uint64_t t) {
    A64Fn f = hl_translated(t);
    if (!f) { fprintf(stderr, "oracle: the lifted code calls %llx, which is not registered\n", (unsigned long long)t); exit(2); }
    f(c);
}
void a64_icall(Ctx *A64_NOESC c, uint64_t t) { oracle_call(c, t); }
void a64_icall_site(Ctx *A64_NOESC c, uint64_t t, uint64_t *site) { (void)site; oracle_call(c, t); }
void a64_ijump(Ctx *A64_NOESC c, uint64_t t) { oracle_call(c, t); }
void a64_ijump_site(Ctx *A64_NOESC c, uint64_t t, uint64_t *site) { (void)site; oracle_call(c, t); }
void a64_trap(Ctx *A64_NOESC c, uint64_t pc, uint32_t insn) {
    (void)c;
    fprintf(stderr, "oracle: the lifted code trapped at %llx (%08x)\n", (unsigned long long)pc, insn);
    exit(2);
}
void a64_poll(Ctx *A64_NOESC c) { (void)c; }
void a64_svc(Ctx *A64_NOESC c, uint32_t imm) { (void)c; (void)imm; fprintf(stderr, "oracle: svc\n"); exit(2); }
void a64_ret_mismatch(Ctx *A64_NOESC c, uint64_t pc) { (void)c; (void)pc; }

static uint64_t rs = 88172645463325252ull;
static uint64_t rnd64(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static uint32_t rnd(void) { return (uint32_t)(rnd64() >> 11); }
#endif
