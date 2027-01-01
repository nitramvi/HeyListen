// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, group g2: the node tick 0x800e98c0(node, rec), a recursive walk of the game's state graph
   with an embedded byte-code interpreter, as a native unit (hl/logic/NodeTick.h, native/src/logic/NodeTick.cpp). Notes, the table of what
   it reads and writes, and why the three other functions of the group are not native: docs/native-engine/b2-g2.md.

   Only the function's own body is native: every callee (the virtual functions of the node, the observer, the profiler call, the
   byte-code helpers, the node's children too when a virtual function walks them) is the translated code, called through the runtime
   with the guest's registers and stack (env_call). The recursion into the node's children is native (no gate between levels).

     HL_NODETICK=1        native (default off until the replay is clean; HL_MATH=0 turns it off too)
     HL_REPLAY=0x800e98c0 (a CHECK build: RX_STORE_LOG=1) the generic replay of host/hl_replay.c on every call (the nested rule: the callees run
                          translated, and a call that comes while a replay runs is not gated)
     HL_NODETICK_SAMPLE=n every n-th call runs translated and timed (matched ticks a call in one run); HL_MATH_TIME=1 times the native calls
   Counters every 10 s and at exit: calls, nodes walked, nodes with a byte-code program, instructions run, calls back into the translation. */
#include "hl_host.h"
#include "hl/c/hl_nodetick.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)

static int on, time_on, sample_n;
static volatile LONG started;
static _Thread_local int bypass;
static A64Fn t_self;
static volatile LONG64 n_calls, n_native, d_fpcr, d_nofn, c_nodes, c_vm_nodes, c_vm_ops, c_back, c_helpers;
static volatile LONG64 t_n[2], t_ticks[2];
static volatile LONG64 last_report;
static void report(int force);
static void report_at_exit(void) { report(1); }

typedef struct { Ctx *c; int missing; } Host;

/* a callee through the runtime: the registers as the guest passes them, the stack where the node's frame ends; the callee-saved
   registers and the stack come back as they were, x0 is handed back, the FPSR flags the callee raised are kept */
static uint64_t env_call(void *user, uint64_t fn, uint64_t sp, const uint64_t *a, unsigned n) {
    Host *h = (Host *)user;
    Ctx *c = h->c;
    A64Fn f = a64_lookup(fn);
    if (!f) { h->missing++; return 0; }
    const Ctx keep = *c;
    c->x[31] = sp;
    for (unsigned i = 0; i < n && i < 4; i++) c->x[i] = a[i];
    f(c);
    const uint64_t r = c->x[0], fps = c->fpsr;
    *c = keep;
    c->fpsr = fps;
    return r;
}
static void env_store(void *user, uint64_t a, const void *p, unsigned n) { (void)user; hl_replay_store(a, p, n); }

/* the native call: 0 declined (nothing written, c untouched), 1 answered */
static int native(Ctx *c, void *user) {
    (void)user;
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&d_fpcr); return 0; }
    Host h = {c, 0};
    hl_nodetick_env e;
    memset(&e, 0, sizeof e);
    e.mem = (uint8_t *)GP(0);
    e.user = &h;
    e.call = env_call;
    e.store = env_store;
    e.fz = (c->fpcr & FPCR_FZ) != 0;
    hl_nodetick_run(&e, c->x[0], c->x[1], c->x[31]);
    c->fpsr |= e.fpsr;
    InterlockedAdd64(&c_nodes, (LONG64)e.nodes);
    InterlockedAdd64(&c_vm_nodes, (LONG64)e.vm_nodes);
    InterlockedAdd64(&c_vm_ops, (LONG64)e.vm_ops);
    InterlockedAdd64(&c_back, (LONG64)e.virtual_calls);
    InterlockedAdd64(&c_helpers, (LONG64)e.helper_calls);
    if (h.missing) InterlockedAdd64(&d_nofn, h.missing);
    return 1;
}

