// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, rescue4: native units for the hottest CALLEES of the two costliest translated functions, the culling
   function 0x8009bb80 (HOT40 rank 1) and the pose evaluator 0x801d99a0 (rank 8). Neither of those two can be gated whole (both are hot-locals
   functions: a gate or a probe hook loses their locals), so what is answered here is the callees, ranked by the samples under each parent
   (docs/native-engine/b2-rescue4.md). One unit each, in this file (own switches and counters; the shared hl_math.c stays as it is).

   Units:
     planebox  0x80029240  the "box against a plane set" overlap test (hl/math/PlaneBox.h), a pure leaf: no stores, no callee

   HL_B2R4=<units | all>   the units named native (OFF by default, as the other units of the batch: ON only after the check build's replay is clean and the unit
                           is measured cheaper than the translation)
   HL_B2R4_PLANEBOX=0|1    the one unit off / on
   HL_MATH=0               nothing native (hl_math.c's switch, read here too)
   The gates' hashes are placeholders (TO RETAKE from the integrator's one check build: python -I nx2/hl_gates.py <gen> --hash 80029240; until then
   the lift leaves the function alone and the unit is inert). The write-log replay check of the generic module (hl_replay.c):
   HL_REPLAY=0x80029240 (or all) in a check build.
   A call is declined (the translated function runs, nothing written, the Ctx untouched) for an FPCR with a bit but FZ set, a value outside the exact
   rules or a shape no real volume has. Counters (per thread, summed at a thread's first call and every 4096 calls) every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2r4.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)
#define FPSR_IXC 0x10ull

enum { PLANEBOX, B2R4_UNITS };
enum { D_FPCR, D_VALUE, D_SHAPE, D_KINDS };

typedef struct { int64_t calls, answered, decl[D_KINDS], extra; } B2Count;

typedef struct {
    const char *name, *env;
    uint64_t guest;
    int on;
    volatile LONG64 calls, answered, decl[D_KINDS], extra;
} B2Unit;

static B2Unit units[B2R4_UNITS] = {
    [PLANEBOX] = {.name = "planebox", .env = "HL_B2R4_PLANEBOX", .guest = 0x80029240ULL},
};
static volatile LONG started;
static _Thread_local B2Count tl[B2R4_UNITS];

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

/* the thread's counters into the unit's (every 4096 calls, so that the hot path touches no shared line) */
static void flush(int i) {
    B2Unit *u = &units[i];
    B2Count *t = &tl[i];
    InterlockedAdd64(&u->calls, t->calls);
    InterlockedAdd64(&u->answered, t->answered);
    for (int k = 0; k < D_KINDS; k++) InterlockedAdd64(&u->decl[k], t->decl[k]);
    InterlockedAdd64(&u->extra, t->extra);
    memset(t, 0, sizeof *t);
    report(0);
}

/* ---- planebox: 0x80029240(x0 volume, x1 box) -> w0 1 (the box may meet the volume) / 0 (it cannot) ----
   A leaf with no frame and no store: only caller-saved registers change (x0, x8-x10, v0-v3, the condition flags); the native sets x0 and, when
   the guest's adds or multiplies rounded, FPSR.IXC. */
static int native_planebox(Ctx *c) {
    if (c->fpcr & ~FPCR_FZ) { tl[PLANEBOX].decl[D_FPCR]++; return 0; }
    hl_b2r4_planebox_out out;
    const int why = hl_b2r4_planebox(GP(0), c->x[0], c->x[1], &out);
    if (why) { tl[PLANEBOX].decl[why == 1 ? D_VALUE : D_SHAPE]++; return 0; }
    tl[PLANEBOX].extra += out.planes;
    c->x[0] = out.result;
    if (out.inexact) c->fpsr |= FPSR_IXC;
    return 1;
}
static int planebox_replayed(Ctx *c, void *user) { (void)user; return native_planebox(c); }

/* the replay check (host/hl_replay.c, docs/native-engine/replay.md): HL_REPLAY=0x80029240 in a check build; the result register is x0 */
HL_REPLAY_UNIT(planebox_replay, 0x80029240ULL, "planebox", planebox_replayed, NULL, HLR_X0, 0, 0, NULL)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    for (int i = 0; i < B2R4_UNITS; i++) {
        const B2Unit *u = &units[i];
        if (u->calls)
            hos_log("hl b2r4: %s: calls %lld native %lld declined %lld (fpcr %lld, value %lld, shape %lld); planes tested %lld", u->name, (long long)u->calls,
                    (long long)u->answered, (long long)(u->decl[D_FPCR] + u->decl[D_VALUE] + u->decl[D_SHAPE]), (long long)u->decl[D_FPCR],
                    (long long)u->decl[D_VALUE], (long long)u->decl[D_SHAPE], (long long)u->extra);
    }
}

static int mode = 1;
static const char *chosen;
extern volatile int hl_gate_on_80029240;
__attribute__((constructor)) static void hl_b2r4_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    chosen = getenv("HL_B2R4");
    if (chosen && (!chosen[0] || !strcmp(chosen, "0"))) chosen = NULL;
    for (int i = 0; i < B2R4_UNITS; i++) {
        B2Unit *u = &units[i];
        u->on = mode != 0 && chosen && listed(chosen, u->name);
        const char *o = getenv(u->env);
        if (o && o[0]) u->on = atoi(o) != 0 && mode != 0;
    }
    hl_gate_on_80029240 = units[PLANEBOX].on || hl_replay_wanted(&planebox_replay);
}

static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    const int supported = hl_supported_build();
    char line[256];
    int n = snprintf(line, sizeof line, "hl b2r4:");
    for (int i = 0; i < B2R4_UNITS; i++) {
        B2Unit *u = &units[i];
        if (!supported || !hl_translated(u->guest)) u->on = 0;
        if (i == PLANEBOX) hl_gate_on_80029240 = u->on || hl_replay_wanted(&planebox_replay);
        n += snprintf(line + n, sizeof line - n, " %s %s;", u->name, u->on ? "native" : "off");
    }
    if (!supported) snprintf(line + n, sizeof line - n, " (not the build the native engine's addresses are of)");
    hos_log("%s", line);
    atexit(report_at_exit);
    started = 1;
}

static int gate(int i, int (*fn)(Ctx *), Ctx *c) {
    if (__builtin_expect(started != 1, 0)) { start(); }
    if (!units[i].on) return 0;
    B2Count *t = &tl[i];
    t->calls++;
    const int done = fn(c);
    t->answered += done;
    if (__builtin_expect((t->calls & 4095) == 0 || t->calls == 1, 0)) flush(i);
    return done;
}

/* 0x80029240: no gate of its own in any other file (a placeholder hash, TO RETAKE: the lift leaves the function alone until it is the lift's) */
HL_GATE(80029240, "d5406b5472f5d9f5/c326c3abc0d0de33") {
    if (hl_replay_wanted(&planebox_replay) && hl_replay_gate(&planebox_replay, c)) return 1;
    return gate(PLANEBOX, native_planebox, c);
}
