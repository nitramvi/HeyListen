// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, group g1d: the contact Jacobian set-up 0x81779980 answered natively (hl/c/hl_jac.h; the body is
   generated, see docs/native-engine/b2-g1.md). Declined (nothing written, the translated function runs): an FPCR with more than FZ, a
   point count outside 0..4, a value outside the exactness rules, the bounding-box helper path (deferred-list bit 4) and a contact modifier
   whose mask meets the pair's.

     HL_MATH=0            nothing native (hl_math.c's switch, read here too)
     HL_JAC=0|1           the unit off / on (default OFF until the replay check has passed)
     HL_JAC_LOG=1         counters every 10 s and at exit (also on whenever the unit is on)
   Replay (check builds, RX_STORE_LOG=1): HL_REPLAY=81779980 (docs/native-engine/replay.md). Result registers: none (void). */
#include "hl_host.h"
#include "hl/c/hl_jac.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPSR_IXC 0x10ull

extern volatile int hl_gate_on_81779980;
static int on, log_on, mode = 1;
static A64Fn t_self;
static volatile LONG started;
static volatile LONG64 n_calls, n_native, d_why[8], d_callout_bit4, d_callout_mod, d_point_count, n_ioc;
static volatile LONG64 g_why[16];

static void jac_store(void *u, uint64_t a, const uint8_t *p, uint32_t n) { (void)u; hl_replay_store(a, p, n); }

static int native_jac(Ctx *c) {
    hl_jac_in in;
    hl_jac_out out;
    in.mem = (uint8_t *)GP(0);
    in.x = c->x;
    in.sp = c->x[31];
    in.v = (const uint64_t(*)[2])c->vreg;
    in.fpcr = c->fpcr;
    in.store = jac_store;
    in.user = NULL;
    if (!hl_jac_run(&in, &out)) {
        InterlockedIncrement64(&d_why[out.why & 7]);
        if (out.why == HL_JAC_CALLOUT) InterlockedIncrement64(out.where == 0x8177ae24ULL ? &d_callout_mod : &d_callout_bit4);
        if (out.why == HL_JAC_STATE && out.where == 2) InterlockedIncrement64(&d_point_count);
        if (out.why == HL_JAC_VALUE) InterlockedIncrement64(&g_why[out.guard & 15]);
        return 0;
    }
    if (out.fpsr_or) { c->fpsr |= out.fpsr_or; InterlockedIncrement64(&n_ioc); }
    c->fpsr |= FPSR_IXC;
    for (int i = 8; i < 16; i++) memset((char *)c->vreg[i] + 8, 0, 8);   /* (the translation restores d8..d15: low halves, high zeroed) */
    return 1;
}
static int native_jac_cb(Ctx *c, void *user) { (void)user; return native_jac(c); }
HL_REPLAY_UNIT(jac_unit, 0x81779980ULL, "contact-jacobian", native_jac_cb, NULL, 0, 0, 0, NULL)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    if (!n_calls) return;
    hos_log("hl jac: calls %lld native %lld declined: state %lld (point count %lld) value %lld callout %lld (modifier %lld, bbox %lld) loop %lld store %lld; ioc %lld",
            (long long)n_calls, (long long)n_native, (long long)d_why[HL_JAC_STATE], (long long)d_point_count, (long long)d_why[HL_JAC_VALUE],
            (long long)d_why[HL_JAC_CALLOUT], (long long)d_callout_mod, (long long)d_callout_bit4, (long long)d_why[HL_JAC_LOOP], (long long)d_why[HL_JAC_STORE], (long long)n_ioc);
}
static void report_at_exit(void) { report(1); }

__attribute__((constructor)) static void hl_jac_switches(void) {
    const char *m = getenv("HL_MATH"), *a = getenv("HL_JAC"), *l = getenv("HL_JAC_LOG");
    mode = m && m[0] ? atoi(m) : 1;
    on = mode != 0 && a && atoi(a) == 1;
    log_on = l && atoi(l) == 1;
    hl_gate_on_81779980 = on || hl_replay_wanted(&jac_unit);
}

static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    t_self = hl_supported_build() ? hl_translated(0x81779980ULL) : 0;
    if (!t_self) on = 0;
    hl_gate_on_81779980 = on || hl_replay_wanted(&jac_unit);
    hos_log("hl jac: %s", hl_replay_wanted(&jac_unit) ? "replay check (host/hl_replay.c)" : on ? "native" : "off");
    if (log_on || on) atexit(report_at_exit);
    started = 1;
}

HL_GATE(81779980, "c2f4faafa6dc1e84/71b603da7bd66c30") { /* hash TO RETAKE from the integrator's check-build lift (placeholder) */
    if (started != 1) start();
    if (hl_replay_wanted(&jac_unit) && hl_replay_gate(&jac_unit, c)) return 1;
    if (!on) return 0;
    InterlockedIncrement64(&n_calls);
    const int done = native_jac(c);
    if (done) InterlockedIncrement64(&n_native);
    if (log_on) report(0);
    return done;
}
