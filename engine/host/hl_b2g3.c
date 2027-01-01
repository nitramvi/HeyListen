// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, group g3: hot game functions answered natively, each in a unit of its own, checked by
   the generic write-log replay (native/replay's hl_replay.c, check builds: RX_STORE_LOG=1). Notes: docs/native-engine/b2-g3.md.

   Units:
     bounds  0x80ba37a0  the model bounds function: the baked-box path (hl/math/MeshBounds.h); a model whose meshes need the vertex path, or
                         whose class overrides an accessor, is declined (nothing written), and the translated function runs

   A call takes the native path only when the thread's guest FPCR has no bit but FZ set and the kernel finds every value ordinary; the
   box of each mesh is hl::math::affine_box (0x80ba6d80), run translated for a box that kernel declines.

     HL_MATH=0              nothing native (hl_math.c's switch, read here too)
     HL_B2G3_BOUNDS=0|1     the unit off / on (default OFF until the replay check has passed on the four scenes)
                            (the replay check itself needs no switch of the unit: HL_REPLAY=80ba37a0)
     HL_B2G3_LOG=1          counters every 10 s and at exit (also on whenever a unit is on)
   Replay (check builds, RX_STORE_LOG=1): HL_REPLAY=80ba37a0 (host/hl_replay.c, docs/native-engine/replay.md) runs each call translated, rewinds
   its stores, runs native_bounds() and compares; the native's stores go through hl_replay_store(). Inner gates answer 0 meanwhile, so the
   translated 0x80ba6d80 runs for every box (the affine unit is not in the check's way). */
#include "hl_host.h"
#include "hl/c/hl_b2g3.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)
#define FPSR_IXC 0x10ull

enum { U_BOUNDS, B2G3_UNITS };
enum { W_VIRTUAL = 1, W_VERTEX, W_VALUE, W_SLOW, W_N };

typedef struct {
    const char *name, *env;
    uint64_t guest;
    A64Fn translated;
    int on;
    volatile LONG64 calls, answered, declined_fpcr, declined[W_N];
} B2Unit;

static B2Unit units[B2G3_UNITS] = {
    [U_BOUNDS] = {.name = "bounds", .env = "HL_B2G3_BOUNDS", .guest = 0x80ba37a0ULL},
};

extern volatile int hl_gate_on_80ba37a0;
static volatile LONG started;
static int mode = 1, log_on;
static A64Fn t_affine;             /* 0x80ba6d80 */

static int native_bounds(Ctx *c);
static int native_bounds_cb(Ctx *c, void *user) { (void)user; return native_bounds(c); }
HL_REPLAY_UNIT(bounds_unit, 0x80ba37a0ULL, "bounds", native_bounds_cb, NULL, 0, 0, 0, NULL)   /* (a void function: no result register; before the constructor below, which reads its `wanted`) */

static void b2_report(int force);
static void b2_report_at_exit(void) { b2_report(1); }

__attribute__((constructor)) static void hl_b2g3_switches(void) {
    const char *m = getenv("HL_MATH"), *l = getenv("HL_B2G3_LOG");
    mode = m && m[0] ? atoi(m) : 1;
    log_on = l && atoi(l) == 1;
    for (int i = 0; i < B2G3_UNITS; i++) {
        const char *o = getenv(units[i].env);
        units[i].on = mode != 0 && o && atoi(o) == 1;
    }
    hl_gate_on_80ba37a0 = units[U_BOUNDS].on || hl_replay_wanted(&bounds_unit);
}

static void b2_start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    const int supported = hl_supported_build();
    t_affine = supported ? hl_translated(0x80ba6d80ULL) : 0;
    for (int i = 0; i < B2G3_UNITS; i++) {
        B2Unit *u = &units[i];
        u->translated = supported ? hl_translated(u->guest) : 0;
        if (!u->translated || !t_affine) u->on = 0;
    }
    hl_gate_on_80ba37a0 = units[U_BOUNDS].on || hl_replay_wanted(&bounds_unit);
    hos_log("hl b2g3: bounds %s%s", hl_replay_wanted(&bounds_unit) ? "replay check (host/hl_replay.c)" : units[U_BOUNDS].on ? "native" : "off", supported ? "" : " (not the build the native engine's addresses are of)");
    if (log_on || units[U_BOUNDS].on) atexit(b2_report_at_exit);
    started = 1;
}

static void b2_report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    for (int i = 0; i < B2G3_UNITS; i++) {
        const B2Unit *u = &units[i];
        if (u->calls)
            hos_log("hl b2g3: %s: calls %lld native %lld declined: fpcr %lld, overridden accessor %lld, vertex path %lld, value %lld, translated box %lld",
                    u->name, (long long)u->calls, (long long)u->answered, (long long)u->declined_fpcr, (long long)u->declined[W_VIRTUAL],
                    (long long)u->declined[W_VERTEX], (long long)u->declined[W_VALUE], (long long)u->declined[W_SLOW]);
    }
}

/* ---- bounds: 0x80ba37a0 (x0 the model, x1 the six-float output, w2 the flags) ---- */
#define BOUNDS_MESH_GETTER 0x835ba2e0ULL   /* the model class's default accessor bodies the guest compares its vtable entries against */
#define BOUNDS_BOUNDS_FN 0x835b6f90ULL

static const uint8_t *mb_at(void *u, uint64_t a) {
    (void)u;
    return (const uint8_t *)GP(a);
}

/* the translated 0x80ba6d80 on a scratch below the live stack (dead data: the replay does not compare it) */
static int mb_slow(void *u, uint64_t box, uint64_t mat, float out8[8]) {
    Ctx *c = (Ctx *)u;
    const Ctx keep = *c;
    const uint64_t scratch = (keep.x[31] - 0x800) & ~15ULL;
    c->x[0] = scratch;
    c->x[1] = box;
    c->x[2] = mat;
    c->x[31] = scratch - 0x100;
    t_affine(c);
    const uint64_t fps = c->fpsr;
    *c = keep;
    c->fpsr = fps;
    memcpy(out8, GP(scratch), 32);
    return 1;
}

/* the native call: 0 declined (nothing written, c untouched), 1 answered */
static int native_bounds(Ctx *c) {
    B2Unit *u = &units[U_BOUNDS];
    if (c->fpcr & ~FPCR_FZ) {
        InterlockedIncrement64(&u->declined_fpcr);
        return 0;
    }
    hl_b2g3_mb_env env = {.at = mb_at, .affine_slow = mb_slow, .user = c, .default_mesh_getter = BOUNDS_MESH_GETTER, .default_bounds_fn = BOUNDS_BOUNDS_FN};
    float out[6];
    const int why = hl_b2g3_mesh_bounds(&env, c->x[0], (uint32_t)c->x[2], out);
    if (why) {
        InterlockedIncrement64(&u->declined[why < W_N ? why : W_VALUE]);
        return 0;
    }
    hl_replay_store(c->x[1], out, 24);
    c->fpsr |= FPSR_IXC;   /* (sticky; the translation sets it on any inexact operation) */
    return 1;
}

HL_GATE(80ba37a0, "ecee1673f43423eb/40a14957a9e4d830") { /* hash TO RETAKE from the integrator's check-build lift (placeholder) */
    if (started != 1) b2_start();
    B2Unit *u = &units[U_BOUNDS];
    if (hl_replay_wanted(&bounds_unit) && hl_replay_gate(&bounds_unit, c)) return 1;   /* the check (HL_REPLAY names it): c holds the translation's results */
    if (!u->on) return 0;
    InterlockedIncrement64(&u->calls);
    const int done = native_bounds(c);
    if (done) InterlockedIncrement64(&u->answered);
    if (log_on) b2_report(0);
    return done;
}
