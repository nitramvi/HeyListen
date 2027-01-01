// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, packet P16 (TRIAGE1): one hot game function answered natively, one unit, in this file
   (own switch and counters; the shared hl_math.c stays as it is). Notes: docs/native-engine/b2-p16.md.

   Units:
     timers  0x82e61f80  twelve float timers counted down by a step, the flag bits choosing which are frozen (result: whether the
                         byte at +0x48 changed)

   HL_B2P16=timers        the unit named (a list, or "all") native; HL_B2P16_TIMERS=0|1 the unit off / on
   HL_MATH=0              nothing native (hl_math.c's switch, read here too)
   Off by default; the gate hash is a placeholder, TO RETAKE by the integrator from the one check build's lift. The replay check of the
   generic module (hl_replay.c): HL_REPLAY=0x82e61f80 (or all) in a check build.
   A call is declined (the translated function runs; nothing written) for an FPCR with a bit but FZ set, a record outside guest memory,
   or any value outside the exact rules (hl/math/TimerKernels.h). Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2p16.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)

typedef struct {
    const char *name, *env;
    int on;
    volatile LONG64 calls, answered, d_fpcr, d_ptr, d_value;
} P16Unit;

static P16Unit unit_timers = {.name = "timers", .env = "HL_B2P16_TIMERS"};
static volatile LONG started;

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

/* a store of the native: logged while it is replayed (host/hl_replay.c), else the plain guest store with its page marks */
static void gstore(uint64_t a, const void *p, uint32_t n) { hl_replay_store(a, p, n); }

/* a guest read that declines instead of faulting: 0 when the range is not guest memory */
static int rd(uint64_t a, void *p, uint32_t n) { return hl_game_read(a, p, n); }

/* ---- timers: 0x82e61f80(the record: timers +0x10 .. +0x3c, byte +0x48; flag1 and flag2 by bit 0; the step float) -> the changed flag ---- */
static int native_timers(Ctx *c, void *user) {
    (void)user;
    P16Unit *u = &unit_timers;
    if (started != 1) start();
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    const uint64_t rec = c->x[0];
    uint8_t b[0x39];   /* +0x10 .. +0x48 */
    if (!rd(rec + 0x10, b, sizeof b)) { InterlockedIncrement64(&u->d_ptr); return 0; }
    HlB2P16In in;
    for (int i = 0; i < HL_B2P16_TIMERS; i++) memcpy(&in.t[i], b + 4 * i, 4);
    memcpy(&in.step, c->vreg[0], 4);
    in.flag1 = (uint32_t)c->x[1];
    in.flag2 = (uint32_t)c->x[2];
    in.b48 = b[0x38];
    HlB2P16Out out;
    if (hl_b2p16_timers(&in, &out)) { InterlockedIncrement64(&u->d_value); return 0; }
    for (int i = 0; i < HL_B2P16_TIMERS; i++)
        if (out.store & (1u << i)) gstore(rec + 0x10 + 4 * (uint64_t)i, &out.t[i], 4);
    gstore(rec + 0x49, &out.b49, 1);
    if (out.store48) gstore(rec + 0x48, &out.b48, 1);
    c->x[0] = out.ret;
    return 1;
}

HL_REPLAY_UNIT(timers_replay, 0x82e61f80ULL, "timers", native_timers, NULL, HLR_X0, 0, 0, NULL)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    const P16Unit *u = &unit_timers;
    if (u->calls)
        hos_log("hl b2p16: %s: calls %lld native %lld declined %lld (fpcr %lld, pointer %lld, value %lld)", u->name,
                (long long)u->calls, (long long)u->answered, (long long)(u->d_fpcr + u->d_ptr + u->d_value), (long long)u->d_fpcr,
                (long long)u->d_ptr, (long long)u->d_value);
}

extern volatile int hl_gate_on_82e61f80;
static void raise_gates(void) { hl_gate_on_82e61f80 = unit_timers.on || hl_replay_wanted(&timers_replay); }

static int mode = 1;
__attribute__((constructor)) static void hl_b2p16_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    const char *chosen = getenv("HL_B2P16");
    if (chosen && !chosen[0]) chosen = NULL;
    unit_timers.on = mode != 0 && chosen && listed(chosen, unit_timers.name);
    const char *o = getenv(unit_timers.env);
    if (o && o[0]) unit_timers.on = atoi(o) != 0 && mode != 0;
    raise_gates();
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
    snprintf(line, sizeof line, "hl b2p16: timers %s", unit_timers.on ? "native" : "off");
    if (!supported) unit_timers.on = 0;
    if (!supported) snprintf(line + strlen(line), sizeof line - strlen(line), " (not the build the native engine's addresses are of)");
    hos_log("%s", line);
    raise_gates();
    atexit(report_at_exit);
    started = 1;
}

static int gate(P16Unit *u, int (*fn)(Ctx *, void *), Ctx *c) {
    if (hl_replay_wanted(&timers_replay) && hl_replay_gate(&timers_replay, c)) return 1;
    if (!u->on) return 0;
    if (started != 1) start();
    if (!u->on) return 0;
    InterlockedIncrement64(&u->calls);
    const int done = fn(c, NULL);
    if (done) InterlockedIncrement64(&u->answered);
    report(0);
    return done;
}

/* placeholder hash (a hex string starting 00000000b216 never matches): TO RETAKE by the integrator, nx2/hl_gates.py <gen> --hash <addr> */
HL_GATE(82e61f80, "c47fb3bd9dcfc074/c91aa62498602791") { return gate(&unit_timers, native_timers, c); }
