// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, group g1b: the cloth integrate operator's general routine 0x8003dac0(x0 the wave object,
   x1 the 3x4 transform, x2 the position accessor, x3 the velocity accessor, s0 the step) as a native unit, beside hl_integrate.c (which
   calls it once a step). The kernel is hl/physics/IntegrateGen.h (own code, our words in its header); this file is the gate, the host
   callbacks (the libm sine and the atan2 stay the game's: the sine through the exact native kernel of hl_math, the atan2 translated),
   the counters and the replay check. Notes: docs/native-engine/b2-g1.md.

   HL_DAC0=1       native (default off until the integrator's replay is clean; HL_MATH=0 turns it off too)
   HL_REPLAY=0x8003dac0 (a CHECK build: RX_STORE_LOG=1) the write-log replay of host/hl_replay.c on every call (docs/native-engine/replay.md).
                   Name it alone: under a replay of the integrate operator every gate answers 0 (the nested rule).
   A call is declined (the translated function runs; nothing written, the Ctx untouched) for an FPCR with a bit but FZ, a value outside the
   exact rules, a virtual call the kernel does not make, accessors that are not the loop's fast ones, aliased buffers, or a path it does not
   hold (the owner-object frame variant, flag bit 4). Counters per reason every 10 s and at exit. The gate's lifted-text hash is the one
   hl_math.c already carries for this address (that gate keeps the timer second): nothing to retake for this file. */
#include "hl_host.h"
#include "hl/c/hl_dac0.h"
#include "hl/c/hl_math.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)
#define FPSR_IXC 0x10ull
#define SINF_TAB 0x85c7f930ULL        /* (the guest libm's sine table, as hl_math.c's sine unit reads it) */
#define SINF_GOT 0x84cdf070ULL        /* (the main module's slot behind the stub 0x83c61d50) */
#define SINF_GUEST 0x85751760ULL

static int on;
static A64Fn t_atan2;
static volatile LONG started;

static volatile LONG64 n_calls, n_answered, n_particles, d_fpcr, d_got, d_sin, d_why[HL_DAC0_WHY_COUNT];
static volatile LONG64 last_report;
static void report(int force);
static void report_at_exit(void) { report(1); }

/* the sine the guest calls through its stub: the exact native kernel (physics-loops.md 38); a tiny or huge argument it does not hold declines the call */
static int cb_sinf(void *u, float x, float *out) {
    (void)u;
    float r = 0;
    int inexact = 0;
    const int k = hl_math_sinf(GP(SINF_TAB), x, &r, &inexact);
    if (k == 1) { *out = r; return 1; }
    if (k == 2) { *out = x; return 1; }   /* (sin y = y: the guest returns its argument) */
    InterlockedIncrement64(&d_sin);
    return 0;
}

typedef struct { Ctx *c; uint64_t sp1; } Call;
/* the atan2 stays translated: called on the guest's own context below the entry stack pointer (dead stack) */
static int cb_atan2(void *u, float s0, float s1, float s2, float *out) {
    Call *k = (Call *)u;
    if (!t_atan2) return 0;
    Ctx *c = k->c;
    const Ctx keep = *c;
    uint32_t b0, b1, b2;
    memcpy(&b0, &s0, 4); memcpy(&b1, &s1, 4); memcpy(&b2, &s2, 4);
    memset(c->vreg[0], 0, 16); memset(c->vreg[1], 0, 16); memset(c->vreg[2], 0, 16);
    memcpy(c->vreg[0], &b0, 4); memcpy(c->vreg[1], &b1, 4); memcpy(c->vreg[2], &b2, 4);
    c->x[31] = k->sp1;
    t_atan2(c);
    memcpy(out, c->vreg[0], 4);
    const uint64_t fps = c->fpsr;
    *c = keep;
    c->fpsr = fps;
    return 1;
}
static void cb_store(void *u, uint64_t a, const void *p, uint32_t n) { (void)u; hl_replay_store(a, p, n); }

static void zero_upper_d8_d15(Ctx *c) {
    for (int i = 8; i < 16; i++) memset((char *)c->vreg[i] + 8, 0, 8);
}

/* the native call: 1 answered, 0 declined (nothing written, c untouched but for flags a translated callee raised, which a decline puts back) */
static int native(Ctx *c, void *user) {
    (void)user;
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&d_fpcr); return 0; }
    if (G64(SINF_GOT) != SINF_GUEST) { InterlockedIncrement64(&d_got); return 0; }   /* (the stub must lead to the sine the kernel stands for) */
    const uint64_t fpsr0 = c->fpsr;
    Call call = {c, c->x[31] - 0x140};
    hl_dac0_args a;
    memset(&a, 0, sizeof a);
    a.mem = (uint8_t *)GP(0);
    a.obj = c->x[0];
    a.mat = c->x[1];
    a.p4 = c->x[2];
    a.p5 = c->x[3];
    memcpy(&a.dt, c->vreg[0], 4);
    a.fz = (c->fpcr & FPCR_FZ) != 0;
    a.scratch = c->x[31] - 0x180;
    a.user = &call;
    a.sinf_ = cb_sinf;
    a.atan2_ = cb_atan2;
    a.frames_ = NULL;   /* (the bit-4 frame builder is not called: that path declines) */
    a.store = cb_store;
    /* cb_sinf and the kernel take their user pointer as Call* only for atan2: the sine ignores it */
    const int why = hl_dac0_run(&a);
    if (why) {
        c->fpsr = fpsr0;
        InterlockedIncrement64(&d_why[why]);
        return 0;
    }
    InterlockedIncrement64(&n_answered);
    InterlockedAdd64(&n_particles, (LONG64)(int32_t)G32(c->x[0] + 0xb8));
    c->fpsr |= FPSR_IXC;
    zero_upper_d8_d15(c);   /* (the guest restores d8..d15 with LDP D: the upper halves come back zero) */
    return 1;
}

