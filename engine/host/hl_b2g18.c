// Copyright (C) 2026 Sacrappy

/* (HeyListen native engine) NATIVE batch 2, group g18: game functions answered natively, one unit each, in this file (its own switches
   and counters; the shared hl_math.c stays as it is). Notes: docs/native-engine/b2-g18.md.

   Units:
     angle 0x8031c540  the relative angle of two quaternions and, with an output, the rotation axis (hl/math/QuatAngle.h); the arc cosine
                       (the game's libm, reached through the import stub 0x83c61d90 -> the table entry at 0x84cdf090) stays translated
     pose  0x8031ef80  the lazy world-transform lookup of a pose: x0 pose, w1 bone index; answers x0 = the address of the bone's 28-byte
                       world transform, bringing the dirty chain of ancestors up to date first (hl/math/PoseWorld.h)

   HL_B2G18=pose,angle       the units named (a list, or "all") native; HL_B2G18_POSE=0|1 the one unit off / on
   HL_MATH=0           nothing native (hl_math.c's switch, read here too)
   Off by default (the gate's hash is a placeholder, TO RETAKE from the integrator's one check build: python -I nx2/hl_gates.py <gen> --hash 8031ef80).
   The write-log replay check of the generic module (hl_replay.c): HL_REPLAY=0x8031ef80 (or all) in a check build; every store goes through
   hl_replay_store. A call is declined (the translated function runs, nothing written) for an FPCR with a bit but FZ set, arrays that
   overlap, a chain past the limits, or any value outside the exact rules. Counters every 10 s and at exit. */
#include "hl_host.h"
#include "hl/c/hl_b2g18.h"
#include "hl_guest.h"
#include "hl_replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define FPCR_FZ (1ull << 24)
#define FPSR_IXC 0x10ull

enum { POSE, ANGLE, B2G18_UNITS };

typedef struct {
    const char *name, *env;
    uint64_t guest;
    int on;
    A64Fn translated;
    volatile LONG64 calls, answered, d_fpcr, d_struct, d_value;
} B2Unit;

static B2Unit units[B2G18_UNITS] = {
    [POSE] = {.name = "pose", .env = "HL_B2G18_POSE", .guest = 0x8031ef80ULL},
    [ANGLE] = {.name = "angle", .env = "HL_B2G18_ANGLE", .guest = 0x8031c540ULL},
};
static A64Fn t_acos;   /* the callee kept translated: the game's arc cosine, read from the import table at start */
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

/* ---- pose: 0x8031ef80(x0 pose, w1 bone index) -> x0 world transform address ----
   A leaf: it touches x8-x16 and v0-v7, v16-v18 (scratch) and nothing callee-saved; it stores into the world array (28-byte slots) and the
   flag bytes of the pose. All stores are decided before the first one (the kernel holds them back). */
__attribute__((unused)) static int native_pose(Ctx *c, void *user) {
    (void)user;
    B2Unit *u = &units[POSE];
    if (started != 1) start();
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    hl_b2g18_pose_out out;
    const int why = hl_b2g18_pose_world((const uint8_t *)GP(0), c->x[0], (uint32_t)c->x[1], &out);
    if (why) { InterlockedIncrement64(why == 2 ? &u->d_value : &u->d_struct); return 0; }
    for (int i = 0; i < out.n_slots; i++) gstore(out.slot[i].addr, out.slot[i].b, 28);
    for (int i = 0; i < out.n_flags; i++) gstore(out.flag[i].addr, &out.flag[i].val, 1);
    if (out.n_slots) c->fpsr |= FPSR_IXC;
    c->x[0] = out.result;
    return 1;
}

/* ---- angle: 0x8031c540(x0 quaternion a, x1 quaternion b, x2 output or 0) -> s0 the angle ----
   The kernel does the arithmetic; the arc cosine is called back (translated) from the entry stack pointer minus 0x10, as the guest's own
   frame does; the Ctx is restored but for FPSR (the callee's flags are the guest's too). Stores: the three floats at x2 (12 bytes), made
   after the callee has run and only once its result is known to be an ordinary number. Result: v0 = {2 * acos, 0, 0, 0}; nothing else
   callee-saved is touched. */
