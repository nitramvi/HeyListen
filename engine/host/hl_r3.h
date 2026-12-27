// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE rescue 3: what the atomic-counter units (hl_r3_*.c) share: the switches, the counters and the gate
   wrapper. Notes: docs/native-engine/b2-rescue3.md.

   HL_B2R3=<unit names | all>   the units named are native (their own name, as in each file's header)
   HL_B2R3_<NAME>=0|1           one unit off / on
   HL_MATH=0                    nothing native (hl_math.c's switch, read here too)
   Off by default. Every gate hash is a placeholder (hex strings starting 00000000b2e7), TO RETAKE by the integrator from the one check build's
   lift (nx2/hl_gates.py <gen> --hash <addr>). The replay check: HL_REPLAY=<address> in a check build (docs/native-engine/replay.md). The
   native's own atomics go through hl_replay_atomic_* (a plain atomic operation outside a replayed call). */
#ifndef HL_R3_H
#define HL_R3_H
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef HL_REPLAY_TEST
#include "hl_guest.h"   /* (hl_game_ok / hl_game_read; a test supplies its own) */
#endif

typedef struct {
    const char *name, *env;
    int on;
    volatile int started;
    volatile int64_t calls, answered, declined;
} R3Unit;

static inline int r3_listed(const char *list, const char *name) {
    if (!strcmp(list, "all")) return 1;
    const size_t n = strlen(name);
    for (const char *p = list; *p;) {
        while (*p == ',' || *p == ' ') p++;
        size_t k = 0;
        while (p[k] && p[k] != ',' && p[k] != ' ') k++;
        if (k == n && !strncmp(p, name, n)) return 1;
        p += k;
    }
    return 0;
}

/* the unit's switch from the environment (read once, from a constructor) */
static inline void r3_configure(R3Unit *u) {
    const char *m = getenv("HL_MATH");
    const int mode = m && m[0] ? atoi(m) : 1;
    const char *chosen = getenv("HL_B2R3");
    if (chosen && !chosen[0]) chosen = NULL;
    u->on = mode != 0 && chosen && r3_listed(chosen, u->name);
    const char *o = getenv(u->env);
    if (o && o[0]) u->on = atoi(o) != 0 && mode != 0;
}

static inline void r3_report(const R3Unit *u) {
    if (u->calls)
        hos_log("hl b2r3: %s: calls %lld native %lld declined %lld", u->name, (long long)u->calls, (long long)u->answered, (long long)u->declined);
}

/* the first call with the unit on: the supported-build test, one log line, the exit report. 1: the unit is on */
static inline int r3_start(R3Unit *u, void (*at_exit)(void)) {
    for (;;) {
        const int s = u->started;
        if (s == 1) return u->on;
        int zero = 0;
        if (s == 0 && __atomic_compare_exchange_n(&u->started, &zero, 2, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) break;
    }
    if (!hl_supported_build()) {
        u->on = 0;
        hos_log("hl b2r3: %s: off (not the build the native engine's addresses are of)", u->name);
    } else {
        hos_log("hl b2r3: %s: native", u->name);
        atexit(at_exit);
    }
    __atomic_store_n(&u->started, 1, __ATOMIC_RELEASE);
    return u->on;
}

/* the gate's body: the check first (when HL_REPLAY names the function), then the unit's own path when it is on */
static inline int r3_gate(R3Unit *u, HlReplayUnit *ru, HlReplayNative fn, void (*at_exit)(void), Ctx *c) {
    if (hl_replay_wanted(ru) && hl_replay_gate(ru, c)) return 1;
    if (!u->on) return 0;
    if (!r3_start(u, at_exit)) return 0;
    __atomic_fetch_add(&u->calls, 1, __ATOMIC_RELAXED);
    const int done = fn(c, NULL);
    __atomic_fetch_add(done ? &u->answered : &u->declined, 1, __ATOMIC_RELAXED);
    return done;
}
#endif
