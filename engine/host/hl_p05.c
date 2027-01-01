// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, packet P05: hot game functions of TRIAGE1 answered natively, one unit each (own switches
   and counters; shared files untouched). Notes: docs/native-engine/b2-p05.md.

   Units:
     walk  0x81855ca0  the key-ordered tree descent driver (hl/physics/KeyWalk.h). Everything it calls stays translated: the walker's
                       refresh routine 0x81855f40 and the virtual callbacks (node class table, key source) through the runtime.

   HL_P05=walk          the units named (a list, or "all") native; HL_P05_WALK=0|1 the one unit off / on
   HL_MATH=0            nothing native (hl_math.c's switch, read here too)
   HL_MATH_PROBE_SOLVER=1  the unit stays off: the contact solver's probe counts hits inside 0x81855ca0 (a HL_PROBED_HOOK of hl_math.c),
                       which a native body would not reach.
   Off by default; the gate's hash is a placeholder (hex, never matches), TO RETAKE by the integrator from the one check build's lift
   (python -I nx2/hl_gates.py <gen> --hash 81855ca0). Write-log replay check: HL_REPLAY=0x81855ca0 in a check build (every store of the
   native goes through hl_replay_store). The walk cannot decline: the whole function is native, its callees translated. The one thing
   a replay cannot take twice is the refresh routine's rare allocation callee (0x809712c8), see the notes. Counters at exit. */
#include "hl_host.h"
#include "hl/c/hl_p05.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

enum { WALK, P05_UNITS };

typedef struct {
    const char *name, *env;
    uint64_t guest;
    int on;
    volatile LONG64 calls;
} P05Unit;

static P05Unit units[P05_UNITS] = {
    [WALK] = {.name = "walk", .env = "HL_P05_WALK", .guest = 0x81855ca0ULL},
};
static A64Fn t_refresh;   /* 0x81855f40, kept translated */
static volatile LONG started;
static int probing;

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
static void report(void) {
    for (int i = 0; i < P05_UNITS; i++)
        if (units[i].calls) hos_log("hl p05: %s: calls %lld native", units[i].name, (long long)units[i].calls);
}

/* ---- walk: 0x81855ca0(x0 walker, x1 cursor, x2 key source); void ----
   Callee-saved registers are the callees' to keep; the scratch ones are free. The callbacks run on the guest stack where the translation's
   frame would end (entry sp - 0xd0), so that nothing of the caller's frame is below them. */
typedef struct { Ctx *c; uint64_t sp; } WalkEnv;
static void walk_store(void *u, uint64_t a, const void *p, uint32_t n) { (void)u; hl_replay_store(a, p, n); }
static void walk_refresh(void *u, uint64_t walker, uint64_t cursor) {
    WalkEnv *e = (WalkEnv *)u;
    e->c->x[0] = walker;
    e->c->x[1] = cursor;
    t_refresh(e->c);
}
static int walk_accepts(void *u, uint64_t fn, uint64_t node, uint64_t state) {
    WalkEnv *e = (WalkEnv *)u;
    e->c->x[0] = node;
    e->c->x[1] = state;
    a64_icall(e->c, fn);
    return (int)(e->c->x[0] & 1);
}
static void walk_descend(void *u, uint64_t fn, uint64_t node, uint64_t cursor, uint64_t source) {
    WalkEnv *e = (WalkEnv *)u;
    e->c->x[0] = node;
    e->c->x[1] = cursor;
    e->c->x[2] = source;
    a64_icall(e->c, fn);
}
static uint32_t walk_next_key(void *u, uint64_t fn, uint64_t source) {
    WalkEnv *e = (WalkEnv *)u;
    e->c->x[0] = source;
    a64_icall(e->c, fn);
    return (uint32_t)e->c->x[0];
}

static int native_walk(Ctx *c, void *user) {
    (void)user;
    if (started != 1) start();
    if (!t_refresh) return 0;
    const Ctx keep = *c;
    WalkEnv env = {c, keep.x[31] - 0xd0};
    c->x[31] = env.sp;
    hl_p05_walk_io io = {(uint8_t *)GP(0), &env, walk_store, walk_refresh, walk_accepts, walk_descend, walk_next_key};
    hl_p05_key_walk(&io, 0x84d95120ULL, keep.x[0], keep.x[1], keep.x[2]);
    const uint64_t fpsr = c->fpsr;   /* (the callees' flags are the function's own) */
    *c = keep;
    c->fpsr = fpsr;
    return 1;
}

/* the replay check (host/hl_replay.c, docs/native-engine/replay.md): void function, no result register */
HL_REPLAY_UNIT(walk_replay, 0x81855ca0ULL, "walk", native_walk, NULL, 0, 0, 0, NULL)

static void report_at_exit(void) { report(); }

static int mode = 1;
extern volatile int hl_gate_on_81855ca0;
__attribute__((constructor)) static void hl_p05_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    const char *ps = getenv("HL_MATH_PROBE_SOLVER");
    probing = ps && atoi(ps) == 1;
    const char *chosen = getenv("HL_P05");
    if (chosen && !chosen[0]) chosen = NULL;
    for (int i = 0; i < P05_UNITS; i++) {
        P05Unit *u = &units[i];
        u->on = mode != 0 && !probing && chosen && listed(chosen, u->name);
        const char *o = getenv(u->env);
        if (o && o[0]) u->on = atoi(o) != 0 && mode != 0 && !probing;
    }
    hl_gate_on_81855ca0 = units[WALK].on || hl_replay_wanted(&walk_replay);
}

static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    const int supported = hl_supported_build();
    t_refresh = hl_translated(0x81855f40ULL);
    char line[256];
    int n = snprintf(line, sizeof line, "hl p05:");
    for (int i = 0; i < P05_UNITS; i++) {
        P05Unit *u = &units[i];
        if (!supported || !t_refresh || !hl_translated(u->guest)) u->on = 0;
        if (i == WALK) hl_gate_on_81855ca0 = u->on || hl_replay_wanted(&walk_replay);
        n += snprintf(line + n, sizeof line - n, " %s %s;", u->name, u->on ? "native" : "off");
    }
    if (!supported) snprintf(line + n, sizeof line - n, " (not the build the native engine's addresses are of)");
    hos_log("%s", line);
    atexit(report_at_exit);
    started = 1;
}

/* placeholder hash: TO RETAKE (see the header) */
HL_GATE(81855ca0, "03002e0a4dfa74ae/457f6259e9f14ca3") {
    if (probing) return 0;
    if (hl_replay_wanted(&walk_replay) && hl_replay_gate(&walk_replay, c)) return 1;
    P05Unit *u = &units[WALK];
    if (!u->on) return 0;
    if (started != 1) start();
    if (!u->on) return 0;
    InterlockedIncrement64(&u->calls);
    return native_walk(c, NULL);
}