static int native_angle(Ctx *c, void *user) {
    (void)user;
    B2Unit *u = &units[ANGLE];
    if (started != 1) start();
    if (!t_acos) return 0;
    if (c->fpcr & ~FPCR_FZ) { InterlockedIncrement64(&u->d_fpcr); return 0; }
    float thr;
    memcpy(&thr, GP(0x83e604acULL), 4);
    hl_b2g18_angle_out o;
    if (hl_b2g18_quat_angle(GP(c->x[0]), GP(c->x[1]), thr, c->x[2] != 0, &o)) { InterlockedIncrement64(&u->d_value); return 0; }
    const Ctx keep = *c;
    c->x[31] = keep.x[31] - 0x10;
    memset(c->vreg[0], 0, 16);
    memcpy(c->vreg[0], &o.acos_arg, 4);
    t_acos(c);
    float r;
    memcpy(&r, c->vreg[0], 4);
    const uint64_t fps = c->fpsr;
    *c = keep;
    const float r2 = r + r;
    uint32_t b2;
    memcpy(&b2, &r2, 4);
    const uint32_t e = b2 & 0x7f800000u;
    if (e == 0x7f800000u || (e == 0 && (b2 & 0x7fffffffu))) { InterlockedIncrement64(&u->d_value); return 0; }   /* (nothing stored yet) */
    if (c->x[2]) gstore(c->x[2], o.axis, 12);
    c->fpsr = fps | FPSR_IXC;
    memset(c->vreg[0], 0, 16);
    memcpy(c->vreg[0], &r2, 4);
    return 1;
}

/* the replay checks (host/hl_replay.c, docs/native-engine/replay.md): HL_REPLAY=0x8031ef80 / 0x8031c540 in a check build; the result
   register of pose is x0, of angle v0 */
/* (the pose unit 0x8031ef80 is merged out in native/integ1: native/b2-g7's "model" owns that address, one HL_GATE per address) */
HL_REPLAY_UNIT(angle_replay, 0x8031c540ULL, "angle", native_angle, NULL, 0, HLR_V0, 0, NULL)

static void report(int force) {
    static volatile LONG64 last;
    const int64_t now = hos_now_ns(), was = last;
    if (!force && (now - was < 10000000000LL || InterlockedCompareExchange64(&last, now, was) != was)) return;
    for (int i = 0; i < B2G18_UNITS; i++) {
        const B2Unit *u = &units[i];
        if (u->calls)
            hos_log("hl b2g18: %s: calls %lld native %lld declined %lld (fpcr %lld, structure %lld, value %lld)", u->name, (long long)u->calls,
                    (long long)u->answered, (long long)(u->d_fpcr + u->d_struct + u->d_value), (long long)u->d_fpcr, (long long)u->d_struct,
                    (long long)u->d_value);
    }
}

static int mode = 1;
static const char *chosen;
extern volatile int hl_gate_on_8031c540;
__attribute__((constructor)) static void hl_b2g18_switches(void) {
    const char *m = getenv("HL_MATH");
    mode = m && m[0] ? atoi(m) : 1;
    chosen = getenv("HL_B2G18");
    if (chosen && !chosen[0]) chosen = NULL;
    for (int i = 0; i < B2G18_UNITS; i++) {
        B2Unit *u = &units[i];
        u->on = mode != 0 && chosen && listed(chosen, u->name);
        const char *o = getenv(u->env);
        if (o && o[0]) u->on = atoi(o) != 0 && mode != 0;
    }
    units[POSE].on = 0;   /* merged out in native/integ1 (g7 owns 0x8031ef80) */
    hl_gate_on_8031c540 = units[ANGLE].on || hl_replay_wanted(&angle_replay);
}

static void start(void) {
    for (;;) {
        const LONG s = started;
        if (s == 1) return;
        if (s == 0 && InterlockedCompareExchange(&started, 2, 0) == 0) break;
        Sleep(0);
    }
    const int supported = hl_supported_build();
    uint64_t acos_target = 0;
    memcpy(&acos_target, GP(0x84cdf090ULL), 8);   /* the import table entry the game's stub 0x83c61d90 jumps through */
    t_acos = acos_target ? hl_translated(acos_target) : NULL;
    char line[256];
    int n = snprintf(line, sizeof line, "hl b2g18:");
    for (int i = 0; i < B2G18_UNITS; i++) {
        B2Unit *u = &units[i];
        u->translated = hl_translated(u->guest);
        if (!supported || !u->translated || (i == ANGLE && !t_acos)) u->on = 0;
        if (i == ANGLE) hl_gate_on_8031c540 = u->on || hl_replay_wanted(&angle_replay);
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

/* 0x8031c540 likewise (placeholder hash, TO RETAKE: nx2/hl_gates.py --hash 8031c540) */
HL_GATE(8031c540, "c76c18ea2e628d1f/c494530d32c53a6e") {
    if (hl_replay_wanted(&angle_replay) && hl_replay_gate(&angle_replay, c)) return 1;
    return gate(&units[ANGLE], native_angle, c);
}
