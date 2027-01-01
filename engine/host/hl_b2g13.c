// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, group g13: hot game functions of the HOT120 list answered natively, one unit each, in this
   file (its own switches and counters; the shared hl_math.c stays as it is). Notes: docs/native-engine/b2-g13.md.

   Units:
     rebuild  0x83b873c0  the pose rebuild loop (hl/math/PoseRebuild.h): for each present bone of the state's bone set, the 3x4 pose
                          matrix from a stored quaternion and the inverse of a parent's scale; the sub-object call 0x809f5f70 of its
                          tail stays translated (called back into on a saved Ctx, below the entry stack pointer)

   HL_B2G13=rebuild    the units named (a list, or "all") native; HL_B2G13_REBUILD=0|1 the one unit off / on
   HL_MATH=0           nothing native (hl_math.c's switch, read here too)
   Off by default (the gate's hash is a placeholder, TO RETAKE from the integrator's one check build). The write-log replay check of the
   generic module (hl_replay.c): HL_REPLAY=0x83b873c0 (or all) in a check build; every store goes through hl_replay_store.
   A call is declined (the translated function runs, nothing written, the Ctx untouched) for an FPCR with a bit but FZ set, a virtual slot
   that is not the default, a removal element in the bone set's list, memory the guest would not read, or any value outside the exact
   rules. Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2g13.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)
#define FPSR_IXC 0x10ull

enum { REBUILD, B2G13_UNITS };

typedef struct {
    const char *name, *env;
    uint64_t guest;
    int on;
    volatile LONG64 calls, answered, d_fpcr, d_unreadable, d_virtual, d_removal, d_value;
} B2Unit;

static B2Unit units[B2G13_UNITS] = {
    [REBUILD] = {.name = "rebuild", .env = "HL_B2G13_REBUILD", .guest = 0x83b873c0ULL},
};
static A64Fn t_sub;   /* the callee kept translated: 0x809f5f70 (the bone set's sub-object update) */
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

/* ---- rebuild: 0x83b873c0(x0 object, w1 flags) ----
   Results: no register (a void function); memory: pose records and flag halfwords of the bone set's objects, the state's flag word. It
   saves and restores x19-x30 and touches no d8-d15; its own frame (sp - 0x120 .. sp) is dead data below the entry stack pointer. */
static int guest_ok(uint64_t a, uint64_t n) { return hl_game_ok(a, n); }
static void guest_store(void *user, uint64_t a, const void *p, uint32_t n) {
    (void)user;
    hl_replay_store(a, p, n);
}
static void guest_call(void *user, uint64_t x0) {
    Ctx *c = (Ctx *)user;
    const Ctx keep = *c;
    c->x[0] = x0;
    c->x[31] = keep.x[31] - 0x120;   /* below the dead frame the guest function would have taken */
    t_sub(c);
    const uint64_t fps = c->fpsr;
    *c = keep;
    c->fpsr = fps;
}

static int native_rebuild(Ctx *c, void *user) {
    (void)user;
    B2Unit *u = &units[REBUILD];
    if (started != 1) start();
    if (!t_sub) return 0;
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    /* the guest's x13 x14 x16 x17: the defaults of the four virtual slots, read from its table at each call */
    static const uint64_t slot[4] = {0x84ca30c0ULL, 0x84ca30a0ULL, 0x84ca3090ULL, 0x84ca3078ULL};
    uint64_t dflt[4];
    for (int i = 0; i < 4; i++) memcpy(&dflt[i], GP(slot[i]), 8);
    hl_b2g13_env e;
    e.mem = (const uint8_t *)GP(0);
    e.ok = guest_ok;
    e.store = guest_store;
    e.call = guest_call;
    e.user = c;
    const uint64_t fpsr0 = c->fpsr;
    const int why = hl_b2g13_pose_rebuild(&e, c->x[0], (uint32_t)c->x[1], dflt);
    if (why) {
        InterlockedIncrement64(why == 1 ? &u->d_unreadable : why == 2 ? &u->d_virtual : why == 3 ? &u->d_removal : &u->d_value);
        c->fpsr = fpsr0;
        return 0;
    }
    c->fpsr |= FPSR_IXC;
    return 1;
}

