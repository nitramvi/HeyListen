// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, group g4b: one hot game function answered natively, in this file (its own switches and
   counters; the shared hl_math.c only calls hl_b2g4b_skin_pair_gate first in the gate it already has for the function). Notes:
   docs/native-engine/b2-g4b.md.

   Unit:
     skinpair  0x81cdefa0  the skinning step's pair kernel (hl/math/SkinPair.h): count entries, out[k] = ((x2[k] x x1[k]) x x0), 4x4 float
                           matrices of 64 bytes; a leaf (no callee)

   HL_B2G4B=skinpair   the unit native (a list, or "all"); HL_B2G4B_SKINPAIR=0|1 the one unit off / on
   HL_MATH=0           nothing native (hl_math.c's switch, read here too)
   Off by default. The write-log replay check of the generic module (hl_replay.c): HL_REPLAY=0x81cdefa0 (or all) in a check build; the one
   store goes through hl_replay_store. A call is declined (the translated function runs, nothing written, the Ctx untouched) for an FPCR with
   a bit but FZ set, a count of zero, an output overlapping an input otherwise than exactly, or a value outside the exact rules.
   Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2g4b.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)
#define FPSR_IXC 0x10ull

static int on;
static volatile LONG started;
static volatile LONG64 n_calls, n_answered, n_matrices, d_fpcr, d_overlap, d_value;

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

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    if (n_calls)
        hos_log("hl b2g4b: skinpair: calls %lld native %lld (%lld matrices) declined %lld (fpcr or count %lld, overlap %lld, value %lld)", (long long)n_calls,
                (long long)n_answered, (long long)n_matrices, (long long)(d_fpcr + d_overlap + d_value), (long long)d_fpcr, (long long)d_overlap,
                (long long)d_value);
}
static void report_at_exit(void) { report(1); }

/* ---- skinpair: 0x81cdefa0(x0 post matrix, x1 vector-row matrices, x2 scalar matrices, w3 count (bits 4 .. 19 the groups of 16, bits 0 .. 3 the
   rest), x4 output) ----
   Results: no register (a void function; the callers read the output matrices); memory: count x 64 bytes at x4. The guest saves and restores
   x29 and d8 .. d15 only: their low halves are as at entry and their upper halves are zero afterwards (an LDP of D registers); every other
   register it touches is caller-saved scratch (x8 .. x12, v0 .. v7, v16 .. v31). Its own frame (sp - 0x2b0 - 0x50 .. sp) is dead data below
   the entry stack pointer. A leaf: no callee. */
static int native_skinpair(Ctx *c, void *user) {
    (void)user;
    const uint32_t w3 = (uint32_t)c->x[3];
    const int32_t n = (int32_t)(((w3 >> 4) & 0xffff) * 16 + (w3 & 0xf));
    if ((c->fpcr & ~FPCR_FZ) || n <= 0) { InterlockedIncrement64(&d_fpcr); return 0; }
    const void *res = NULL;
    const int why = hl_b2g4b_skin_pair(n, GP(c->x[1]), GP(c->x[2]), GP(c->x[0]), GP(c->x[4]), (c->fpcr & FPCR_FZ) != 0, &res);
    if (why) { InterlockedIncrement64(why == 1 ? &d_overlap : &d_value); return 0; }
    /* committed: the guest's stores */
    hl_replay_store(c->x[4], res, (uint32_t)n * 64u);
    c->fpsr |= FPSR_IXC;
    for (int k = 8; k < 16; k++) c->vreg[k][1] = 0;
    InterlockedAdd64(&n_matrices, n);
    return 1;
}

/* the replay check (host/hl_replay.c, docs/native-engine/replay.md): HL_REPLAY=0x81cdefa0 in a check build. No result register (void). */
HL_REPLAY_UNIT(skinpair_replay, 0x81cdefa0ULL, "skinpair", native_skinpair, NULL, 0, 0, 0, NULL)

static A64Fn translated;
static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    translated = hl_translated(0x81cdefa0ULL);
    if (!hl_supported_build() || !translated) on = 0;
    hos_log("hl b2g4b: skinpair %s%s", on ? "native" : "off", hl_supported_build() ? "" : " (not the build the native engine's addresses are of)");
    atexit(report_at_exit);
    started = 1;
}

/* 0x81cdefa0 already has its gate in hl_math.c (HL_MATH_TIME's timer: one gate a function): that line calls hl_b2g4b_skin_pair_gate first, and
   hl_math.c's gates_extra() raises hl_gate_on_81cdefa0 when hl_b2g4b_on() says so. The hash is that file's own (valid: the gate exists today;
   the integrator re-takes it with the others from the one check build's lift). */
int hl_b2g4b_on(void) { return on || hl_replay_wanted(&skinpair_replay); }
int hl_b2g4b_skin_pair_gate(Ctx *c) {
    if (hl_replay_wanted(&skinpair_replay) && hl_replay_gate(&skinpair_replay, c)) return 1;
    if (!on) return 0;
    if (started != 1) start();
    if (!on) return 0;
    InterlockedIncrement64(&n_calls);
    const int done = native_skinpair(c, NULL);
    if (done) InterlockedIncrement64(&n_answered);
    report(0);
    return done;
}

__attribute__((constructor)) static void hl_b2g4b_switches(void) {
    const char *m = getenv("HL_MATH");
    const int mode = m && m[0] ? atoi(m) : 1;
    const char *chosen = getenv("HL_B2G4B");
    if (chosen && !chosen[0]) chosen = NULL;
    on = mode != 0 && chosen && listed(chosen, "skinpair");
    const char *o = getenv("HL_B2G4B_SKINPAIR");
    if (o && o[0]) on = atoi(o) != 0 && mode != 0;
}