/* ---- the replay check (host/hl_replay.c): the function returns nothing; x0..x3 and s0 are the inputs ---- */
static void replay_describe(const Ctx *c0, char *buf, size_t n, void *user) {
    (void)user;
    uint32_t dtb;
    memcpy(&dtb, c0->vreg[0], 4);
    const uint64_t o = c0->x[0];
    snprintf(buf, n, "dt %08x n %d flags %#x owner %#llx", dtb, (int)G32(o + 0xb8), (unsigned)*(uint8_t *)GP(o + 0xbc), (unsigned long long)G64(o + 8));
}
HL_REPLAY_UNIT(replay_unit, 0x8003dac0ULL, "dac0", native, NULL, 0, 0, 0, replay_describe)

static void report(int force) {
    const int64_t now = hos_now_ns(), was = last_report;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last_report, now, was) != was)) return;
    if (!n_calls) return;
    char why[200];
    int w = 0;
    for (int i = 1; i < HL_DAC0_WHY_COUNT && w < (int)sizeof why - 24; i++)
        if (d_why[i]) w += snprintf(why + w, sizeof why - (size_t)w, " %s %lld", hl_dac0_why_name(i), (long long)d_why[i]);
    why[w] = 0;
    hos_log("hl dac0: calls %lld answered %lld (particles %lld) declined: fpcr %lld got %lld sin %lld%s", (long long)n_calls, (long long)n_answered,
            (long long)n_particles, (long long)d_fpcr, (long long)d_got, (long long)d_sin, why);
}

static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    t_atan2 = hl_translated(0x83c61d20ULL);
    if (!hl_supported_build()) on = 0;
    hos_log("hl dac0: %s", hl_replay_wanted(&replay_unit) ? "replay check (host/hl_replay.c)" : on ? "native" : "off");
    if (on) atexit(report_at_exit);
    started = 1;
}

__attribute__((constructor)) static void hl_dac0_switches(void) {
    const char *a = getenv("HL_DAC0"), *m = getenv("HL_MATH");
    const int mode = m && m[0] ? atoi(m) : 1;
    on = a && atoi(a) == 1 && mode != 0;
}

int hl_dac0_on(void) { return on || hl_replay_wanted(&replay_unit); }

/* the gate of 0x8003dac0 (hl_math.c's HL_GATE calls it first, its timer second): 1 when answered */
int hl_dac0_gate(Ctx *c) {
    if (!(on || hl_replay_wanted(&replay_unit))) return 0;
    if (started != 1) start();
    if (!(on || hl_replay_wanted(&replay_unit))) return 0;
    InterlockedIncrement64(&n_calls);
    if (hl_replay_wanted(&replay_unit) && hl_replay_gate(&replay_unit, c)) { report(0); return 1; }
    if (!on) return 0;   /* (the replay alone: a call it did not take runs translated) */
    const int done = native(c, NULL);
    report(0);
    return done;
}