/* the replay check (host/hl_replay.c, docs/native-engine/replay.md): HL_REPLAY=0x83b873c0 in a check build. No result register. */
HL_REPLAY_UNIT(rebuild_replay, 0x83b873c0ULL, "rebuild", native_rebuild, NULL, 0, 0, 0, NULL)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    for (int i = 0; i < B2G13_UNITS; i++) {
        const B2Unit *u = &units[i];
        if (u->calls)
            hos_log("hl b2g13: %s: calls %lld native %lld declined %lld (fpcr %lld, unreadable %lld, virtual %lld, removal %lld, value %lld)", u->name,
                    (long long)u->calls, (long long)u->answered,
                    (long long)(u->d_fpcr + u->d_unreadable + u->d_virtual + u->d_removal + u->d_value), (long long)u->d_fpcr,
                    (long long)u->d_unreadable, (long long)u->d_virtual, (long long)u->d_removal, (long long)u->d_value);
    }
}

static int mode = 1;
static const char *chosen;
extern volatile int hl_gate_on_83b873c0;
__attribute__((constructor)) static void hl_b2g13_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    chosen = getenv("HL_B2G13");
    if (chosen && !chosen[0]) chosen = NULL;
    for (int i = 0; i < B2G13_UNITS; i++) {
        B2Unit *u = &units[i];
        u->on = mode != 0 && chosen && listed(chosen, u->name);
        const char *o = getenv(u->env);
        if (o && o[0]) u->on = atoi(o) != 0 && mode != 0;
    }
    /* (not hl_replay_wanted: the replay unit's own constructor may run after this one. HL_REPLAY set at all raises the flag; the gate itself
       answers 0 unless the unit is on or replayed, and start() sets the exact value at the first call) */
    const char *rp = getenv("HL_REPLAY");
    hl_gate_on_83b873c0 = units[REBUILD].on || (rp && rp[0]);
}

static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    const int supported = hl_supported_build();
    t_sub = hl_translated(0x809f5f70ULL);
    char line[256];
    int n = snprintf(line, sizeof line, "hl b2g13:");
    for (int i = 0; i < B2G13_UNITS; i++) {
        B2Unit *u = &units[i];
        if (!supported || !hl_translated(u->guest) || !t_sub) u->on = 0;
        if (i == REBUILD) hl_gate_on_83b873c0 = u->on || hl_replay_wanted(&rebuild_replay);
        n += snprintf(line + n, sizeof line - n, " %s %s;", u->name, u->on ? "native" : "off");
    }
    if (!supported) snprintf(line + n, sizeof line - n, " (not the build the native engine's addresses are of)");
    hos_log("%s", line);
    atexit(report_at_exit);
    started = 1;
}

static int gate(B2Unit *u, int (*fn)(Ctx *, void *), Ctx *c) {
    if (!u->on) return 0;
    if (started != 1) start();
    if (!u->on) return 0;
    InterlockedIncrement64(&u->calls);
    const int done = fn(c, NULL);
    if (done) InterlockedIncrement64(&u->answered);
    report(0);
    return done;
}

/* 0x83b873c0 has no gate elsewhere (placeholder hash, TO RETAKE: python -I nx2/hl_gates.py <gen> --hash 83b873c0; until then the lift
   leaves the function alone) */
HL_GATE(83b873c0, "40c4c688bbe9fffc/6de1bb4551ba8cbf") {
    if (hl_replay_wanted(&rebuild_replay) && hl_replay_gate(&rebuild_replay, c)) return 1;
    return gate(&units[REBUILD], native_rebuild, c);
}
