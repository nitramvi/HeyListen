// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, group g3c: the cloth collider frame setup 0x80162aa0 (x0 the operator's collider set, x1 the
   post transform, x2 a log context; returns 1, or 0 on a bad value) answered natively, checked by the generic write-log replay
   (host/hl_replay.c, check builds: RX_STORE_LOG=1). The reading of the guest and the paths taken or declined: docs/native-engine/b2-g3c.md;
   the kernel: engine/native/src/math/ColliderFrame.cpp.

   The call is declined, before a byte is written, for a set flag or a record flag that selects a path with a virtual call or a callee
   of the translation (0x8002b0a0, 0x803c76b0, 0x8016ae60, 0x839f93e0, the sin / cos helper), a blend weight other than 1.0, an owner class
   with other accessors than the default, a value outside the exact float rules, and the guest's own failure exits (the translation then
   runs, logs and returns 0).

     HL_MATH=0              nothing native (hl_math.c's switch, read here too)
     HL_B2G3C_COLLIDER=0|1  the unit off / on (default OFF until the replay check has passed)
                            (the replay check itself needs no switch of the unit: HL_REPLAY=80162aa0)
     HL_B2G3C_LOG=1         counters every 10 s and at exit (also on whenever the unit is on)
   Replay (check builds): HL_REPLAY=80162aa0; the native's stores go through hl_replay_store(); inner gates answer 0 meanwhile. */
#include "hl_host.h"
#include "hl/c/hl_b2g3c.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)
#define FPSR_IXC 0x10ull
#define STORE_CAP 4096

enum { W_MODE = 1, W_VIRTUAL, W_BLEND, W_VALUE, W_FAIL, W_CALL, W_ALIAS, W_N };

static int on, mode_on = 1, log_on;
static volatile LONG started;
static volatile LONG64 n_calls, n_native, n_noop, n_colliders, n_items, n_stores, d_fpcr, d_why[W_N];
static _Thread_local hl_b2g3c_store tl_buf[STORE_CAP];

static void report(int force);
static void report_at_exit(void) { report(1); }

static const uint8_t *env_at(void *u, uint64_t a) { (void)u; return (const uint8_t *)GP(a); }

/* the native call: 0 declined (nothing written, c untouched), 1 answered */
static int native(Ctx *c) {
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&d_fpcr); return 0; }
    hl_b2g3c_env env = {.at = env_at, .user = NULL, .getter_slot = 0x84ca30b0ULL, .setter_slot = 0x84ca30a8ULL, .zero_vec = 0x83f04f90ULL};
    uint32_t n = 0;
    uint64_t colliders = 0, items = 0;
    int ran = 0;
    const int why = hl_b2g3c_collider(&env, c->x[0], c->x[1], tl_buf, STORE_CAP, &n, &colliders, &items, &ran);
    if (why) {
        InterlockedIncrement64(&d_why[why < W_N ? why : W_VALUE]);
        return 0;
    }
    for (uint32_t i = 0; i < n; i++) hl_replay_store(tl_buf[i].addr, tl_buf[i].data, tl_buf[i].n);
    c->x[0] = 1;
    if (!ran) {
        InterlockedIncrement64(&n_noop);   /* the guest returned before its prologue: nothing else changes */
        return 1;
    }
    /* the epilogue's ldp of d8..d15 leaves the upper halves zero */
    for (int i = 8; i < 16; i++) memset((char *)c->vreg[i] + 8, 0, 8);
    if (items) c->fpsr |= FPSR_IXC;
    InterlockedAdd64(&n_colliders, (LONG64)colliders);
    InterlockedAdd64(&n_items, (LONG64)items);
    InterlockedAdd64(&n_stores, n);
    return 1;
}

static int replay_native(Ctx *c, void *user) { (void)user; return native(c); }
HL_REPLAY_UNIT(replay_unit, 0x80162aa0ULL, "collider frames", replay_native, NULL, HLR_X0, 0, 0, NULL)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    if (!n_calls) return;
    hos_log("hl b2g3c: collider frames: calls %lld native %lld (set empty %lld) colliders %lld items %lld stores %lld; declined: fpcr %lld, mode %lld, "
            "accessor %lld, blend %lld, value %lld, guest fail %lld, helper call %lld, alias %lld",
            (long long)n_calls, (long long)n_native, (long long)n_noop, (long long)n_colliders, (long long)n_items, (long long)n_stores, (long long)d_fpcr,
            (long long)d_why[W_MODE], (long long)d_why[W_VIRTUAL], (long long)d_why[W_BLEND], (long long)d_why[W_VALUE], (long long)d_why[W_FAIL],
            (long long)d_why[W_CALL], (long long)d_why[W_ALIAS]);
}

__attribute__((constructor)) static void hl_b2g3c_switches(void) {
    const char *m = getenv("HL_MATH"), *o = getenv("HL_B2G3C_COLLIDER"), *l = getenv("HL_B2G3C_LOG");
    mode_on = m && m[0] ? atoi(m) : 1;
    on = mode_on != 0 && o && atoi(o) == 1;
    log_on = l && atoi(l) == 1;
}

static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    if (!hl_supported_build()) on = 0;
    hos_log("hl b2g3c: collider frames %s%s", hl_replay_wanted(&replay_unit) ? "replay check (host/hl_replay.c)" : on ? "native" : "off",
            hl_supported_build() ? "" : " (not the build the native engine's addresses are of)");
    if (log_on || on) atexit(report_at_exit);
    started = 1;
}

int hl_b2g3c_on(void) { return on || hl_replay_wanted(&replay_unit); }

/* the gate of 0x80162aa0 (hl_math.c's HL_GATE calls it first): 1 when answered */
int hl_b2g3c_gate(Ctx *c) {
    if (!(on || hl_replay_wanted(&replay_unit))) return 0;
    if (started != 1) start();
    InterlockedIncrement64(&n_calls);
    if (hl_replay_wanted(&replay_unit) && hl_replay_gate(&replay_unit, c)) {   /* the check: c holds the translation's results */
        InterlockedIncrement64(&n_native);
        report(0);
        return 1;
    }
    if (!on) return 0;
    const int done = native(c);
    if (done) InterlockedIncrement64(&n_native);
    if (log_on || on) report(0);
    return done;
}