static void describe(const Ctx *c0, char *buf, size_t n, void *user) {
    (void)user;
    snprintf(buf, n, "node flags %#x byte1f %#x", G32(c0->x[0] + 0x18), *(uint8_t *)GP(c0->x[0] + 0x1f));
}
HL_REPLAY_UNIT(replay_unit, 0x800e98c0ULL, "nodetick", native, NULL, 0, 0, 0, describe)

static void report(int force) {
    const int64_t now = hos_now_ns(), was = last_report;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last_report, now, was) != was)) return;
    if (!n_calls) return;
    hos_log("hl nodetick: calls %lld native %lld (declined: fpcr %lld); nodes %lld, with a program %lld, instructions %lld; callbacks into the translation %lld (byte-code helpers %lld), missing %lld",
            (long long)n_calls, (long long)n_native, (long long)d_fpcr, (long long)c_nodes, (long long)c_vm_nodes, (long long)c_vm_ops, (long long)c_back,
            (long long)c_helpers, (long long)d_nofn);
    if (t_n[0] || t_n[1])
        hos_log("hl nodetick time: native %lld calls, %.0f ticks a call; translated (sampled) %lld calls, %.0f ticks a call", (long long)t_n[0],
                t_n[0] ? (double)t_ticks[0] / t_n[0] : 0.0, (long long)t_n[1], t_n[1] ? (double)t_ticks[1] / t_n[1] : 0.0);
}

static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    t_self = hl_translated(0x800e98c0ULL);
    if (!hl_supported_build() || !t_self) on = time_on = 0;
    hos_log("hl nodetick: %s", hl_replay_wanted(&replay_unit) ? "replay check (host/hl_replay.c)" : on ? "native" : "off");
    if (on) atexit(report_at_exit);
    started = 1;
}

extern volatile int hl_gate_on_800e98c0;

__attribute__((constructor)) static void hl_nodetick_switches(void) {
    const char *a = getenv("HL_NODETICK"), *t = getenv("HL_MATH_TIME"), *s = getenv("HL_NODETICK_SAMPLE"), *m = getenv("HL_MATH");
    const int mode = m && m[0] ? atoi(m) : 1;
    on = a && atoi(a) == 1 && mode != 0;
    time_on = t && atoi(t) == 1;
    sample_n = s ? atoi(s) : 0;
    hl_gate_on_800e98c0 = on || hl_replay_wanted(&replay_unit);
}

/* TO RETAKE: the integrator takes the hash of f_800e98c0's lifted text from the one check build's lift (python -I nx2/hl_gates.py <gen> --hash 800e98c0) */
HL_GATE(800e98c0, "a09891d6ee9b7df7/8c0f7ec746025e09") {
    if (bypass || !(on || hl_replay_wanted(&replay_unit))) return 0;
    if (hl_replay_wanted(&replay_unit)) {
        if (started != 1) start();
        InterlockedIncrement64(&n_calls);
        if (hl_replay_gate(&replay_unit, c)) { InterlockedIncrement64(&n_native); report(0); return 1; }
        if (!on) return 0;   /* (the replay alone: a call it did not take runs translated) */
    }
    if (started != 1) start();
    if (!on) return 0;
    if (!hl_replay_wanted(&replay_unit)) InterlockedIncrement64(&n_calls);
    static volatile LONG64 cnt;
    const int sampled = sample_n > 0 && InterlockedIncrement64(&cnt) % sample_n == 0;
    const int timed = time_on || sample_n > 0;
    const uint64_t t0 = timed ? __builtin_ia32_rdtsc() : 0;
    int done = 0, side = 0;
    if (sampled) {
        bypass = 1;
        t_self(c);
        bypass = 0;
        done = 1;
        side = 1;
    } else {
        done = native(c, NULL);
        if (done) InterlockedIncrement64(&n_native);
    }
    if (timed && done) {
        const uint64_t t1 = __builtin_ia32_rdtsc();
        InterlockedIncrement64(&t_n[side]);
        InterlockedAdd64(&t_ticks[side], (LONG64)(t1 - t0));
    }
    report(0);
    return done;
}
